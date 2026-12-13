#include "pty.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)

/* ConPTY の関数は、古いヘッダーにないことがあるので、kernel32 から探す */
#include <windows.h>

typedef void *hpcon_t;
typedef HRESULT (WINAPI *create_pc_fn)(COORD, HANDLE, HANDLE, DWORD, hpcon_t *);
typedef void (WINAPI *close_pc_fn)(hpcon_t);
#define ATTR_PSEUDOCONSOLE 0x00020016

static HANDLE in_write = INVALID_HANDLE_VALUE;     /* 子への入力 */
static HANDLE out_read = INVALID_HANDLE_VALUE;     /* 子からの出力 */
static HANDLE child;
static hpcon_t console;
static close_pc_fn close_pc;
static bool done;

bool pty_start(const char *shell, int cols, int rows)
{
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    create_pc_fn create_pc = (create_pc_fn)(void *)GetProcAddress(k32, "CreatePseudoConsole");
    close_pc = (close_pc_fn)(void *)GetProcAddress(k32, "ClosePseudoConsole");
    if (!create_pc || !close_pc) {
        fprintf(stderr, "term: this Windows has no ConPTY\n");
        return false;
    }
    HANDLE in_read, out_write;
    if (!CreatePipe(&in_read, &in_write, NULL, 0) || !CreatePipe(&out_read, &out_write, NULL, 0)) {
        fprintf(stderr, "term: CreatePipe failed\n");
        return false;
    }
    COORD size = { (SHORT)cols, (SHORT)rows };
    if (create_pc(size, in_read, out_write, 0, &console) != S_OK) {
        fprintf(stderr, "term: CreatePseudoConsole failed\n");
        return false;
    }
    /* ConPTY が複製を持つので、こちらの端は閉じる */
    CloseHandle(in_read);
    CloseHandle(out_write);

    STARTUPINFOEXW si;
    memset(&si, 0, sizeof si);
    si.StartupInfo.cb = sizeof si;
    /* こちらの標準出力がパイプ（端末から起動した）だと、子はそれを受け継いでしまい、疑似コンソールに
     * 書かない。標準のハンドルは「なし」と明示して、疑似コンソールのものを使わせる */
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &attr_size);
    si.lpAttributeList = malloc(attr_size);
    if (!si.lpAttributeList || !InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &attr_size)
        || !UpdateProcThreadAttribute(si.lpAttributeList, 0, ATTR_PSEUDOCONSOLE, console, sizeof console, NULL, NULL)) {
        fprintf(stderr, "term: cannot attach the pseudo console\n");
        return false;
    }

    const char *cmd = shell && *shell ? shell : getenv("COMSPEC");
    if (!cmd || !*cmd)
        cmd = "cmd.exe";
    wchar_t wcmd[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, cmd, -1, wcmd, 1024)) {
        fprintf(stderr, "term: command too long\n");
        return false;
    }
    /* ホームのフォルダから始める */
    const wchar_t *home = _wgetenv(L"USERPROFILE");
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(NULL, wcmd, NULL, NULL, FALSE, EXTENDED_STARTUPINFO_PRESENT, NULL, home,
                        &si.StartupInfo, &pi)) {
        fprintf(stderr, "term: cannot start %s (error %lu)\n", cmd, GetLastError());
        DeleteProcThreadAttributeList(si.lpAttributeList);
        free(si.lpAttributeList);
        return false;
    }
    DeleteProcThreadAttributeList(si.lpAttributeList);
    free(si.lpAttributeList);
    CloseHandle(pi.hThread);
    child = pi.hProcess;
    done = false;
    fprintf(stderr, "term: started %s\n", cmd);
    return true;
}

size_t pty_read(char *buf, size_t size)
{
    DWORD avail = 0;
    if (out_read == INVALID_HANDLE_VALUE || !PeekNamedPipe(out_read, NULL, 0, NULL, &avail, NULL) || avail == 0)
        return 0;
    DWORD got = 0;
    if (!ReadFile(out_read, buf, avail < size ? avail : (DWORD)size, &got, NULL))
        return 0;
    return got;
}

void pty_write(const char *data, size_t len)
{
    DWORD put;
    if (in_write != INVALID_HANDLE_VALUE)
        WriteFile(in_write, data, (DWORD)len, &put, NULL);
}

bool pty_exited(void)
{
    if (!child)
        return true;
    if (!done && WaitForSingleObject(child, 0) == WAIT_OBJECT_0)
        done = true;
    return done;
}

void pty_stop(void)
{
    if (child) {
        if (!pty_exited())
            TerminateProcess(child, 0);
        CloseHandle(child);
        child = NULL;
    }
    if (console) {
        close_pc(console);
        console = NULL;
    }
    if (in_write != INVALID_HANDLE_VALUE)
        CloseHandle(in_write);
    if (out_read != INVALID_HANDLE_VALUE)
        CloseHandle(out_read);
    in_write = out_read = INVALID_HANDLE_VALUE;
}

#else /* Linux */

#include <errno.h>
#include <fcntl.h>
#include <pty.h>
#include <pwd.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

static int master = -1;
static pid_t child = -1;
static bool done;

static void exec_shell(const char *shell)
{
    char *argv[16];
    char line[1024];
    char argv0[256];
    const char *path = NULL;

    if (shell && *shell) {
        /* 指定のコマンド：空白で区切る */
        snprintf(line, sizeof line, "%s", shell);
        int n = 0;
        for (char *p = strtok(line, " \t"); p && n < 15; p = strtok(NULL, " \t"))
            argv[n++] = p;
        argv[n] = NULL;
        if (n == 0)
            _exit(127);
        execvp(argv[0], argv);
        fprintf(stderr, "term: cannot run %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }

    /* ユーザーのシェルを、ログインシェルとして（名前の頭に -）。プロファイルを読ませるため */
    path = getenv("SHELL");
    if (!path || !*path) {
        struct passwd *pw = getpwuid(getuid());
        path = pw && pw->pw_shell && *pw->pw_shell ? pw->pw_shell : "/bin/sh";
    }
    const char *base = strrchr(path, '/');
    snprintf(argv0, sizeof argv0, "-%s", base ? base + 1 : path);
    argv[0] = argv0;
    argv[1] = NULL;
    execv(path, argv);
    execl("/bin/sh", "-sh", (char *)NULL);
    _exit(127);
}

bool pty_start(const char *shell, int cols, int rows)
{
    struct winsize ws;
    memset(&ws, 0, sizeof ws);
    ws.ws_col = (unsigned short)cols;
    ws.ws_row = (unsigned short)rows;
    child = forkpty(&master, NULL, NULL, &ws);
    if (child < 0) {
        fprintf(stderr, "term: forkpty failed: %s\n", strerror(errno));
        return false;
    }
    if (child == 0) {
        /* 子：端末の種類と文字コード。skjar-ui から起動すると、環境は最小なので足す */
        setenv("TERM", "xterm-256color", 1);
        setenv("COLORTERM", "truecolor", 1);
        unsetenv("COLUMNS");
        unsetenv("LINES");
        const char *lang = getenv("LANG");
        if (!getenv("LC_ALL") && (!lang || !*lang))
            setenv("LANG", "C.UTF-8", 1);
        struct passwd *pw = getpwuid(getuid());
        const char *home = getenv("HOME");
        if ((!home || !*home) && pw && pw->pw_dir)
            setenv("HOME", home = pw->pw_dir, 1);
        if (home && chdir(home) != 0)
            (void)chdir("/");
        signal(SIGINT, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);
        exec_shell(shell);
    }
    int fl = fcntl(master, F_GETFL);
    fcntl(master, F_SETFL, fl | O_NONBLOCK);
    fcntl(master, F_SETFD, FD_CLOEXEC);
    done = false;
    return true;
}

size_t pty_read(char *buf, size_t size)
{
    if (master < 0)
        return 0;
    ssize_t r = read(master, buf, size);
    if (r > 0)
        return (size_t)r;
    if (r < 0 && errno != EAGAIN && errno != EINTR)
        done = true;    /* EIO：子とその子が、端末をすべて閉じた */
    if (r == 0)
        done = true;
    return 0;
}

void pty_write(const char *data, size_t len)
{
    while (master >= 0 && len > 0) {
        ssize_t w = write(master, data, len);
        if (w > 0) {
            data += w;
            len -= (size_t)w;
        } else if (w < 0 && errno == EAGAIN) {
            usleep(1000);   /* 子が読むのを待つ（貼り付けなど、長いときだけ） */
        } else if (w < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
}

bool pty_exited(void)
{
    if (child > 0 && !done) {
        int status;
        if (waitpid(child, &status, WNOHANG) == child) {
            child = -1;
            done = true;
        }
    }
    return done;
}

void pty_stop(void)
{
    if (child > 0) {
        kill(child, SIGHUP);
        for (int i = 0; i < 50 && waitpid(child, NULL, WNOHANG) == 0; i++)
            usleep(10000);
        if (waitpid(child, NULL, WNOHANG) == 0) {
            kill(child, SIGKILL);
            waitpid(child, NULL, 0);
        }
        child = -1;
    }
    if (master >= 0) {
        close(master);
        master = -1;
    }
}

#endif
