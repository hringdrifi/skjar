#include "muse_proc.h"

#include <stdio.h>
#include <string.h>

#if defined(_WIN32)

#include <windows.h>

static HANDLE child = NULL;
static HANDLE to_child = NULL;      /* 子の標準入力へ */
static HANDLE from_child = NULL;    /* 子の標準出力から */

bool muse_proc_start(const char *command)
{
    muse_proc_stop();

    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE in_read = NULL, out_write = NULL;
    if (!CreatePipe(&in_read, &to_child, &sa, 0) || !CreatePipe(&from_child, &out_write, &sa, 0)) {
        fprintf(stderr, "muse: cannot create pipes\n");
        return false;
    }
    /* こちら側の端は、子に引き継がせない */
    SetHandleInformation(to_child, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(from_child, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = in_read;
    si.hStdOutput = out_write;
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);

    /* cmd.exe を通す（PATH の node や ssh を探し、引用符もシェルと同じに読む） */
    char line[2100];
    snprintf(line, sizeof line, "cmd.exe /d /s /c \"%s\"", command);
    PROCESS_INFORMATION pi;
    BOOL ok = CreateProcessA(NULL, line, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(in_read);
    CloseHandle(out_write);
    if (!ok) {
        fprintf(stderr, "muse: cannot start: %s\n", command);
        CloseHandle(to_child);
        CloseHandle(from_child);
        to_child = from_child = NULL;
        return false;
    }
    CloseHandle(pi.hThread);
    child = pi.hProcess;
    return true;
}

int muse_proc_read(char *buf, size_t size)
{
    if (!from_child)
        return -1;
    DWORD avail = 0;
    if (!PeekNamedPipe(from_child, NULL, 0, NULL, &avail, NULL))
        return -1;      /* 子が終わって、パイプが閉じた */
    if (avail == 0)
        return 0;
    DWORD got = 0;
    DWORD want = avail < size ? avail : (DWORD)size;
    if (!ReadFile(from_child, buf, want, &got, NULL))
        return -1;
    return (int)got;
}

bool muse_proc_write(const char *data, size_t size)
{
    if (!to_child)
        return false;
    while (size > 0) {
        DWORD put = 0;
        if (!WriteFile(to_child, data, (DWORD)size, &put, NULL))
            return false;
        data += put;
        size -= put;
    }
    return true;
}

void muse_proc_stop(void)
{
    if (to_child)
        CloseHandle(to_child);
    to_child = NULL;
    if (child) {
        /* 自分で終わるのを少し待ち、終わらなければ止める */
        if (WaitForSingleObject(child, 1500) != WAIT_OBJECT_0)
            TerminateProcess(child, 1);
        CloseHandle(child);
    }
    child = NULL;
    if (from_child)
        CloseHandle(from_child);
    from_child = NULL;
}

#else /* Linux */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static pid_t child = -1;
static int to_child = -1;
static int from_child = -1;

bool muse_proc_start(const char *command)
{
    muse_proc_stop();

    int in_pipe[2], out_pipe[2];
    if (pipe(in_pipe) != 0)
        return false;
    if (pipe(out_pipe) != 0) {
        close(in_pipe[0]);
        close(in_pipe[1]);
        return false;
    }
    /* 子が先に終わっていても、書き込みでこのアプリが落ちないように */
    signal(SIGPIPE, SIG_IGN);

    child = fork();
    if (child < 0) {
        fprintf(stderr, "muse: fork failed: %s\n", strerror(errno));
        close(in_pipe[0]);
        close(in_pipe[1]);
        close(out_pipe[0]);
        close(out_pipe[1]);
        return false;
    }
    if (child == 0) {
        dup2(in_pipe[0], STDIN_FILENO);
        dup2(out_pipe[1], STDOUT_FILENO);
        close(in_pipe[0]);
        close(in_pipe[1]);
        close(out_pipe[0]);
        close(out_pipe[1]);
        /* 端末のシグナル（Ctrl+C）を親と別に受けるよう、別のグループにする */
        setpgid(0, 0);
        /* 画面や UART など、親が開いているものを渡さない */
        for (int fd = 3; fd < 256; fd++)
            close(fd);
        execl("/bin/sh", "sh", "-c", command, (char *)NULL);
        _exit(127);
    }
    close(in_pipe[0]);
    close(out_pipe[1]);
    to_child = in_pipe[1];
    from_child = out_pipe[0];
    fcntl(from_child, F_SETFL, fcntl(from_child, F_GETFL) | O_NONBLOCK);
    fcntl(to_child, F_SETFD, FD_CLOEXEC);
    fcntl(from_child, F_SETFD, FD_CLOEXEC);
    return true;
}

int muse_proc_read(char *buf, size_t size)
{
    if (from_child < 0)
        return -1;
    ssize_t r = read(from_child, buf, size);
    if (r > 0)
        return (int)r;
    if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
        return 0;
    return -1;      /* 0 は、子が標準出力を閉じた（終わった） */
}

bool muse_proc_write(const char *data, size_t size)
{
    if (to_child < 0)
        return false;
    while (size > 0) {
        ssize_t w = write(to_child, data, size);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        data += w;
        size -= (size_t)w;
    }
    return true;
}

void muse_proc_stop(void)
{
    if (to_child >= 0)
        close(to_child);
    to_child = -1;
    if (child > 0) {
        /* 自分で終わるのを少し待ち、終わらなければ止める */
        for (int i = 0; i < 15; i++) {
            if (waitpid(child, NULL, WNOHANG) != 0) {
                child = -1;
                break;
            }
            usleep(100 * 1000);
        }
        if (child > 0) {
            kill(-child, SIGTERM);
            waitpid(child, NULL, 0);
        }
    }
    child = -1;
    if (from_child >= 0)
        close(from_child);
    from_child = -1;
}

#endif
