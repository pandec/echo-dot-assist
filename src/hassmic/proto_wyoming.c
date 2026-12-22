/* Wyoming satellite protocol: Home Assistant connects to us (wyoming integration). */
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <time.h>
#include "board.h"
#include "logread.h"
#include "core.h"
#include "call.h"
#include "json.h"
#include "plugin.h"
#include "screen.h"
#include "wyoming.h"

#define TTS_RATE 22050      /* assumed when audio-start carries no rate */

static int client = -1;
static int failed;

/* core_lock protects the link, the current offer and every transition. Only start() creates an offer.
 * The counter survives reconnects. It correlates events with a request, it does not authenticate a peer. */
static uint32_t serial;
static struct {
    uint32_t id, seq;
    int gen, ready, near;
    long long began, last;
} wc;

static long long wy_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void send_event(const char *type, const char *data, const void *payload, size_t len)
{
    if (client >= 0 && !failed && wy_write(client, type, data, payload, len) < 0) {
        failed = 1;
        shutdown(client, SHUT_RDWR);        /* reader thread notices and cleans up */
    }
}

static void start(void)
{
    char data[256], offer[64] = "";
    if (core_wyoming_wake() && !call_claimed()) {
        if (!++serial) ++serial;
        wc.id = serial;
        snprintf(offer, sizeof offer, ",\"hassmic_call_id\":%u", wc.id);
    }
    snprintf(data, sizeof data,
             "{\"start_stage\":\"%s\",\"end_stage\":\"tts\",\"restart_on_end\":false%s%s}",
             core_local_wake ? "asr" : "wake", core_local_wake ? ",\"wake_word_name\":\"alexa\"" : "", offer);
    send_event("run-pipeline", data, NULL, 0);
}

static void audio(const void *pcm, size_t len)
{
    char data[128];
    snprintf(data, sizeof data, "{\"rate\":16000,\"width\":2,\"channels\":1,\"timestamp\":%lld%s}", wy_ms(),
             !wc.ready ? "" : wc.near ? ",\"hassmic_near\":true" : ",\"hassmic_near\":false");
    send_event("audio-chunk", data, pcm, len);
}

static void played(void) { send_event("played", NULL, NULL, 0); }

static void call_event(const char *type, uint32_t id)
{
    char data[64];
    snprintf(data, sizeof data, "{\"hassmic_call_id\":%u}", id);
    send_event(type, data, NULL, 0);
}

int wy_call_offered(void) { return wc.id != 0; }
int wy_call_active(void) { return wc.gen != 0; }
int wy_call_ready(void) { return wc.ready; }

void wy_call_end(void)
{
    int gen = wc.gen;
    uint32_t id = wc.id;
    memset(&wc, 0, sizeof wc);
    if (gen) {
        call_end(gen);
        call_release(CALL_WYOMING);
    }
    /* A local stop can win the race with a gateway preparing its first request. Revoke that offer too. */
    if (id) call_event("hassmic-call-ended", id);
}

int wy_call_shutdown(void)
{
    int gen = wc.gen;
    if (client >= 0) { shutdown(client, SHUT_RDWR); failed = 1; }
    if (wc.id) core_pipeline_finish();
    return gen;
}

/* A dead recorder must not silently switch back to micAsr. The watchdog also runs when capture stalls. */
void wy_call_tick(void)
{
    if (!wc.gen) return;
    long long now = wy_ms();
    if (failed || !core_wyoming_wake() || core_state() != LISTENING || call_wyoming_status(wc.gen) < 0 ||
        now - wc.began >= 600000 || now - wc.last >= (wc.ready ? 1000 : 6000))
        core_pipeline_finish();
}

/* From call.c under tx_mu, never ml. An old callback may have waited for core_lock across a reconnect. */
static void call_frame(const uint8_t *pcm, size_t n, uint32_t seq, void *arg)
{
    (void)seq;
    pthread_mutex_lock(&core_lock);
    if (wc.gen && wc.id == (uintptr_t)arg) {
        wy_call_tick();
        /* Don't replace the replay with live samples before the first words have gone out. */
        if (wc.gen && (wc.ready || core_wyoming_live())) {
            int flags = call_wyoming_status(wc.gen);
            if (flags >= 0 && !core_muted()) {
                if (!wc.ready) call_event("hassmic-call-ready", wc.id);
                wc.ready = 1; wc.last = wy_ms(); wc.near = !!(flags & CALL_NEAR);
                if (!failed) core_wyoming_frame(pcm, n, flags & CALL_LISTEN);
            }
        }
    }
    pthread_mutex_unlock(&core_lock);
}

/* Require an integer ID in the Wyoming data block. The ordinary flat header lookup also accepts
 * prefixes of fractional numbers and matches nested fields, neither of which identifies an offer. */
static uint32_t event_id(const struct wy_event *ev)
{
    const char *p = strchr(ev->json, '\n');
    struct json j = {0};
    uint32_t id = 0;
    if (p && !json_parse(&j, p + 1, strlen(p + 1))) {
        int k = json_get(&j, 0, "hassmic_call_id");
        if (json_type(&j, k) == J_NUM && json_len(&j, 0) == 1) {
            const char *s = j.s + j.t[k].start;
            long long v = json_int(&j, k, 0);
            if (v > 0 && v <= UINT32_MAX && strspn(s, "0123456789") == (size_t)(j.t[k].end - j.t[k].start))
                id = (uint32_t)v;
        }
    }
    json_free(&j);
    return id;
}

static void call_control(const struct wy_event *ev)
{
    const char *t = ev->type;
    uint32_t id = event_id(ev);
    if (!strcmp(t, "hassmic-call-start")) {
        if (!id || id != wc.id || wc.gen || ev->payload_len) {
            call_event("hassmic-call-refused", id);
            return;
        }
        if (failed || !core_wyoming_wake() || core_state() != LISTENING || core_call_refusal(0) || call_claim(CALL_WYOMING)) {
            wc.id = 0;
            call_event("hassmic-call-refused", id);
            core_pipeline_finish();
            return;
        }
        int gen = call_begin(CALL_WYOMING, CALL_CODEC_PCM, call_frame, (void *)(uintptr_t)id);
        if (gen < 0) {
            call_release(CALL_WYOMING);
            wc.id = 0;
            call_event("hassmic-call-refused", id);
            core_pipeline_finish();
            return;
        }
        wc.gen = gen; wc.began = wc.last = wy_ms();
        return;
    }
    if (!id || id != wc.id) return;                /* late playback from a previous run */
    if (!strcmp(t, "hassmic-call-stop")) core_pipeline_finish();
    else if (!wc.gen) return;
    else if (!strcmp(t, "hassmic-call-clear")) call_wyoming_clear(wc.gen);
    else if (!strcmp(t, "hassmic-call-audio")) {
        if (!wc.ready || ev->payload_len != CALL_PCM_BYTES) core_pipeline_finish();
        else call_rx(wc.gen, wc.seq++, ev->payload, ev->payload_len);
    }
}

static void send_info(void)
{
    char data[1024];
    snprintf(data, sizeof data,
             "{\"asr\":[],\"tts\":[],\"handle\":[],\"intent\":[],\"wake\":[],\"mic\":[],\"snd\":[],"
             "\"satellite\":{\"name\":\"%s\",\"attribution\":{\"name\":\"hassmic\",\"url\":\"\"},"
             "\"installed\":true,\"description\":\"%s with Amazon audio front end\",\"version\":\"" VERSION "\","
             "\"area\":null,\"has_vad\":false,\"active_wake_words\":[%s],\"max_active_wake_words\":1,"
             "\"supports_trigger\":true}}",
             core_name, board.model, core_local_wake ? "\"alexa\"" : "");
    send_event("info", data, NULL, 0);
}

static void handle(const struct wy_event *ev)
{
    const char *t = ev->type;
    pthread_mutex_lock(&core_lock);
    if (!strncmp(t, "hassmic-call-", 13)) call_control(ev);
    else if (wc.gen && (!strncmp(t, "audio-", 6) || !strcmp(t, "transcript") ||
                        !strcmp(t, "voice-stopped") || !strcmp(t, "error"))) core_pipeline_finish();
    else if (!strcmp(t, "audio-chunk")) core_tts_data(ev->payload, ev->payload_len);
    else if (!strcmp(t, "ping")) send_event("pong", NULL, NULL, 0);
    else if (!strcmp(t, "describe")) send_info();
    else if (!strcmp(t, "run-satellite")) { LOGT(LOG_NETWORK, "satellite: running\n"); core_link(1, 1); }
    else if (!strcmp(t, "pause-satellite")) core_link_pause();
    /* Home Assistant's wake word (-w remote): as ESPHome's WAKE_WORD_END, what the Echo does on one of its own (the
     * sound, the ring, listening mode) and where a request begins, a plugin's copy with it (core_remote_wake).  Until
     * a review of b294fa0 (M3) only the state: no copy under Wyoming, and the transcript went to the last request's
     * number.  (With the wake word here no detection comes: the run starts at speech to text) */
    else if (!strcmp(t, "detection")) { if (core_local_wake) core_set_state(LISTENING); else core_remote_wake(); }
    else if (!strcmp(t, "voice-stopped") || !strcmp(t, "transcript")) {
        wc.id = 0;                    /* ordinary Wyoming consumes an unused offer silently */
        if (!strcmp(t, "transcript")) {
            char text[256] = "";
            wy_json_str(strchr(ev->json, '\n') ? strchr(ev->json, '\n') : ev->json, "text", text, sizeof text);
            log_private("transcript: %s", text);
            screen_words(SCREEN_WORDS_HEARD, text);              /* Wyoming tells no reply text, only the words */
            /* request.text (3.6): as the screen has it.  Wyoming's transcript is not asked of core_transcript (the
             * satellite protocol has no cancel to stop a ring with): what Home Assistant heard, "stop" too, is passed */
            plugin_request_text(PLUGIN_TEXT_HEARD, text);
            core_mic_off();
        }
        if (core_state() == LISTENING) core_set_state(THINKING);
    } else if (!strcmp(t, "audio-start")) {
        wc.id = 0;
        long rate = TTS_RATE, ch = 1, width = 2;
        wy_json_int(ev->json, "rate", &rate); wy_json_int(ev->json, "channels", &ch); wy_json_int(ev->json, "width", &width);
        if (width != 2) fprintf(stderr, "play: unsupported sample width %ld, expect noise\n", width);
        core_tts_begin(rate, ch, 0);
    } else if (!strcmp(t, "audio-stop")) { wc.id = 0; core_tts_end(); }
    else if (!strcmp(t, "error")) {
        wc.id = 0;
        char code[64] = "";
        log_private("server error: %s", ev->json);           /* (its text may quote what was said) */
        wy_json_str(ev->json, "code", code, sizeof code);
        if (!strcmp(code, "stt-no-text-recognized")) core_no_speech(); else core_error();     /* nothing said: quietly */
    }
    pthread_mutex_unlock(&core_lock);
}

static void serve(int fd)
{
    struct wy_reader rd; static struct wy_event ev;
    if (wy_reader_init(&rd, fd) < 0) return;
    pthread_mutex_lock(&core_lock);
    client = fd; failed = 0; core_link(1, 0);
    pthread_mutex_unlock(&core_lock);
    LOGT(LOG_NETWORK, "client connected\n");

    while (wy_read(&rd, &ev) > 0) handle(&ev);

    pthread_mutex_lock(&core_lock);
    client = -1; core_link(0, 0);
    pthread_mutex_unlock(&core_lock);
    wy_reader_free(&rd);
    LOGT(LOG_NETWORK, "client disconnected\n");
}

static void print_mdns(void)
{
    printf("<?xml version=\"1.0\" standalone='no'?>\n<!DOCTYPE service-group SYSTEM \"avahi-service.dtd\">\n"
           "<service-group>\n  <name replace-wildcards=\"yes\">%s %%h</name>\n"
           "  <service><type>_wyoming._tcp</type><port>%d</port></service>\n</service-group>\n", core_name, core_port);
}

/* lock held: the one client's address (radio.c): Wyoming has no key, whoever is connected is Home Assistant */
static int peers(uint32_t *addr, int max)
{
    struct sockaddr_in a; socklen_t l = sizeof a;
    if (client < 0 || max < 1 || getpeername(client, (struct sockaddr *)&a, &l) || a.sin_family != AF_INET) return 0;
    addr[0] = a.sin_addr.s_addr;
    return 1;
}

const struct proto proto_wyoming = { "wyoming", 16700, 0, serve, start, audio, NULL, NULL, played, NULL, NULL, print_mdns, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
                                     .peers = peers };
