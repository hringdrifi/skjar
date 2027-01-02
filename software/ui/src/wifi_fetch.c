#include "wifi_fetch.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define NO_SOCKET INVALID_SOCKET
#define CLOSE(s) closesocket(s)
#define WOULD_BLOCK() (WSAGetLastError() == WSAEWOULDBLOCK || WSAGetLastError() == WSAEINPROGRESS)
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
#define NO_SOCKET (-1)
#define CLOSE(s) close(s)
#define WOULD_BLOCK() (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EINTR)
#endif

#include "sha256.h"

#define TIMEOUT_MS 2000

static struct sockaddr_in server;
static uint8_t key[32];
static size_t key_len;
static unsigned long counter;           /* 要求の番号。同じ鍵の間は、増やし続ける */

static sock_t sock = NO_SOCKET;
static bool connected, reused;
static bool busy;
static wifi_fetch_cb_t done;
static char id[24];
static char request[320];
static size_t request_len, request_sent;
static char head[1024];
static size_t head_len;
static uint8_t *body;
static size_t body_len, body_have, body_max;
static uint32_t progress_ms;

static void disconnect(void)
{
    if (sock != NO_SOCKET)
        CLOSE(sock);
    sock = NO_SOCKET;
    connected = false;
}

static void finish(wifi_fetch_result_t result)
{
    uint8_t *data = body;
    size_t len = body_len;
    busy = false;
    body = NULL;
    if (result == WIFI_FETCH_FAILED)
        disconnect();
    if (result != WIFI_FETCH_OK) {
        free(data);
        data = NULL;
        len = 0;
    }
    done(result, data, len);
}

bool wifi_fetch_set(const char *ip, int port, const uint8_t *k, size_t k_len)
{
    wifi_fetch_clear();
    memset(&server, 0, sizeof server);
    server.sin_family = AF_INET;
    if (port < 1 || port > 65535 || k_len == 0 || k_len > sizeof key || inet_pton(AF_INET, ip, &server.sin_addr) != 1)
        return false;
    server.sin_port = htons((uint16_t)port);
    memcpy(key, k, k_len);
    key_len = k_len;
    counter = 0;
    return true;
}

/* 途中のものは、知らせずにやめる */
void wifi_fetch_clear(void)
{
    disconnect();
    busy = false;
    free(body);
    body = NULL;
    key_len = 0;
}

static bool start_connect(void)
{
#if defined(_WIN32)
    static bool started;
    WSADATA data;
    if (!started && WSAStartup(MAKEWORD(2, 2), &data) != 0)
        return false;
    started = true;
#endif
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock == NO_SOCKET)
        return false;
#if defined(_WIN32)
    u_long on = 1;
    ioctlsocket(sock, FIONBIO, &on);
#else
    fcntl(sock, F_SETFL, O_NONBLOCK);
    fcntl(sock, F_SETFD, FD_CLOEXEC);
#endif
    int one = 1;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
    return connect(sock, (struct sockaddr *)&server, sizeof server) == 0 || WOULD_BLOCK();
}

static bool begin(uint32_t now)
{
    uint8_t mac[32];
    char text[64], hex[65];
    int n = snprintf(text, sizeof text, "GET /i/%s %lu", id, ++counter);
    hmac_sha256(key, key_len, text, (size_t)n, mac);
    for (int i = 0; i < 32; i++)
        snprintf(hex + i * 2, 3, "%02x", mac[i]);
    char ip[INET_ADDRSTRLEN] = "";
    inet_ntop(AF_INET, &server.sin_addr, ip, sizeof ip);
    request_len = (size_t)snprintf(request, sizeof request,
                                   "GET /i/%s HTTP/1.1\r\nHost: %s\r\nX-Skjar-Auth: %lu:%s\r\n\r\n", id, ip, counter, hex);
    request_sent = 0;
    head_len = body_len = body_have = 0;
    free(body);
    body = NULL;
    progress_ms = now;
    reused = sock != NO_SOCKET;
    return reused || start_connect();
}

bool wifi_fetch_start(const char *image, size_t max_len, wifi_fetch_cb_t cb, uint32_t now)
{
    if (busy || key_len == 0 || strlen(image) >= sizeof id)
        return false;
    strcpy(id, image);
    done = cb;
    body_max = max_len;
    busy = true;
    if (!begin(now))
        finish(WIFI_FETCH_FAILED);
    return true;
}

bool wifi_fetch_busy(void)
{
    return busy;
}

/* つなぎっぱなしの接続が切れていたら、1 回だけつなぎ直す */
static void broken(uint32_t now)
{
    bool retry = reused && head_len == 0;
    disconnect();
    if (!retry || !begin(now))
        finish(WIFI_FETCH_FAILED);
}

/* 頭がそろったら読む。続けてよければ true */
static bool parse_head(void)
{
    int status = 0;
    if (sscanf(head, "HTTP/1.%*d %d", &status) != 1) {
        finish(WIFI_FETCH_FAILED);
        return false;
    }
    long length = -1;
    for (char *line = strstr(head, "\r\n"); line; line = strstr(line + 2, "\r\n")) {
        static const char name[] = "content-length:";
        size_t i = 0;
        while (name[i] && tolower((unsigned char)line[2 + i]) == name[i])
            i++;
        if (!name[i])
            length = strtol(line + 2 + i, NULL, 10);
    }
    if (status == 404 && length == 0) {
        finish(WIFI_FETCH_MISSING);
        return false;
    }
    if (status != 200 || length <= 0 || (size_t)length > body_max || !(body = malloc((size_t)length))) {
        finish(WIFI_FETCH_FAILED);
        return false;
    }
    body_len = (size_t)length;
    return true;
}

void wifi_fetch_poll(uint32_t now)
{
    if (!busy)
        return;
    if (now - progress_ms >= TIMEOUT_MS) {
        finish(WIFI_FETCH_FAILED);
        return;
    }
    if (!connected) {
        fd_set wr, ex;
        struct timeval zero = { 0, 0 };
        FD_ZERO(&wr);
        FD_ZERO(&ex);
        FD_SET(sock, &wr);
        FD_SET(sock, &ex);
        if (select((int)sock + 1, NULL, &wr, &ex, &zero) <= 0)
            return;
        int error = 0;
        socklen_t size = sizeof error;
        getsockopt(sock, SOL_SOCKET, SO_ERROR, (char *)&error, &size);
        if (error || FD_ISSET(sock, &ex)) {
            finish(WIFI_FETCH_FAILED);
            return;
        }
        connected = true;
    }
    while (request_sent < request_len) {
#if defined(MSG_NOSIGNAL)
        int flags = MSG_NOSIGNAL;
#else
        int flags = 0;
#endif
        int n = (int)send(sock, request + request_sent, request_len - request_sent, flags);
        if (n <= 0) {
            if (n < 0 && WOULD_BLOCK())
                return;
            broken(now);
            return;
        }
        request_sent += (size_t)n;
        progress_ms = now;
    }
    for (;;) {
        int n;
        if (!body) {
            /* 頭は 1 バイトずつ読む（中身を読みすぎない。頭は 200 バイトほど） */
            if (head_len >= sizeof head - 1) {
                finish(WIFI_FETCH_FAILED);
                return;
            }
            n = (int)recv(sock, head + head_len, 1, 0);
        } else {
            n = (int)recv(sock, (char *)body + body_have, body_len - body_have, 0);
        }
        if (n < 0 && WOULD_BLOCK())
            return;
        if (n <= 0) {
            broken(now);
            return;
        }
        progress_ms = now;
        if (body) {
            body_have += (size_t)n;
            if (body_have == body_len) {
                finish(WIFI_FETCH_OK);
                return;
            }
            continue;
        }
        head_len += (size_t)n;
        head[head_len] = '\0';
        if (head_len >= 4 && strcmp(head + head_len - 4, "\r\n\r\n") == 0 && !parse_head())
            return;
    }
}

bool wifi_fetch_address(char *out, size_t size)
{
    out[0] = '\0';
#if !defined(_WIN32)
    struct ifaddrs *list;
    if (getifaddrs(&list) != 0)
        return false;
    for (struct ifaddrs *i = list; i; i = i->ifa_next) {
        if (!i->ifa_addr || !i->ifa_netmask || i->ifa_addr->sa_family != AF_INET || strncmp(i->ifa_name, "wl", 2) != 0
            || !(i->ifa_flags & IFF_RUNNING))
            continue;
        char ip[INET_ADDRSTRLEN];
        uint32_t mask = ntohl(((struct sockaddr_in *)(void *)i->ifa_netmask)->sin_addr.s_addr);
        int bits = 0;
        while (mask & 0x80000000u) {
            bits++;
            mask <<= 1;
        }
        if (inet_ntop(AF_INET, &((struct sockaddr_in *)(void *)i->ifa_addr)->sin_addr, ip, sizeof ip))
            snprintf(out, size, "%s/%d", ip, bits);
        break;
    }
    freeifaddrs(list);
#else
    (void)size;
#endif
    return out[0] != '\0';
}
