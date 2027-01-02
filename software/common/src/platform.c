#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE     /* F_SETPIPE_SZ */
#endif
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)

#include <windows.h>
#include <mmsystem.h>

void platform_audio_play(const char *wav_path)
{
    if (GetFileAttributesA(wav_path) == INVALID_FILE_ATTRIBUTES) {
        fprintf(stderr, "audio: no %s\n", wav_path);
        return;
    }
    if (!PlaySoundA(wav_path, NULL, SND_FILENAME | SND_ASYNC | SND_NODEFAULT))
        fprintf(stderr, "audio: cannot play %s\n", wav_path);
}

void platform_audio_stop(void)
{
    PlaySoundA(NULL, NULL, 0);
}

void platform_audio_click(const char *wav_path)
{
    PlaySoundA(wav_path, NULL, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
}

uint32_t platform_now_ms(void)
{
    return (uint32_t)GetTickCount64();
}

void platform_sleep_ms(uint32_t ms)
{
    Sleep(ms);
}

void platform_localtime(time_t t, struct tm *out)
{
    localtime_s(out, &t);
}

bool platform_run_tool(const char *script, const char *args)
{
    /* exe（software\build-windows\skjar-ui.exe）のフォルダの 1 つ上の ui\tools\ */
    char dir[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, dir, sizeof dir);
    if (n == 0 || n >= sizeof dir)
        return false;
    char *sep = strrchr(dir, '\\');
    if (!sep)
        return false;
    *sep = '\0';
    char tool[MAX_PATH + 64];
    snprintf(tool, sizeof tool, "%s\\..\\ui\\tools\\%s", dir, script);
    if (GetFileAttributesA(tool) == INVALID_FILE_ATTRIBUTES) {
        fprintf(stderr, "tool: no %s\n", tool);
        return false;
    }
    char cmd[2048];
    snprintf(cmd, sizeof cmd, "python \"%s\" %s", tool, args ? args : "");
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    /* 端末を受け継ぐ（道具の出力が UI と同じ端末に出る） */
    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        fprintf(stderr, "tool: cannot run python (error %lu)\n", (unsigned long)GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    fprintf(stderr, "tool: started %s\n", script);
    return true;
}

static HANDLE pipe_rd, pipe_proc;

/* command を動かす。out が NULL でなければ、子の標準出力をそこへつなぐ */
static HANDLE start_process(const char *command, HANDLE out)
{
    char line[4096];
    snprintf(line, sizeof line, "%s", command);
    STARTUPINFOA si = { .cb = sizeof si };
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = out ? out : GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, line, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi))
        return NULL;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

bool platform_pipe_open(const char *command)
{
    platform_pipe_close();
    SECURITY_ATTRIBUTES sa = { .nLength = sizeof sa, .bInheritHandle = TRUE };
    HANDLE wr;
    if (!CreatePipe(&pipe_rd, &wr, &sa, 4 << 20))
        return false;
    SetHandleInformation(pipe_rd, HANDLE_FLAG_INHERIT, 0);
    pipe_proc = start_process(command, wr);
    CloseHandle(wr);
    if (!pipe_proc) {
        CloseHandle(pipe_rd);
        pipe_rd = NULL;
        return false;
    }
    return true;
}

size_t platform_pipe_read(void *buf, size_t size)
{
    size_t got = 0;
    while (pipe_rd && got < size) {
        DWORD n = 0;
        if (!ReadFile(pipe_rd, (char *)buf + got, (DWORD)(size - got), &n, NULL) || n == 0)
            break;
        got += n;
    }
    return got;
}

void platform_pipe_close(void)
{
    /* 先に子を終わらせる（読む側を先に閉じると、子が書けないという誤りを出してから終わる） */
    if (pipe_proc) {
        TerminateProcess(pipe_proc, 0);
        WaitForSingleObject(pipe_proc, 2000);
        CloseHandle(pipe_proc);
    }
    pipe_proc = NULL;
    if (pipe_rd)
        CloseHandle(pipe_rd);
    pipe_rd = NULL;
}

int platform_run_wait(const char *command)
{
    HANDLE proc = start_process(command, NULL);
    if (!proc)
        return -1;
    DWORD code = 1;
    WaitForSingleObject(proc, INFINITE);
    GetExitCodeProcess(proc, &code);
    CloseHandle(proc);
    return (int)code;
}

const char *platform_exe_path(void)
{
    static char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, path, sizeof path);
    return n > 0 && n < sizeof path ? path : NULL;
}

const char *platform_temp_dir(void)
{
    const char *t = getenv("TEMP");
    return t && *t ? t : ".";
}

/* 標準入力は待たずに読めないので、別のスレッドで 1 行ずつ読んで、受け渡しの箱に入れる */
#define STDIN_SLOTS 64
#define STDIN_LEN   200      /* Deck の行（192 バイトまで）が入る */
static char stdin_lines[STDIN_SLOTS][STDIN_LEN];
static int stdin_head, stdin_count;
static CRITICAL_SECTION stdin_lock;
static bool stdin_started;

static DWORD WINAPI stdin_thread(LPVOID arg)
{
    (void)arg;
    char line[STDIN_LEN];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = '\0';
        EnterCriticalSection(&stdin_lock);
        if (stdin_count < STDIN_SLOTS) {
            snprintf(stdin_lines[(stdin_head + stdin_count) % STDIN_SLOTS], STDIN_LEN, "%s", line);
            stdin_count++;
        }
        LeaveCriticalSection(&stdin_lock);
    }
    return 0;
}

bool platform_read_stdin_line(char *buf, size_t size)
{
    if (!stdin_started) {
        InitializeCriticalSection(&stdin_lock);
        CreateThread(NULL, 0, stdin_thread, NULL, 0, NULL);
        stdin_started = true;
    }
    bool got = false;
    EnterCriticalSection(&stdin_lock);
    if (stdin_count > 0) {
        snprintf(buf, size, "%s", stdin_lines[stdin_head]);
        stdin_head = (stdin_head + 1) % STDIN_SLOTS;
        stdin_count--;
        got = true;
    }
    LeaveCriticalSection(&stdin_lock);
    return got;
}

#else

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

static pid_t audio_pid = -1;

/* aplay（Raspberry Pi OS に入っている）を子のプロセスで動かす */
void platform_audio_play(const char *wav_path)
{
    if (access(wav_path, R_OK) != 0) {
        fprintf(stderr, "audio: no %s\n", wav_path);
        return;
    }
    platform_audio_stop();
    pid_t pid = fork();
    if (pid == 0) {
        execlp("aplay", "aplay", "-q", wav_path, (char *)NULL);
        _exit(127);
    }
    audio_pid = pid;
}

void platform_audio_stop(void)
{
    if (audio_pid > 0) {
        kill(audio_pid, SIGTERM);
        waitpid(audio_pid, NULL, 0);
        audio_pid = -1;
    }
}

/* キーの音：1 回ごとに aplay を動かす。終わった子は、次に鳴らすときに片付ける */
#define CLICK_SLOTS 8
static pid_t click_pids[CLICK_SLOTS];

void platform_audio_click(const char *wav_path)
{
    int slot = -1;
    for (int i = 0; i < CLICK_SLOTS; i++) {
        if (click_pids[i] > 0 && waitpid(click_pids[i], NULL, WNOHANG) != 0)
            click_pids[i] = 0;
        if (click_pids[i] <= 0 && slot < 0)
            slot = i;
    }
    if (slot < 0)
        return;     /* 鳴っている音が多すぎる。この 1 回は鳴らさない */
    pid_t pid = fork();
    if (pid == 0) {
        execlp("aplay", "aplay", "-q", wav_path, (char *)NULL);
        _exit(127);
    }
    click_pids[slot] = pid > 0 ? pid : 0;
}

uint32_t platform_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

void platform_sleep_ms(uint32_t ms)
{
    usleep(ms * 1000);
}

void platform_localtime(time_t t, struct tm *out)
{
    localtime_r(&t, out);
}

bool platform_read_stdin_line(char *buf, size_t size)
{
    static char acc[200];       /* Deck の行（192 バイトまで）が入る */
    static size_t len;
    struct pollfd p = { .fd = 0, .events = POLLIN };
    while (poll(&p, 1, 0) > 0 && (p.revents & POLLIN)) {
        char c;
        if (read(0, &c, 1) != 1)
            return false;
        if (c == '\r')
            continue;
        if (c == '\n') {
            acc[len] = '\0';
            snprintf(buf, size, "%s", acc);
            len = 0;
            return true;
        }
        if (len < sizeof acc - 1)
            acc[len++] = c;
    }
    return false;
}

static int pipe_fd = -1;
static pid_t pipe_pid = -1;

bool platform_pipe_open(const char *command)
{
    platform_pipe_close();
    int fd[2];
    if (pipe(fd) != 0)
        return false;
    char line[4096];
    snprintf(line, sizeof line, "exec %s", command);    /* シェルを残さない（止めるときに、子そのものへ届くように） */
    pid_t pid = fork();
    if (pid < 0) {
        close(fd[0]);
        close(fd[1]);
        return false;
    }
    if (pid == 0) {
        dup2(fd[1], STDOUT_FILENO);
        close(fd[0]);
        close(fd[1]);
        execl("/bin/sh", "sh", "-c", line, (char *)NULL);
        _exit(127);
    }
    close(fd[1]);
#if defined(F_SETPIPE_SZ)
    fcntl(fd[0], F_SETPIPE_SZ, 1 << 20);        /* 読まない間も、子が先へ進めるように（初めは 64 KB）。だめでも動く */
#endif
    pipe_fd = fd[0];
    pipe_pid = pid;
    return true;
}

size_t platform_pipe_read(void *buf, size_t size)
{
    size_t got = 0;
    while (pipe_fd >= 0 && got < size) {
        ssize_t n = read(pipe_fd, (char *)buf + got, size - got);
        if (n <= 0)
            break;
        got += (size_t)n;
    }
    return got;
}

void platform_pipe_close(void)
{
    if (pipe_pid > 0)
        kill(pipe_pid, SIGTERM);
    if (pipe_fd >= 0)
        close(pipe_fd);     /* 書くのを待っている子が、ここで抜ける */
    pipe_fd = -1;
    if (pipe_pid > 0)
        waitpid(pipe_pid, NULL, 0);
    pipe_pid = -1;
}

int platform_run_wait(const char *command)
{
    int st = system(command);
    return st == -1 ? -1 : WEXITSTATUS(st);
}

const char *platform_exe_path(void)
{
    static char path[1024];
    ssize_t n = readlink("/proc/self/exe", path, sizeof path - 1);
    if (n <= 0)
        return NULL;
    path[n] = '\0';
    return path;
}

const char *platform_temp_dir(void)
{
    return access("/dev/shm", W_OK) == 0 ? "/dev/shm" : "/tmp";
}

bool platform_run_tool(const char *script, const char *args)
{
    (void)script;
    (void)args;
    return false;
}

#endif
