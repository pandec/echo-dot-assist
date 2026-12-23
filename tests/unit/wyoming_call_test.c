/* Wyoming -D -C. Step the real event handler, jitter buffer and sender by hand. No device,
 * socket, worker thread, wall clock, recording or audio file is involved. */
#include <assert.h>
#include <time.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <sys/socket.h>
#include "wyoming.h"
#include "wy_voice.h"

static long long ms = 10000;
static int fake_clock(clockid_t clock, struct timespec *t)
{
    (void)clock;
    t->tv_sec = ms / 1000; t->tv_nsec = (ms % 1000) * 1000000;
    return 0;
}
static int capture_event(int, const char *, const char *, const void *, size_t);
static int shutdowns, replay;
static int fake_shutdown(int fd, int how) { assert(fd == 123 && how == SHUT_RDWR); shutdowns++; return 0; }
#define shutdown fake_shutdown
#define clock_gettime fake_clock
#define wy_write capture_event
#include "../../src/hassmic/proto_wyoming.c"
#include "../../src/hassmic/call.c"
#undef wy_write
#undef shutdown
#undef clock_gettime

static int eligible, muted, present = 1, frames, tts, ready, ended, refused, listening;
static char last[128];
static int16_t out[FRAME];
static enum state state;
pthread_mutex_t core_lock = PTHREAD_MUTEX_INITIALIZER;
const struct board board = { .model = "test" };
const char *core_name = "test";
int core_local_wake = 1, core_port;
_Atomic unsigned log_topics_mask;

static int capture_event(int fd, const char *type, const char *data, const void *payload, size_t n)
{
    assert(fd == client);
    snprintf(last, sizeof last, "%s", data ? data : "");
    if (!strcmp(type, "audio-chunk")) {
        assert(n == sizeof out);
        memcpy(out, payload, n);
        frames++;
    } else if (!strcmp(type, "hassmic-call-ready")) ready++;
    else if (!strcmp(type, "hassmic-call-ended")) ended++;
    else if (!strcmp(type, "hassmic-call-refused")) refused++;
    return 0;
}

/* Model the core's existing request, mute and disconnect. The media sends through the same audio() as the core. */
void core_pipeline_finish(void) { wy_call_end(); state = IDLE; eligible = listening = 0; }
int core_wyoming_wake(void) { return eligible && !muted; }
int core_wyoming_live(void) { return !replay; }
void core_wyoming_frame(const void *p, size_t n, int on) { listening = on; audio(p, n); }
enum state core_state(void) { return state; }
void core_set_state(enum state s) { state = s; }
void core_link(int up, int run) { if (!up || !run) core_pipeline_finish(); }
void core_link_pause(void) { core_link(1, 0); }
void core_remote_wake(void) { abort(); }
void core_mic_off(void) { core_pipeline_finish(); }
int core_error(void) { core_pipeline_finish(); return 1; }
int core_no_speech(void) { return core_error(); }
void core_tts_begin(unsigned rate, unsigned ch, int media) { (void)rate; (void)ch; (void)media; tts++; }
void core_tts_data(const void *p, size_t n) { (void)p; (void)n; tts++; }
void core_tts_end(void) { tts++; }
void screen_words(int what, const char *text) { (void)what; (void)text; }
void plugin_request_text(int kind, const char *text) { (void)kind; (void)text; }
void log_private(const char *fmt, ...) { (void)fmt; }
int core_muted(void) { return muted; }
const char *core_call_refusal(int incoming) { (void)incoming; return muted ? "muted" : NULL; }
int core_own_sound(void) { return 0; }
void core_call_listen(int on) { (void)on; abort(); }
float callmic_echo_cap(void) { return 0; } /* no measured cap on cronos */
int callmic_present(void) { return present; }
int callmic_open(int gen) { (void)gen; abort(); }
int callmic_read(const void **p) { (void)p; abort(); }
void callmic_close(void) { abort(); }
int voip_open(unsigned r, unsigned ch, int gen) { (void)r; (void)ch; (void)gen; abort(); }
long long voip_queued_us(void) { abort(); }
int voip_write(const void *p, size_t n) { (void)p; (void)n; abort(); }
void voip_close(void) { abort(); }

static uint8_t bytes[CALL_PCM_BYTES];
static void event(const char *type, uint32_t id, size_t n)
{
    struct wy_event e = { .payload = bytes, .payload_len = n };
    snprintf(e.type, sizeof e.type, "%s", type);
    snprintf(e.json, sizeof e.json, "{\"type\":\"%s\"}\n{\"hassmic_call_id\":%u}", type, id);
    handle(&e);
}
static uint32_t offer(void)
{
    eligible = 1; state = LISTENING;
    start();
    long id;
    assert(wy_json_int(last, "hassmic_call_id", &id) && id > 0 && id == wc.id);
    return wc.id;
}
static int begin(void)
{
    uint32_t id = offer();
    event("hassmic-call-start", id, 0);
    assert(wy_call_active() && !wy_call_ready() && call_claimed() == CALL_WYOMING);
    assert(call_claim(CALL_DROPIN) == -1 && call_claim(CALL_PLUGIN) == -1);
    atomic_store(&voip_gen, wc.gen);
    far_floor = -70;
    return wc.gen;
}
static void feed_frame(int gen, int value)
{
    int16_t samples[FRAME];
    for (int i = 0; i < FRAME; i++) samples[i] = (int16_t)(i & 8 ? value : -value);
    ms += 20;
    send_frame(gen, samples, 0, 1);
}
static void closed(void)
{
    assert(!wy_call_active() && !wy_call_ready() && !wc.id && !call_live() && !call_claimed());
    assert(!listening && state == IDLE);
}

static void rising_voice(void)
{
    int gen = begin();
    int16_t far[FRAME];
    feed_frame(gen, 2);
    for (int i = 0; i < FRAME; i++) far[i] = i & 32 ? 8192 : -8192;
    /* A talker rising by 3 dB per frame during steady playback. The unrelated signal must
     * not train the estimate up to the talker before it clears the 6 dB threshold. */
    for (int k = 0; k < 13; k++) {
        ref[k].t = ms; ref[k].db = level_db(far, FRAME);
        wy_reduce(wy_ref[k], far, WY_N);
        ref_n = k + 1;
        feed_frame(gen, (int)(64 * pow(10, 3 * k / 20.0)));
        if (k >= 10) assert(wc.near && listening);
    }
    event("hassmic-call-stop", wc.id, 0);
    closed();
}

static void delayed_echo(int delay_ms, int offset)
{
    int gen = begin();
    int16_t far[12 * FRAME], mixed[FRAME];
    uint32_t seed = 42;
    feed_frame(gen, 2);
    for (int i = 0; i < 12 * FRAME; i++) {
        seed = seed * 1664525u + 1013904223u;
        far[i] = (int16_t)((int)(seed >> 17) - 16384);
    }
    for (int k = 0; k < 12; k++) {
        ref[k].t = ms + 20 - delay_ms + k * 20;
        ref[k].db = level_db(far + k * FRAME, FRAME);
        wy_reduce(wy_ref[k], far + k * FRAME, WY_N);
    }
    ref_n = 12;
    /* A loud inverted copy at -18 dB relative to playout, straddling frames and between 4 kHz
     * samples. An independent near voice then enters at a higher level over the same echo. */
    for (int k = 0; k < 10; k++) {
        for (int i = 0; i < FRAME; i++)
            mixed[i] = (int16_t)(-far[k * FRAME + offset + i] / 8 + (k < 5 ? 0 : (i & 8 ? 3200 : -3200)));
        ms += 20;
        send_frame(gen, mixed, 0, 1);
        if (k < 5) assert(!wc.near && !dt_n && level_db(out, FRAME) < (k ? -50 : -40));
        if (k >= 8) assert(wc.near && level_db(out, FRAME) > -22);
    }
    event("hassmic-call-stop", wc.id, 0);
    closed();
    for (int k = 0; k < 12; k++) for (int i = 0; i < WY_N; i++) assert(!wy_ref[k][i]);
}

/* Reproduce a conversational follow-up after the last loud reply frame. Exercise
 * the real ASR gain and gate, including the transition out of echo suppression. */
static void quiet_followup(void)
{
    int gen = begin();
    int16_t room[FRAME], soft[FRAME], loud[FRAME];
    for (int i = 0; i < FRAME; i++) {
        room[i] = i & 8 ? 7 : -7;       /* -73 dBFS */
        soft[i] = i & 8 ? 33 : -33;     /* -60 dBFS */
        loud[i] = i & 32 ? 8192 : -8192;
    }
    call_asr_feed(gen, room, FRAME, 0);
    ref[0].t = ms; ref[0].db = level_db(loud, FRAME); ref_n = 1;
    wy_reduce(wy_ref[0], loud, WY_N);
    int first = 0;
    for (int t = 20; t <= 1200; t += 20) {
        ms += 20;
        call_asr_feed(gen, t < 480 ? room : soft, FRAME, 0);
        assert(!wc.near);  /* soft speech alone never requests an interruption */
        if (soft_until > ms && !first) first = t;
        if (t < 600) assert(!soft_until && !near_until);
    }
    fprintf(stderr, "quiet follow-up: first open %d ms (0 = missed), output %.1f dBFS\n", first, level_db(out, FRAME));
    assert(first == 600 && level_db(out, FRAME) > -37 && far_hold > FAR_DB);
    ms += 20;
    call_asr_feed(gen, room, FRAME, 0);
    assert(soft_until > ms && !wc.near); /* a pause between syllables */
    /* A new loud reply immediately restores double-talk protection. */
    ref[1].t = ms; ref[1].db = ref[0].db; ref_n = 2;
    wy_reduce(wy_ref[1], loud, WY_N);
    for (int i = 0; i < 10; i++) {
        ms += 20;
        call_asr_feed(gen, soft, FRAME, 0);
        assert(!wc.near && !soft_until);
    }
    event("hassmic-call-stop", wc.id, 0); closed();
    gen = begin();
    for (int i = 0; i < 100; i++) {
        ms += 20;
        call_asr_feed(gen, room, FRAME, 0);
        assert(!wc.near);
    }
    call_asr_feed(gen, soft, FRAME, 1);
    assert(!wc.near && !near_until && !soft_until);
    call_asr_feed(gen, soft, FRAME, 0);
    assert(soft_until == ms + 180 && !wc.near);
    for (int i = 0; i < 10; i++) {
        ms += 20;
        call_asr_feed(gen, room, FRAME, 0);
    }
    assert(soft_until <= ms && level_db(out, FRAME) < -58);
    floor_db = -65;                     /* only 5 dB above a louder room */
    call_asr_feed(gen, soft, FRAME, 0);
    assert(!wc.near && !near_until && soft_until <= ms);
    event("hassmic-call-stop", wc.id, 0); closed();
}

int main(void)
{
    assert(wy_media_allowed(1, 0, 1, 0));
    assert(!wy_media_allowed(0, 0, 1, 0));
    assert(!wy_media_allowed(1, 1, 1, 0));
    assert(!wy_media_allowed(1, 0, 0, 0));
    assert(!wy_media_allowed(1, 0, 1, 1));
    struct wy_meter meter = {0};
    int16_t samples[FRAME] = {0};
    wy_consumed(&meter, wy_peak((char *)samples, sizeof samples), sizeof samples);
    assert(!meter.nonzero && !meter.peak);
    samples[FRAME - 1] = INT16_MIN;
    int peak = wy_peak((char *)samples, sizeof samples);
    assert(peak == 32768 && !meter.nonzero);
    wy_consumed(&meter, peak, sizeof samples);
    wy_consumed(&meter, 0, sizeof samples);
    wy_consumed(&meter, 31, sizeof samples);
    assert(meter.peak == 32768 && meter.nonzero == 2 * CALL_PCM_BYTES);

    client = 123;                      /* only capture_event sees this value */
    start();
    assert(!strstr(last, "hassmic_call_id"));
    event("detection", 0, 0); event("hassmic-call-start", 1, 0);
    assert(!wy_call_active() && !call_claimed());
    event("audio-start", 0, 0); event("audio-chunk", 0, sizeof bytes); event("audio-stop", 0, 0);
    assert(tts == 3);
    uint32_t id = offer();
    event("hassmic-call-start", id + 1, 0);
    event("hassmic-call-start", id, 1);
    struct wy_event bad = { .type = "hassmic-call-start", .json = "{}\n{\"hassmic_call_id\":1.5}" };
    handle(&bad);
    assert(refused == 4 && !call_claimed());
    muted = 1; event("hassmic-call-start", id, 0); muted = 0;
    closed();
    id = offer();
    assert(call_claim(CALL_HFP) == 0);
    event("hassmic-call-start", id, 0);
    assert(call_claimed() == CALL_HFP && !wy_call_active());
    call_release(CALL_HFP);
    closed();
    id = offer();
    atomic_store(&running, 1);
    event("hassmic-call-start", id, 0); /* no microphone worker */
    closed();
    atomic_store(&mic_running, 1);
    present = 0; id = offer(); event("hassmic-call-start", id, 0); closed(); present = 1;

    int gen = begin(); id = wc.id;
    event("hassmic-call-start", id, 0);
    assert(wc.gen == gen && !ready);
    int16_t zeros[FRAME] = {0};
    send_frame(gen, zeros, 0, 0);      /* micAsr never fills in */
    replay = 1; feed_frame(gen, 2); replay = 0;
    assert(!frames && !ready);
    feed_frame(gen, 2);
    assert(ready == 1 && wy_call_ready() && frames == 1 && strstr(last, "\"hassmic_near\":false"));
    event("hassmic-call-audio", id - 1, sizeof bytes);
    assert(!jb_any);
    event("hassmic-call-audio", id, sizeof bytes);
    assert(jb_any && jb[0].len == CALL_PCM_BYTES && !ref_n); /* receipt alone is not playout */
    ref[0].t = ms; ref[0].db = -10; ref_n = 1;
    event("hassmic-call-clear", id, 0);
    assert(!jb_any && !jb[0].len && call_far_talking());
    for (int i = 0; i < 6; i++) feed_frame(gen, 330); /* residual at -40 dBFS */
    assert(!wc.near && !listening && abs(out[FRAME - 1]) < 22);
    feed_frame(gen, 3200); feed_frame(gen, 3200);
    assert(!wc.near);                 /* a brief onset */
    feed_frame(gen, 3200); feed_frame(gen, 3200);
    assert(wc.near && listening && abs(out[FRAME - 1]) >= 3198 && strstr(last, "\"hassmic_near\":true"));
    feed_frame(gen, 330);
    assert(!wc.near && listening);    /* the field excludes listening's hangover */

    int count = frames;
    muted = 1; feed_frame(gen, 3200); closed(); muted = 0;
    assert(frames == count && ended == 1);
    event("hassmic-call-start", id, 0); closed();
    int next = begin();
    call_frame((const uint8_t *)zeros, sizeof zeros, 0, (void *)(uintptr_t)id);
    feed_frame(gen, 3200); event("hassmic-call-stop", id, 0);
    assert(wc.gen == next && !wy_call_ready() && frames == count);
    feed_frame(next, 2); event("hassmic-call-stop", wc.id, 0); closed();
    begin(); event("hassmic-call-audio", wc.id, sizeof bytes); closed(); /* before ready */
    gen = begin(); feed_frame(gen, 2); event("hassmic-call-audio", wc.id, sizeof bytes - 1); closed();
    begin(); event("error", 0, 0); closed();
    begin(); event("pause-satellite", 0, 0); closed();
    int before = ended;
    id = offer(); event("voice-stopped", 0, 0);
    event("detection", 0, 0); event("hassmic-call-start", id, 0);
    assert(!wy_call_offered() && !call_claimed() && ended == before);
    core_pipeline_finish();
    id = offer(); muted = 1; core_pipeline_finish(); muted = 0; closed();
    long revoked;
    assert(ended == before + 1 && wy_json_int(last, "hassmic_call_id", &revoked) && revoked == id);
    event("hassmic-call-start", id, 0); closed();
    id = offer(); event("hassmic-call-stop", id, 0); closed();
    assert(ended == before + 2);
    begin(); event("audio-stop", 0, 0); closed(); assert(tts == 3);
    begin(); ms += 6000; wy_call_tick(); closed();
    gen = begin(); feed_frame(gen, 2); ms += 1000; wy_call_tick(); closed();
    gen = begin(); feed_frame(gen, 2); ms += 600000; wc.last = ms; wy_call_tick(); closed();
    gen = begin(); media_failed(gen); wy_call_tick(); closed();
    rising_voice();
    delayed_echo(240, 0);
    for (int phase = 0; phase < 4; phase++) delayed_echo(320, 36 + phase);
    gen = begin(); count = frames; client = -1; core_link(0, 0); feed_frame(gen, 3200); closed();
    assert(frames == count);
    /* The single recorder path has its own generation. No HFP or untagged ASR
     * callbacks, partial old blocks or a stale read can cross into the next wake. */
    client = 123; call_wyoming_asr = 1; present = 0;
    atomic_store(&mic_running, 0);
    atomic_store(&running, 1);
    gen = begin(); count = frames;
    assert(call_asr_generation() == gen);
    feed_frame(gen, 4000);
    call_mic(zeros, FRAME, 0);
    assert(frames == count);
    call_asr_feed(gen, zeros, FRAME, 0);
    assert(wy_call_ready() && !wc.near && frames == count + 1);
    for (int i = 0; i < FRAME; i++) samples[i] = i & 8 ? 400 : -400;
    call_asr_feed(gen, samples, FRAME, 0);
    assert(wc.near && frames == count + 2);
    call_asr_feed(gen, samples, FRAME / 2, 0);
    event("hassmic-call-stop", wc.id, 0); closed();
    assert(!call_asr_generation());
    next = begin();
    call_asr_feed(gen, samples, FRAME, 0);
    call_asr_feed(next, zeros, FRAME / 2, 0);
    assert(!wy_call_ready() && frames == count + 2);
    call_asr_feed(next, zeros, FRAME / 2, 0);
    assert(wy_call_ready() && frames == count + 3 && !memcmp(out, zeros, sizeof out));
    muted = 1;
    call_asr_feed(next, samples, FRAME, 0);
    wy_call_tick(); closed();
    assert(frames == count + 3);
    muted = 0;
    quiet_followup();
    call_wyoming_asr = 0; present = 1;
    atomic_store(&mic_running, 1);
    client = 123; gen = begin();
    assert(wy_call_shutdown() == gen && shutdowns == 1 && failed);
    closed();
    puts("ok   Wyoming call audio: local offer, ownership, ready, echo, interruption, clear, failure, revocation");
    return 0;
}
