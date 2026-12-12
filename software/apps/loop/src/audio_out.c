#include "audio_out.h"

#include <stdio.h>
#include <string.h>

#define BLOCK_FRAMES 256

static engine_t *engine;
static volatile bool failed;
static volatile bool stopping;

bool audio_failed(void)
{
    return failed;
}

#if defined(_WIN32)

#include <windows.h>
#include <mmsystem.h>

#define NBUF        4
#define BUF_FRAMES  960             /* 20 ms */

static CRITICAL_SECTION lock;
static bool lock_ready;
static HANDLE thread;
static HANDLE event;
static HWAVEOUT wo;
static WAVEHDR hdr[NBUF];
static int16_t bufs[NBUF][BUF_FRAMES * 2];

void audio_lock(void)
{
    if (lock_ready)
        EnterCriticalSection(&lock);
}

void audio_unlock(void)
{
    if (lock_ready)
        LeaveCriticalSection(&lock);
}

static void fill(int i)
{
    EnterCriticalSection(&lock);
    engine_render(engine, bufs[i], BUF_FRAMES);
    LeaveCriticalSection(&lock);
    hdr[i].dwFlags &= ~WHDR_DONE;
    waveOutWrite(wo, &hdr[i], sizeof hdr[i]);
}

static DWORD WINAPI run(LPVOID arg)
{
    (void)arg;
    for (int i = 0; i < NBUF; i++)
        fill(i);
    while (!stopping) {
        WaitForSingleObject(event, 100);
        for (int i = 0; i < NBUF && !stopping; i++)
            if (hdr[i].dwFlags & WHDR_DONE)
                fill(i);
    }
    return 0;
}

bool audio_open(engine_t *e, const char *device)
{
    (void)device;
    engine = e;
    InitializeCriticalSection(&lock);
    lock_ready = true;
    WAVEFORMATEX fmt;
    memset(&fmt, 0, sizeof fmt);
    fmt.wFormatTag = WAVE_FORMAT_PCM;
    fmt.nChannels = 2;
    fmt.nSamplesPerSec = ENGINE_RATE;
    fmt.wBitsPerSample = 16;
    fmt.nBlockAlign = 4;
    fmt.nAvgBytesPerSec = ENGINE_RATE * 4;
    event = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (waveOutOpen(&wo, WAVE_MAPPER, &fmt, (DWORD_PTR)event, 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
        failed = true;
        return false;
    }
    for (int i = 0; i < NBUF; i++) {
        memset(&hdr[i], 0, sizeof hdr[i]);
        hdr[i].lpData = (LPSTR)bufs[i];
        hdr[i].dwBufferLength = sizeof bufs[i];
        waveOutPrepareHeader(wo, &hdr[i], sizeof hdr[i]);
    }
    thread = CreateThread(NULL, 0, run, NULL, 0, NULL);
    if (thread)
        SetThreadPriority(thread, THREAD_PRIORITY_TIME_CRITICAL);
    return thread != NULL;
}

void audio_close(void)
{
    if (!thread)
        return;
    stopping = true;
    SetEvent(event);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    thread = NULL;
    waveOutReset(wo);
    for (int i = 0; i < NBUF; i++)
        waveOutUnprepareHeader(wo, &hdr[i], sizeof hdr[i]);
    waveOutClose(wo);
    CloseHandle(event);
}

#else /* Linux */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef F_SETPIPE_SZ
#define F_SETPIPE_SZ 1031
#endif

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t thread;
static bool thread_running;
static int pipe_fd = -1;
static pid_t child = -1;

void audio_lock(void)
{
    pthread_mutex_lock(&lock);
}

void audio_unlock(void)
{
    pthread_mutex_unlock(&lock);
}

static bool write_all(const void *buf, size_t n)
{
    const unsigned char *p = buf;
    while (n > 0) {
        ssize_t w = write(pipe_fd, p, n);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        p += w;
        n -= (size_t)w;
    }
    return true;
}

static void *run(void *arg)
{
    (void)arg;
    static int16_t buf[BLOCK_FRAMES * 2];
    while (!stopping) {
        pthread_mutex_lock(&lock);
        engine_render(engine, buf, BLOCK_FRAMES);
        pthread_mutex_unlock(&lock);
        /* パイプが小さいので、ここで待つことが鳴らす速さに合わせることになる */
        if (!write_all(buf, sizeof buf)) {
            failed = true;
            break;
        }
    }
    return NULL;
}

bool audio_open(engine_t *e, const char *device)
{
    engine = e;
    signal(SIGPIPE, SIG_IGN);
    int fds[2];
    if (pipe(fds) != 0) {
        failed = true;
        return false;
    }
    child = fork();
    if (child < 0) {
        close(fds[0]);
        close(fds[1]);
        failed = true;
        return false;
    }
    if (child == 0) {
        dup2(fds[0], 0);
        close(fds[0]);
        close(fds[1]);
        char rate[16];
        snprintf(rate, sizeof rate, "%d", ENGINE_RATE);
        if (device)
            execlp("aplay", "aplay", "-q", "-D", device, "-t", "raw", "-f", "S16_LE", "-r", rate, "-c", "2",
                   "--buffer-time=30000", "--period-time=7500", (char *)NULL);
        else
            execlp("aplay", "aplay", "-q", "-t", "raw", "-f", "S16_LE", "-r", rate, "-c", "2",
                   "--buffer-time=30000", "--period-time=7500", (char *)NULL);
        _exit(127);
    }
    close(fds[0]);
    pipe_fd = fds[1];
    fcntl(pipe_fd, F_SETFD, FD_CLOEXEC);
    if (fcntl(pipe_fd, F_SETPIPE_SZ, 4096) < 0)
        fprintf(stderr, "cannot shrink the audio pipe (%s); the sound will lag\n", strerror(errno));
    if (pthread_create(&thread, NULL, run, NULL) != 0) {
        failed = true;
        return false;
    }
    thread_running = true;
    return true;
}

void audio_close(void)
{
    stopping = true;
    if (pipe_fd >= 0) {
        /* 書いている途中で待っているスレッドを起こすため、先に子を止める */
        if (child > 0)
            kill(child, SIGTERM);
    }
    if (thread_running) {
        pthread_join(thread, NULL);
        thread_running = false;
    }
    if (pipe_fd >= 0) {
        close(pipe_fd);
        pipe_fd = -1;
    }
    if (child > 0) {
        waitpid(child, NULL, 0);
        child = -1;
    }
}

#endif
