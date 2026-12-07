#include "music_player.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "music.h"

#define MAX_TRACKS 5000
#define MAX_DEPTH 4             /* 曲のフォルダの下を、何段まで見るか */

typedef struct {
    char **paths;
    int count, room;
} list_t;

static void list_add(list_t *l, const char *path)
{
    if (l->count >= MAX_TRACKS)
        return;
    if (l->count == l->room) {
        int room = l->room ? l->room * 2 : 64;
        char **p = realloc(l->paths, (size_t)room * sizeof *p);
        if (!p)
            return;
        l->paths = p;
        l->room = room;
    }
    size_t n = strlen(path) + 1;
    char *copy = malloc(n);
    if (!copy)
        return;
    memcpy(copy, path, n);
    l->paths[l->count++] = copy;
}

#if defined(_WIN32)

#include <windows.h>

/* ファイル名は UTF-16 で読み、UTF-8 にして持つ（日本語の曲名を、そのまま画面に出せるように） */
static bool to_wide(const char *utf8, wchar_t *out, int size)
{
    return MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, size) > 0;
}

static void scan_dir(list_t *l, const char *dir, int depth)
{
    char pattern[1024];
    wchar_t wide[1024];
    snprintf(pattern, sizeof pattern, "%s\\*", dir);
    if (!to_wide(pattern, wide, 1024))
        return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(wide, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        char name[600], path[1024];
        if (fd.cFileName[0] == L'.' ||
            WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof name, NULL, NULL) <= 0)
            continue;
        if (snprintf(path, sizeof path, "%s\\%s", dir, name) >= (int)sizeof path)
            continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth < MAX_DEPTH)
                scan_dir(l, path, depth + 1);
        } else if (music_is_audio_file(name)) {
            list_add(l, path);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static HANDLE proc;

/* 一時停止：プロセスのスレッドをまとめて止める・動かす（ntdll の NtSuspendProcess / NtResumeProcess） */
static void suspend(bool on)
{
    typedef LONG(NTAPI *fn_t)(HANDLE);
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    FARPROC f = ntdll ? GetProcAddress(ntdll, on ? "NtSuspendProcess" : "NtResumeProcess") : NULL;
    if (f && proc)
        ((fn_t)(void (*)(void))f)(proc);
}

bool player_start(const char *path, int volume)
{
    player_stop();
    char cmd[1400];
    wchar_t wide[1400];
    snprintf(cmd, sizeof cmd, "ffplay -nodisp -autoexit -loglevel error -volume %d \"%s\"", volume, path);
    if (!to_wide(cmd, wide, 1400))
        return false;
    STARTUPINFOW si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(NULL, wide, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi))
        return false;
    CloseHandle(pi.hThread);
    proc = pi.hProcess;
    return true;
}

void player_pause(bool paused)
{
    suspend(paused);
}

void player_stop(void)
{
    if (!proc)
        return;
    TerminateProcess(proc, 0);
    WaitForSingleObject(proc, 2000);
    CloseHandle(proc);
    proc = NULL;
}

bool player_running(void)
{
    if (!proc)
        return false;
    if (WaitForSingleObject(proc, 0) == WAIT_TIMEOUT)
        return true;
    CloseHandle(proc);
    proc = NULL;
    return false;
}

void player_set_volume(const char *mixer, int volume)
{
    /* Windows では、鳴っている曲の音量は変えられない（次の曲から、ffplay の -volume で効く） */
    (void)mixer;
    (void)volume;
}

uint32_t player_now_ms(void)
{
    return (uint32_t)GetTickCount64();
}

#else

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void scan_dir(list_t *l, const char *dir, int depth)
{
    DIR *d = opendir(dir);
    if (!d)
        return;
    for (struct dirent *e; (e = readdir(d)) != NULL;) {
        char path[1024];
        struct stat st;
        if (e->d_name[0] == '.' ||
            snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path || stat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth < MAX_DEPTH)
                scan_dir(l, path, depth + 1);
        } else if (S_ISREG(st.st_mode) && music_is_audio_file(e->d_name)) {
            list_add(l, path);
        }
    }
    closedir(d);
}

/* ffmpeg（復号）と aplay（鳴らす）。2 つを 1 つのプロセスグループ（番号は ffmpeg の pid）に入れて、
 * まとめて止める・動かす・終わらせる。シェルは通さない（曲名にどんな字があってもよいように） */
static pid_t decoder = -1, output = -1;

static void null_fd(int fd, int flags)
{
    int n = open("/dev/null", flags);
    if (n >= 0) {
        dup2(n, fd);
        close(n);
    }
}

bool player_start(const char *path, int volume)
{
    (void)volume;       /* 音量は ALSA のコントロールで決める（player_set_volume） */
    player_stop();
    int fd[2];
    if (pipe(fd) != 0)
        return false;
    decoder = fork();
    if (decoder == 0) {
        setpgid(0, 0);
        null_fd(STDIN_FILENO, O_RDONLY);
        dup2(fd[1], STDOUT_FILENO);
        close(fd[0]);
        close(fd[1]);
        /* -vn：ジャケットの絵（映像として入っている）は読まない */
        execlp("ffmpeg", "ffmpeg", "-loglevel", "error", "-nostdin", "-i", path, "-vn", "-f", "wav", "-",
               (char *)NULL);
        _exit(127);
    }
    if (decoder > 0) {
        setpgid(decoder, decoder);      /* 子の側とどちらが先でも、同じ結果になる */
        output = fork();
        if (output == 0) {
            setpgid(0, decoder);
            dup2(fd[0], STDIN_FILENO);
            close(fd[0]);
            close(fd[1]);
            execlp("aplay", "aplay", "-q", "-", (char *)NULL);
            _exit(127);
        }
        if (output > 0)
            setpgid(output, decoder);
    }
    close(fd[0]);
    close(fd[1]);
    if (decoder > 0 && output > 0)
        return true;
    player_stop();
    return false;
}

void player_pause(bool paused)
{
    if (decoder > 0)
        kill(-decoder, paused ? SIGSTOP : SIGCONT);
}

void player_stop(void)
{
    if (decoder > 0) {
        /* 止めてある（SIGSTOP）プロセスにも届くように、先に動かす */
        kill(-decoder, SIGCONT);
        kill(-decoder, SIGTERM);
        waitpid(decoder, NULL, 0);
    }
    if (output > 0)
        waitpid(output, NULL, 0);
    decoder = output = -1;
}

bool player_running(void)
{
    if (output <= 0)
        return false;
    if (waitpid(output, NULL, WNOHANG) == 0)
        return true;
    /* aplay が終わった（曲の終わり。鳴らせなかったときも）。ffmpeg が残っていれば終わらせる */
    output = -1;
    player_stop();
    return false;
}

void player_set_volume(const char *mixer, int volume)
{
    static bool warned;
    if (!mixer || !mixer[0])
        return;
    char value[24];
    if (volume <= 0)
        snprintf(value, sizeof value, "0%%");
    else
        snprintf(value, sizeof value, "%.1fdB", (volume > 100 ? 0 : volume - 100) * 0.5);
    pid_t pid = fork();
    if (pid == 0) {
        null_fd(STDOUT_FILENO, O_WRONLY);
        null_fd(STDERR_FILENO, O_WRONLY);
        /* --：負の値（-20.0dB）を、オプションと読ませない */
        execlp("amixer", "amixer", "-q", "sset", mixer, "--", value, (char *)NULL);
        _exit(127);
    }
    int st = 0;
    if (pid > 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0)
        return;
    if (!warned)
        fprintf(stderr, "music: cannot set the volume (amixer sset '%s' -- %s)\n", mixer, value);
    warned = true;
}

uint32_t player_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

#endif

int player_scan(const char *dir, char ***paths)
{
    list_t l = { 0 };
    scan_dir(&l, dir, 0);
    *paths = l.paths;
    return l.count;
}
