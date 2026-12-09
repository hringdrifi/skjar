#include "mic.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#include <mmsystem.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ---- 作る音（確認用） ---- */

static bool tone_on;
static double tone_hz;
static double tone_phase;       /* 0〜1 */
static double tone_vib;         /* ゆらぎの位相 */

void mic_open_tone(double hz)
{
    tone_on = true;
    tone_hz = hz;
    tone_phase = 0.0;
    tone_vib = 0.0;
}

static int tone_read(int16_t *out, int max, uint32_t elapsed_ms)
{
    int n = (int)((uint64_t)elapsed_ms * MIC_RATE / 1000);
    if (n > max)
        n = max;
    for (int i = 0; i < n; i++) {
        /* ほんの少し揺らす（±2 セント、5 Hz）。弦をはじいたような倍音（1/k で減る 6 本） */
        tone_vib += 5.0 / MIC_RATE;
        double f = tone_hz * pow(2.0, 0.02 / 12.0 * sin(2.0 * M_PI * tone_vib));
        tone_phase += f / MIC_RATE;
        tone_phase -= floor(tone_phase);
        double v = 0.0;
        for (int k = 1; k <= 6; k++)
            v += sin(2.0 * M_PI * k * tone_phase) / k;
        out[i] = (int16_t)(v * 0.18 * 32767.0);
    }
    return n;
}

#if defined(_WIN32)

/* ---- Windows：waveIn ---- */

#define WIN_BUFS    8
#define WIN_SAMPLES 960         /* 20 ms */

static HWAVEIN wave_in;
static WAVEHDR headers[WIN_BUFS];
static int16_t buffers[WIN_BUFS][WIN_SAMPLES];
static int next_buf;            /* 次に終わるはずのバッファ */
static int taken;               /* そのバッファから読んだサンプルの数 */

bool mic_open(const char *device)
{
    (void)device;
    WAVEFORMATEX fmt;
    memset(&fmt, 0, sizeof fmt);
    fmt.wFormatTag = WAVE_FORMAT_PCM;
    fmt.nChannels = 1;
    fmt.nSamplesPerSec = MIC_RATE;
    fmt.wBitsPerSample = 16;
    fmt.nBlockAlign = 2;
    fmt.nAvgBytesPerSec = MIC_RATE * 2;
    if (waveInOpen(&wave_in, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        fprintf(stderr, "cannot open the microphone (waveIn)\n");
        wave_in = NULL;
        return false;
    }
    for (int i = 0; i < WIN_BUFS; i++) {
        memset(&headers[i], 0, sizeof headers[i]);
        headers[i].lpData = (LPSTR)buffers[i];
        headers[i].dwBufferLength = sizeof buffers[i];
        waveInPrepareHeader(wave_in, &headers[i], sizeof headers[i]);
        waveInAddBuffer(wave_in, &headers[i], sizeof headers[i]);
    }
    next_buf = 0;
    taken = 0;
    waveInStart(wave_in);
    return true;
}

int mic_read(int16_t *out, int max, uint32_t elapsed_ms)
{
    if (tone_on)
        return tone_read(out, max, elapsed_ms);
    if (!wave_in)
        return -1;
    int n = 0;
    while (n < max) {
        WAVEHDR *h = &headers[next_buf];
        if (!(h->dwFlags & WHDR_DONE))
            break;
        int have = (int)(h->dwBytesRecorded / 2) - taken;
        int k = have < max - n ? have : max - n;
        memcpy(out + n, buffers[next_buf] + taken, (size_t)k * 2);
        n += k;
        taken += k;
        if (taken >= (int)(h->dwBytesRecorded / 2)) {
            /* 読み終えたバッファを録音に戻す */
            h->dwFlags &= ~WHDR_DONE;
            waveInAddBuffer(wave_in, h, sizeof *h);
            next_buf = (next_buf + 1) % WIN_BUFS;
            taken = 0;
        }
    }
    return n;
}

void mic_close(void)
{
    tone_on = false;
    if (!wave_in)
        return;
    waveInReset(wave_in);
    for (int i = 0; i < WIN_BUFS; i++)
        waveInUnprepareHeader(wave_in, &headers[i], sizeof headers[i]);
    waveInClose(wave_in);
    wave_in = NULL;
}

#else

/* ---- Linux：arecord ---- */

static pid_t child = -1;
static int pipe_fd = -1;
static unsigned char odd_byte;  /* 2 バイトのサンプルの、前に読んだ 1 バイト目 */
static bool has_odd;

bool mic_open(const char *device)
{
    int fds[2];
    if (pipe(fds) != 0) {
        perror("pipe");
        return false;
    }
    child = fork();
    if (child < 0) {
        perror("fork");
        close(fds[0]);
        close(fds[1]);
        return false;
    }
    if (child == 0) {
        dup2(fds[1], STDOUT_FILENO);
        close(fds[0]);
        close(fds[1]);
        if (device)
            execlp("arecord", "arecord", "-q", "-D", device, "-t", "raw", "-f", "S16_LE", "-c", "1",
                   "-r", "48000", "-", (char *)NULL);
        else
            execlp("arecord", "arecord", "-q", "-t", "raw", "-f", "S16_LE", "-c", "1", "-r", "48000", "-",
                   (char *)NULL);
        _exit(127);
    }
    close(fds[1]);
    pipe_fd = fds[0];
    fcntl(pipe_fd, F_SETFL, fcntl(pipe_fd, F_GETFL) | O_NONBLOCK);
    fcntl(pipe_fd, F_SETFD, FD_CLOEXEC);
    has_odd = false;
    return true;
}

int mic_read(int16_t *out, int max, uint32_t elapsed_ms)
{
    if (tone_on)
        return tone_read(out, max, elapsed_ms);
    if (pipe_fd < 0)
        return -1;
    unsigned char *bytes = (unsigned char *)out;
    int n = 0;
    if (has_odd && max > 0) {
        bytes[0] = odd_byte;
        n = 1;
    }
    ssize_t r = read(pipe_fd, bytes + n, (size_t)max * 2 - (size_t)n);
    if (r == 0)
        return -1;                      /* arecord が終わった */
    if (r < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            r = 0;
        else
            return -1;
    }
    n += (int)r;
    has_odd = (n & 1) != 0;
    if (has_odd)
        odd_byte = bytes[n - 1];
    return n / 2;                       /* 実機の CM0 も PC も little endian（S16_LE をそのまま読む） */
}

void mic_close(void)
{
    tone_on = false;
    if (pipe_fd >= 0) {
        close(pipe_fd);
        pipe_fd = -1;
    }
    if (child > 0) {
        kill(child, SIGTERM);
        waitpid(child, NULL, 0);
        child = -1;
    }
}

#endif
