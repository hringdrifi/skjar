/* Loop MIDI I/O. Only the interactive player opens hardware. */
#include "midi_out.h"
#include <stdlib.h>
#include <stdio.h>

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
static HMIDIOUT device;
static HMIDIIN input;
static DWORD queue[512];
static volatile LONG head, tail;

/* WinMM callback only queues messages. All engine/UI work is done on poll. */
static void CALLBACK receive(HMIDIIN in, UINT msg, DWORD_PTR user, DWORD_PTR data, DWORD_PTR time)
{
    (void)in; (void)user; (void)time;
    if (msg != MIM_DATA && msg != MIM_MOREDATA)
        return;
    LONG pos = InterlockedCompareExchange(&head, 0, 0);
    LONG next = (pos + 1) % 512;
    if (next != InterlockedCompareExchange(&tail, 0, 0)) {
        queue[pos] = (DWORD)data;
        InterlockedExchange(&head, next);
    }
}

bool midi_input_open(const char *port)
{
    char *end;
    long id = port ? strtol(port, &end, 10) : 0;
    if (port && (!*port || *end || id < 0 || (unsigned long)id >= midiInGetNumDevs()))
        return false;
    if (midiInOpen(&input, (UINT)id, (DWORD_PTR)receive, 0, CALLBACK_FUNCTION) != MMSYSERR_NOERROR)
        return false;
    if (midiInStart(input) == MMSYSERR_NOERROR)
        return true;
    midi_input_close();
    return false;
}

bool midi_input_read(int *status, int *note, int *velocity)
{
    LONG pos = InterlockedCompareExchange(&tail, 0, 0);
    if (pos == InterlockedCompareExchange(&head, 0, 0))
        return false;
    DWORD msg = queue[pos];
    InterlockedExchange(&tail, (pos + 1) % 512);
    *status = msg & 255;
    *note = (msg >> 8) & 127;
    *velocity = (msg >> 16) & 127;
    return true;
}

void midi_input_close(void)
{
    if (input) {
        midiInStop(input);
        midiInReset(input);
        midiInClose(input);
        input = NULL;
    }
}

bool midi_open(const char *port)
{
    char *end;
    long id = port ? strtol(port, &end, 10) : 0;
    if (port && (!*port || *end || id < 0 || (unsigned long)id >= midiOutGetNumDevs()))
        return false;
    return midiOutOpen(&device, (UINT)id, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR;
}

void midi_send(int status, int note, int velocity)
{
    if (midiOutShortMsg(device, status | (note << 8) | (velocity << 16)) != MMSYSERR_NOERROR)
        fprintf(stderr, "MIDI output failed\\n");
}

void midi_close(void)
{
    if (device)
        midiOutClose(device);
}
#else
#include <fcntl.h>
#include <glob.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
static int fd = -1, input = -1;

static int open_port(const char *port, int flags)
{
    glob_t matches = {0};
    if (!port && glob("/dev/snd/midiC*D*", 0, NULL, &matches) == 0)
        port = matches.gl_pathv[0];
    int result = -1;
    struct stat info;
    if (port && stat(port, &info) == 0 && S_ISCHR(info.st_mode))
        result = open(port, flags | O_NONBLOCK | O_CLOEXEC);
    globfree(&matches);
    return result;
}

bool midi_open(const char *port)
{
    fd = open_port(port, O_WRONLY);
    return fd >= 0;
}

bool midi_input_open(const char *port)
{
    input = open_port(port, O_RDONLY);
    return input >= 0;
}

void midi_input_close(void)
{
    if (input >= 0)
        close(input);
    input = -1;
}

bool midi_input_read(int *status, int *note, int *velocity)
{
    static int running, first = -1;
    unsigned char b;
    /* Realtime bytes can occur between any two bytes of a running status. */
    for (int i = 0; i < 256 && input >= 0 && read(input, &b, 1) == 1; i++) {
        if (b >= 0xf8) {
            *status = b;
            *note = *velocity = 0;
            return true;
        }
        if (b & 128) {
            running = b < 0xf0 ? b : 0;
            first = -1;
        } else if ((running & 0xe0) == 0x80) {
            if (first < 0) {
                first = b;
            } else {
                *status = running;
                *note = first;
                *velocity = b;
                first = -1;
                return true;
            }
        }
    }
    return false;
}

void midi_send(int status, int note, int velocity)
{
    unsigned char msg[] = { status, note, velocity };
    ssize_t size = status >= 0xf8 ? 1 : 3;
    ssize_t n;
    do {
        n = write(fd, msg, (size_t)size);
    } while (n < 0 && errno == EINTR);
    if (n != size)
        fprintf(stderr, "MIDI output failed\\n");
}

void midi_close(void)
{
    if (fd >= 0)
        close(fd);
}
#endif
