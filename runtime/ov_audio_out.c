// nn::audio AudioOut on the host: Super Mario Galaxy 2 (Hagi's DSP) plays its mix through AudioOut, the Switch's
// plain PCM output; it never opens the audio renderer (audren:u). The SDK opens audout:u, which is not served; these
// overrides replace the 12 AudioOut calls main imports.
// The game appends AudioOutBuffers of interleaved PCM16 (48 kHz, the channel count it opened with) and takes back the
// ones played with GetReleasedAudioOutBuffer when the out's system event fires. Here an SDL3 stream pulls the queued
// buffers in order; each buffer done moves to the released queue and signals the event. AudioOutBuffer keeps its SDK
// layout ({next, buffer, bufferSize, size, offset}: the game may read it inline); progress through a buffer is kept
// here. GALAXY_VOLUME scales the output; GALAXY_AUDIO=none (or no device) plays nothing and releases at the real-time rate.
// ponytail: one AudioOut at a time, which is what the game opens; a table if it ever opens two.
#include <stdint.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "cfg.h"
#include "host.h"
#include "platform/platform.h"

enum { QUEUE = 64, RATE = 48000 };

typedef struct {
    uint64_t next, buffer, buffer_size, size, offset;
} AudioOutBuffer;

static struct {
    PlatMutex lock;
    int open, started, channels;
    uint64_t event;                 // the game's SystemEventType, bound with auto clear
    AudioOutBuffer *queued[QUEUE];  // appended, in play order; queued[0] is playing
    uint64_t pos;                   // bytes of queued[0] played
    int nqueued;
    AudioOutBuffer *released[QUEUE];
    int nreleased;
    SDL_AudioStream *stream;
    int no_device;
    uint64_t played;                // bytes played since open (the device-less clock)
} A = {.lock = PLAT_MUTEX_INIT};

static float volume(void) {
    double pct = cfg_double("GALAXY_VOLUME");
    return (float)((pct < 0 ? 0 : pct > 100 ? 100 : pct) / 100);
}

// Plays up to n bytes from the queue into s (NULL: nowhere); buffers done are released. Under A.lock.
static int consume(SDL_AudioStream *s, int n) {
    int signal = 0;
    while (n > 0 && A.nqueued) {
        AudioOutBuffer *b = A.queued[0];
        uint64_t left = b->size - A.pos;
        int k = left < (uint64_t)n ? (int)left : n;
        if (s && k) SDL_PutAudioStreamData(s, (const uint8_t *)(uintptr_t)b->buffer + A.pos, k);
        A.pos += (uint64_t)k, n -= k, A.played += (uint64_t)k;
        if (A.pos >= b->size) {
            memmove(A.queued, A.queued + 1, (size_t)--A.nqueued * sizeof *A.queued);
            A.pos = 0;
            if (A.nreleased < QUEUE) A.released[A.nreleased++] = b;
            signal = 1;
        }
    }
    if (signal) kern_signal_system_event(A.event);
    return n;   // bytes the queue could not give: the device plays silence for them
}

static void SDLCALL pull(void *user, SDL_AudioStream *s, int additional, int total) {
    (void)user, (void)total;
    SDL_SetAudioStreamGain(s, volume());
    plat_mutex_lock(&A.lock);
    if (A.started) consume(s, additional);
    plat_mutex_unlock(&A.lock);
}

// Without a device: release at the rate a device would play, in 5 ms steps.
static void clock_thread(void *arg) {
    (void)arg;
    uint64_t t0 = plat_now_ns(), done = 0;
    for (;;) {
        plat_sleep_ms(5);
        plat_mutex_lock(&A.lock);
        if (!A.open) { plat_mutex_unlock(&A.lock); return; }
        uint64_t due = (plat_now_ns() - t0) / 1000 * RATE / 1000000 * (uint64_t)A.channels * 2;
        if (A.started) consume(NULL, (int)(due - done));
        done = due;
        plat_mutex_unlock(&A.lock);
    }
}

// void InitializeAudioOutParameter(AudioOutParameter *): sample rate and channel count 0, the defaults
static void ov_init_param(Cpu *c) { memset(arg_p(c, 0), 0, 8); }

// Result OpenDefaultAudioOut(AudioOut *, os::SystemEvent *, const AudioOutParameter *{int32 rate, uint16 channels})
static void ov_open(Cpu *c) {
    // The arguments are read first: kern_bind_system_event calls guest code, which overwrites x0..x7.
    void *out = arg_p(c, 0);
    uint64_t ev = arg_x(c, 1);
    const uint8_t *param = arg_p(c, 2);
    int32_t rate;
    uint16_t channels;
    memcpy(&rate, param, 4), memcpy(&channels, param + 4, 2);
    if (rate && rate != RATE) rt_fatal("audio out: the game asks for %d Hz; only 48000 is handled", rate);
    if (A.open) rt_fatal("audio out: a second AudioOut");
    kern_bind_system_event(c, ev, 1);
    plat_mutex_lock(&A.lock);
    A.open = 1, A.started = 0, A.channels = channels ? channels : 2, A.event = ev;
    A.nqueued = A.nreleased = 0, A.pos = A.played = 0;
    plat_mutex_unlock(&A.lock);
    memset(out, 0, 8);
    const char *mode = cfg_get("GALAXY_AUDIO");
    A.no_device = (mode && !strcmp(mode, "none")) || cfg_get("GALAXY_AUDIO_OFF");
    if (!A.no_device) {
        SDL_AudioSpec spec = {SDL_AUDIO_S16, A.channels, RATE};
        if (SDL_InitSubSystem(SDL_INIT_AUDIO))
            A.stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, pull, NULL);
        if (!A.stream) rt_log("audio out: no device (%s): playing nothing", SDL_GetError());
        A.no_device = !A.stream;
    }
    if (A.no_device && !plat_thread_spawn(clock_thread, NULL, "audio out clock", 0))
        rt_fatal("audio out: the clock thread could not start");
    rt_log("audio out: opened, PCM16 %d Hz, %d channels%s", RATE, A.channels, A.no_device ? ", no device" : "");
    ret_x(c, 0);
}

// Result StartAudioOut(AudioOut *)
static void ov_start(Cpu *c) {
    plat_mutex_lock(&A.lock);
    A.started = 1;
    plat_mutex_unlock(&A.lock);
    if (A.stream) SDL_ResumeAudioStreamDevice(A.stream);
    ret_x(c, 0);
}

// void StopAudioOut(AudioOut *)
static void ov_stop(Cpu *c) {
    (void)c;
    if (A.stream) SDL_PauseAudioStreamDevice(A.stream);
    plat_mutex_lock(&A.lock);
    A.started = 0;
    plat_mutex_unlock(&A.lock);
}

// void CloseAudioOut(AudioOut *)
static void ov_close(Cpu *c) {
    (void)c;
    if (A.stream) SDL_DestroyAudioStream(A.stream);
    plat_mutex_lock(&A.lock);
    A.stream = NULL, A.open = A.started = 0;
    plat_mutex_unlock(&A.lock);
}

// The loudest sample of a buffer (0..32768). The level is measured before GALAXY_VOLUME, so muted runs show it too.
static int peak_of(const AudioOutBuffer *b) {
    const int16_t *s = (const int16_t *)(uintptr_t)b->buffer;
    int peak = 0;
    for (uint64_t i = 0; i < b->size / 2; i++) {
        int v = s[i] < 0 ? -s[i] : s[i];
        if (v > peak) peak = v;
    }
    return peak;
}

// The game's level in the log: when the first buffer with sound arrives, then the loudest sample of every 10 s.
static void level_log(const AudioOutBuffer *b) {
    static uint64_t t0, window, buffers;
    static int peak, heard;
    uint64_t now = plat_now_ns();
    int p = peak_of(b);
    if (!t0) t0 = window = now;
    if (p && !heard) heard = 1, rt_log("audio out: first sound %.1f s after the first buffer (peak %d)", (now - t0) / 1e9, p);
    if (p > peak) peak = p;
    buffers++;
    if (now - window >= 10000000000ull) {
        rt_log("audio out: %llu buffers in 10 s, peak %d of 32768", (unsigned long long)buffers, peak);
        window = now, buffers = 0, peak = 0;
    }
}

// bool AppendAudioOutBuffer(AudioOut *, AudioOutBuffer *)
static void ov_append(Cpu *c) {
    AudioOutBuffer *b = arg_p(c, 1);
    if (b && b->buffer) level_log(b);
    plat_mutex_lock(&A.lock);
    int ok = A.nqueued < QUEUE;
    if (ok) A.queued[A.nqueued++] = b;
    plat_mutex_unlock(&A.lock);
    ret_x(c, (uint64_t)ok);
}

// AudioOutBuffer *GetReleasedAudioOutBuffer(AudioOut *): the oldest one played, or NULL
static void ov_released(Cpu *c) {
    AudioOutBuffer *b = NULL;
    plat_mutex_lock(&A.lock);
    if (A.nreleased) {
        b = A.released[0];
        memmove(A.released, A.released + 1, (size_t)--A.nreleased * sizeof *A.released);
    }
    plat_mutex_unlock(&A.lock);
    ret_x(c, (uint64_t)(uintptr_t)b);
}

// void SetAudioOutBufferInfo(AudioOutBuffer *, void *buffer, size_t bufferSize, size_t dataSize)
static void ov_set_info(Cpu *c) {
    AudioOutBuffer *b = arg_p(c, 0);
    *b = (AudioOutBuffer){0, arg_x(c, 1), arg_x(c, 2), arg_x(c, 3), 0};
}

// void *GetAudioOutBufferDataPointer(const AudioOutBuffer *)
static void ov_data_pointer(Cpu *c) { ret_x(c, ((AudioOutBuffer *)arg_p(c, 0))->buffer); }

// Result AcquireAudioDeviceNotificationForOutput(os::SystemEvent *): the output device never changes here
static void ov_device_notification(Cpu *c) {
    kern_bind_system_event(c, arg_x(c, 0), 1);
    ret_x(c, 0);
}
static void ov_two_channels(Cpu *c) { ret_x(c, 2); }
static void ov_accept(Cpu *c) { ret_x(c, 0); }

HOST_OVERRIDE("_ZN2nn5audio27InitializeAudioOutParameterEPNS0_17AudioOutParameterE", ov_init_param);
HOST_OVERRIDE("_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutEPNS_2os11SystemEventERKNS0_17AudioOutParameterE", ov_open);
HOST_OVERRIDE("_ZN2nn5audio13StartAudioOutEPNS0_8AudioOutE", ov_start);
HOST_OVERRIDE("_ZN2nn5audio12StopAudioOutEPNS0_8AudioOutE", ov_stop);
HOST_OVERRIDE("_ZN2nn5audio13CloseAudioOutEPNS0_8AudioOutE", ov_close);
HOST_OVERRIDE("_ZN2nn5audio20AppendAudioOutBufferEPNS0_8AudioOutEPNS0_14AudioOutBufferE", ov_append);
HOST_OVERRIDE("_ZN2nn5audio25GetReleasedAudioOutBufferEPNS0_8AudioOutE", ov_released);
HOST_OVERRIDE("_ZN2nn5audio21SetAudioOutBufferInfoEPNS0_14AudioOutBufferEPvmm", ov_set_info);
HOST_OVERRIDE("_ZN2nn5audio28GetAudioOutBufferDataPointerEPKNS0_14AudioOutBufferE", ov_data_pointer);
HOST_OVERRIDE("_ZN2nn5audio39AcquireAudioDeviceNotificationForOutputEPNS_2os11SystemEventE", ov_device_notification);
HOST_OVERRIDE("_ZN2nn5audio41GetActiveAudioDeviceChannelCountForOutputEv", ov_two_channels);
HOST_OVERRIDE("_ZN2nn5audio26SetAudioDeviceOutputVolumeEPKNS0_15AudioDeviceNameEf", ov_accept);
