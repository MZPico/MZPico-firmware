#include "cloud_fs.hpp"
#include "net_relay.hpp"
#include "clock.hpp"

static volatile CloudWifiState g_state = CloudWifiState::INIT;
CloudWifiState cloud_wifi_state(void) {
#ifdef USE_PICO_W
    return g_state;
#else
    return CloudWifiState::NOT_SUPPORTED;
#endif
}


#ifdef USE_PICO_W
#include "pico/cyw43_arch.h"
#include "lwip/netif.h"
#endif
void cloud_wifi_ip(uint8_t out[4]) {
    out[0] = out[1] = out[2] = out[3] = 0;
#ifdef USE_PICO_W
    if (g_state != CloudWifiState::CONNECTED) return;
    // One aligned 32-bit read (network byte order): safe from core 1
    const uint32_t a = ip4_addr_get_u32(netif_ip4_addr(&cyw43_state.netif[CYW43_ITF_STA]));
    out[0] = (uint8_t)a; out[1] = (uint8_t)(a >> 8); out[2] = (uint8_t)(a >> 16); out[3] = (uint8_t)(a >> 24);
#endif
}

#ifdef USE_PICO_W
// For the web server (rest_api.cpp): what a browser may call this card
void rest_local_ip(uint8_t ip[4]) { cloud_wifi_ip(ip); }
const char *rest_local_name(void) {
    const char *n = netif_default ? netif_get_hostname(netif_default) : nullptr;
    return n ? n : "";
}
void rest_local_ssid(char *out, unsigned n) { cloud_wifi_ssid(out, n); }
// The signal. The web server only says it wants it and gets the last value:
// asking the radio is an ioctl that hands the frames arriving meanwhile to
// lwIP - from inside a TCP callback that would be tcp_input within tcp_input,
// which lwIP does not stand. The main loop asks (rssi_poll), every 15 s while
// somebody looks, and it costs core 0 a millisecond or two.
static int32_t g_rssi;
static uint32_t g_rssi_wanted_ms, g_rssi_ms;
int rest_local_rssi(void) {
    g_rssi_wanted_ms = to_ms_since_boot(get_absolute_time()) | 1;
    return cloud_wifi_state() == CloudWifiState::CONNECTED ? (int)g_rssi : 0;
}
static void rssi_poll(void) {
    const uint32_t now = to_ms_since_boot(get_absolute_time());
    if (!g_rssi_wanted_ms || now - g_rssi_wanted_ms > 10000) return;
    if (g_rssi_ms && now - g_rssi_ms < 15000) return;
    g_rssi_ms = now | 1;
    if (cyw43_wifi_get_rssi(&cyw43_state, &g_rssi) != 0) g_rssi = 0;
}
#ifdef WEB_DEV
const uint8_t *rest_test_blob(void) { return (const uint8_t *)0x10000000; }
#endif
#endif

#ifndef USE_PICO_W
void cloud_wifi_ssid(char *out, unsigned n) { if (n) out[0] = 0; }
bool cloud_wifi_change(const char *, const char *) { return false; }
bool cloud_wifi_remember(const char *, const char *) { return false; }
void cloud_wifi_revert(void) {}
bool cloud_wifi_scan(CloudCompleteFn, void *) { return false; }
int cloud_wifi_scan_results(const CloudScanResult **out) { *out = nullptr; return 0; }
bool cloud_submit_raw(const char *, CloudRawSink *, CloudCompleteFn, void *) { return false; }
#endif


#ifdef USE_PICO_W
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "pico/cyw43_arch.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "lwip/pbuf.h"
#include "lwip/altcp.h"
#include "lwip/apps/mdns.h"
#include "lwip/apps/mdns_out.h"
#include "lwip/timeouts.h"
#include "http_utils.h"
#include "rest_api.hpp"
#include "ff.h"
#include "flash_fs.h"
#include "device.hpp"
#include "file.hpp"
#include "i2s_audio.hpp"
#include "heap_diag.h"
#include "wifi_secret.hpp"


// ---- Default credentials (override via cloud_wifi_set_config before cloud_init) ----
static char g_wifi_ssid[64] = "";  // Loaded from ini
static char g_wifi_pass[64] = "";  // Loaded from ini
static const uint32_t DEFAULT_AUTH = CYW43_AUTH_WPA2_AES_PSK;
static const uint8_t DEFAULT_MAX_RETRIES = 5;

// Global WiFi state & config
static volatile int g_last_error = 0;
static CloudWifiConfig g_cfg{g_wifi_ssid, g_wifi_pass, DEFAULT_AUTH, DEFAULT_MAX_RETRIES};
static volatile bool g_reconnect_requested = false;

// In-flight HTTP request state. Cloud commands execute on core 0 (the
// async_context/lwIP core), so no cross-core queue is needed. Everything
// here is static: a timed-out request is ABANDONED, and its late lwIP
// callbacks must land in valid memory, gated by g_http_cb_armed.
static HTTP_REQUEST_T g_http_req;
static char g_http_hostname[64];
static char g_http_url[128];
static bool g_http_in_flight = false;
static volatile bool g_http_cb_armed = false;

// Async cloud command handoff (core 1 writeControl -> core 0 poll loop).
// `running`: core 0 is at it and still needs the fields - the two users (the
// unicard's cloud:/ and the firmware download) do not know of each other
enum class CloudCmd : uint8_t { DIR, FILE, RAW };
static struct {
    volatile bool pending;
    volatile bool running;
    CloudCmd what;
    CloudDirSink *dir_sink;
    CloudFileSink *file_sink;
    CloudRawSink *raw_sink;
    CloudCompleteFn done;
    void *done_ctx;
    char path[160];
} g_cloud_cmd;

static int cloud_list_dir(const char *path, CloudDirSink *sink, char *msg, size_t msg_len);
static int cloud_download(const char *path, CloudFileSink *sink, char *msg, size_t msg_len);
static int cloud_raw(const char *url, CloudRawSink *sink);

// Internal helpers
static inline void set_state(CloudWifiState s, int err = 0) {
    g_state = s;
    g_last_error = err;
}



int cloud_wifi_last_error(void) { return g_last_error; }
void cloud_wifi_set_config(const CloudWifiConfig &cfg) { 
    if (cfg.ssid) {
        strncpy(g_wifi_ssid, cfg.ssid, sizeof(g_wifi_ssid) - 1);
        g_wifi_ssid[sizeof(g_wifi_ssid) - 1] = '\0';
    }
    if (cfg.pass) {
        strncpy(g_wifi_pass, cfg.pass, sizeof(g_wifi_pass) - 1);
        g_wifi_pass[sizeof(g_wifi_pass) - 1] = '\0';
    }
    g_cfg.auth = cfg.auth;
    g_cfg.maxRetries = cfg.maxRetries;
}
void cloud_wifi_request_reconnect(void) { g_reconnect_requested = true; }

void cloud_wifi_ssid(char *out, unsigned n) {
    if (!n) return;
    strncpy(out, g_wifi_ssid, n - 1);
    out[n - 1] = '\0';
}

// Credentials changed at run time: core 1 writes the staging strings only
// while no change is pending (req == ack) and then bumps req; core 0 copies
// them and sets ack. One writer per word, so no lock is needed.
static char g_new_ssid[sizeof(g_wifi_ssid)];
static char g_new_pass[sizeof(g_wifi_pass)];
static volatile uint32_t g_new_req = 0, g_new_ack = 0;
// The same handshake for the way back (cloud_wifi_revert)
static char g_old_ssid[sizeof(g_wifi_ssid)];
static char g_old_pass[sizeof(g_wifi_pass)];
static volatile uint32_t g_old_req = 0, g_old_ack = 0;

bool cloud_wifi_remember(const char *ssid, const char *pass) {
    if (g_new_req != g_new_ack || g_old_req != g_old_ack) return false;
    // the network in use: core 0 changes it only for a request, and none is
    // open (a scrambled boot password was decoded before the first join)
    if (!ssid) { ssid = g_wifi_ssid; pass = g_wifi_pass; }
    strncpy(g_old_ssid, ssid, sizeof(g_old_ssid) - 1);
    strncpy(g_old_pass, pass, sizeof(g_old_pass) - 1);
    return true;
}

void cloud_wifi_revert(void) {
    if (g_old_req != g_old_ack) return;
    __asm volatile("" ::: "memory");
    g_old_req = g_old_req + 1;
}

bool cloud_wifi_change(const char *ssid, const char *pass) {
    if (g_new_req != g_new_ack || g_old_req != g_old_ack) return false;
    strncpy(g_new_ssid, ssid, sizeof(g_new_ssid) - 1);
    g_new_ssid[sizeof(g_new_ssid) - 1] = '\0';
    strncpy(g_new_pass, pass, sizeof(g_new_pass) - 1);
    g_new_pass[sizeof(g_new_pass) - 1] = '\0';
    __asm volatile("" ::: "memory");
    g_new_req = g_new_req + 1;
    return true;
}

// WiFi connection state
static struct {
    int attempt;
    uint32_t backoff_ms;
    bool init_done;
    bool connect_pending;
    uint32_t connect_start_ms;
    uint32_t next_attempt_ms;
} wifi_state = {0, 1000, false, false, 0, 0};

static const uint32_t WIFI_CONNECT_TIMEOUT_MS = 30000;
static const uint32_t WIFI_MAX_BACKOFF_MS = 10000;
static bool g_rest_started = false;

// The card's name on the network, mzpico.local (lwIP's mDNS responder; one
// UDP control block, timers and IGMP: lwipopts.h). Told again at every
// connect; taken off the interface before the radio is shut down.
static bool g_name_init = false, g_name_on = false;
static void name_on(void) {
    struct netif *n = &cyw43_state.netif[CYW43_ITF_STA];
    if (!g_name_init) { mdns_resp_init(); g_name_init = true; }
    if (g_name_on) mdns_resp_restart(n);
    else g_name_on = mdns_resp_add_netif(n, "mzpico") == ERR_OK;
}
static void name_off(void) {
    struct netif *n = &cyw43_state.netif[CYW43_ITF_STA];
    if (g_name_on) {
        mdns_resp_remove_netif(n);
        // lwIP takes off its probe timer only; the others would fire after
        // the next start of the radio, on an interface that has no responder
        // (lwIP's timer list outlives cyw43_arch_deinit). There is no
        // timer of a question that came in parts: lwipopts.h has no pool
        // for those.
        sys_untimeout(mdns_multicast_timeout_reset_ipv4, n);
        sys_untimeout(mdns_multicast_probe_timeout_reset_ipv4, n);
        sys_untimeout(mdns_multicast_timeout_25ttl_reset_ipv4, n);
        sys_untimeout(mdns_send_multicast_msg_delayed_ipv4, n);
        sys_untimeout(mdns_send_unicast_msg_delayed_ipv4, n);
    }
    g_name_on = false;
}

// WiFi state machine helpers
static bool wifi_init_hardware(void) {
    if (wifi_state.init_done) return true;
    
    if (cyw43_arch_init() != 0) {
        return false;
    }
    cyw43_arch_enable_sta_mode();
    wifi_state.init_done = true;
    return true;
}

static bool g_scan_running = false;   // a WiFi scan owns the radio (handle_wifi_scan)

static void wifi_start_connection_attempt(void) {
    // No join while a scan runs: a join can abort the scan in the CYW43
    // firmware, and the driver then never reports it finished
    if (g_scan_running) return;

    // Backoff still running: do nothing this iteration. Signed diff so the
    // comparison survives to_ms_since_boot() wraparound.
    if ((int32_t)(to_ms_since_boot(get_absolute_time()) - wifi_state.next_attempt_ms) < 0) {
        return;
    }

    // A scrambled password of the ini is decoded here, once (core 0, long
    // after core 1 read the ini). One this card cannot read is no password:
    // no join with garbage - give up as after the last retry, and
    // WIFISTATUS says why (wifi_secret.hpp)
    if (wifi_secret::boot_resolve(g_wifi_pass, sizeof(g_wifi_pass))) g_cfg.auth = DEFAULT_AUTH;
    if (wifi_secret::unreadable()) wifi_state.attempt = g_cfg.maxRetries;

    if (wifi_state.attempt >= g_cfg.maxRetries) {
        name_off(); cyw43_arch_deinit();
        wifi_state.init_done = false;
        set_state(CloudWifiState::ERROR, g_last_error ? g_last_error : -2);
        return;
    }
    
    int rc = cyw43_arch_wifi_connect_async(g_cfg.ssid, g_cfg.pass, g_cfg.auth);
    if (rc != 0) {
        wifi_state.attempt++;
        set_state(CloudWifiState::CONNECTING, rc);
    } else {
        wifi_state.connect_pending = true;
        wifi_state.connect_start_ms = to_ms_since_boot(get_absolute_time());
    }
}

static void wifi_poll_connection_status(void) {
    cyw43_arch_poll();
    int status = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
    
    if (status == CYW43_LINK_UP) {
        wifi_state.connect_pending = false;
        set_state(CloudWifiState::CONNECTED);
        clock_ntp_on_connected();   // every CONNECTED edge: first connect, reconnects, WIFISET
        name_on();
        cloud_add_device("cloud");
        heap_diag_mark_wifi_up();
        if (!g_rest_started) {
            if (rest_api_init() == 0) {
                g_rest_started = true;
            }
        }
        return;
    }
    
    if (status == CYW43_LINK_BADAUTH || status == CYW43_LINK_FAIL) {
        wifi_state.connect_pending = false;
        wifi_state.attempt++;
        set_state(CloudWifiState::CONNECTING, status);
        // Non-blocking backoff: core0 also renders I2S audio in this poll
        // loop, and a blocked core0 leaves the DMA replaying the last
        // buffer as a steady tone (and overflows the PSG write queue).
        // Defer the next attempt via a deadline instead of sleeping.
        wifi_state.next_attempt_ms = to_ms_since_boot(get_absolute_time()) + wifi_state.backoff_ms;
        wifi_state.backoff_ms = (wifi_state.backoff_ms < WIFI_MAX_BACKOFF_MS) ?
                                 wifi_state.backoff_ms * 2 : WIFI_MAX_BACKOFF_MS;
        return;
    }
    
    // Check timeout
    uint32_t elapsed = to_ms_since_boot(get_absolute_time()) - wifi_state.connect_start_ms;
    if (elapsed > WIFI_CONNECT_TIMEOUT_MS) {
        wifi_state.connect_pending = false;
        wifi_state.attempt++;
        set_state(CloudWifiState::CONNECTING, -1);
    }
}

static void wifi_state_machine(void) {
    switch (g_state) {
        case CloudWifiState::INIT:
            set_state(CloudWifiState::STARTING);
            break;
            
        case CloudWifiState::STARTING:
            if (!wifi_init_hardware()) {
                set_state(CloudWifiState::ERROR, -1);
                break;
            }
            set_state(CloudWifiState::CONNECTING);
            wifi_state.attempt = 0;
            wifi_state.backoff_ms = 1000;
            wifi_state.connect_pending = false;
            // "due now" as the current time: 0 reads as the future once the
            // millisecond counter passes 2^31 (~24.9 days) and stalls the retries
            wifi_state.next_attempt_ms = to_ms_since_boot(get_absolute_time());
            break;
            
        case CloudWifiState::CONNECTING:
            if (!wifi_state.connect_pending) {
                wifi_start_connection_attempt();
            } else {
                wifi_poll_connection_status();
            }
            break;
            
        case CloudWifiState::CONNECTED:
            if (!shutting_down) {
                cyw43_arch_poll();
            }
            break;
            
        case CloudWifiState::ERROR:
        case CloudWifiState::DISCONNECTED:
            break;
    }
}

static bool is_wifi_connecting(void) {
    return g_state == CloudWifiState::INIT || 
           g_state == CloudWifiState::STARTING || 
           g_state == CloudWifiState::CONNECTING;
}

static bool cloud_submit(const char *path, CloudCmd what, CloudDirSink *dsink, CloudFileSink *fsink, CloudRawSink *rsink,
                         CloudCompleteFn done, void *done_ctx) {
    if (g_cloud_cmd.pending || g_cloud_cmd.running) return false;
    // An abandoned (timed-out) request still owns the HTTP client state
    // until its lwIP callbacks finish; don't start a new exchange under it
    if (g_http_in_flight && !g_http_req.complete) return false;
    g_cloud_cmd.what = what;
    g_cloud_cmd.dir_sink = dsink;
    g_cloud_cmd.file_sink = fsink;
    g_cloud_cmd.raw_sink = rsink;
    g_cloud_cmd.done = done;
    g_cloud_cmd.done_ctx = done_ctx;
    snprintf(g_cloud_cmd.path, sizeof(g_cloud_cmd.path), "%s", path);
    __asm volatile("" ::: "memory");
    g_cloud_cmd.pending = true;
    return true;
}

bool cloud_submit_dir(const char *path, CloudDirSink *sink, CloudCompleteFn done, void *done_ctx) {
    return cloud_submit(path, CloudCmd::DIR, sink, nullptr, nullptr, done, done_ctx);
}

bool cloud_submit_file(const char *path, CloudFileSink *sink, CloudCompleteFn done, void *done_ctx) {
    return cloud_submit(path, CloudCmd::FILE, nullptr, sink, nullptr, done, done_ctx);
}

bool cloud_submit_raw(const char *url, CloudRawSink *sink, CloudCompleteFn done, void *done_ctx) {
    return cloud_submit(url, CloudCmd::RAW, nullptr, nullptr, sink, done, done_ctx);
}

static void handle_cloud_command(void) {
    if (!g_cloud_cmd.pending) return;
    g_cloud_cmd.running = true;
    __asm volatile("" ::: "memory");
    g_cloud_cmd.pending = false;

    char msg[64] = {0};
    int ret = 0;
    switch (g_cloud_cmd.what) {
    case CloudCmd::DIR:  ret = cloud_list_dir(g_cloud_cmd.path, g_cloud_cmd.dir_sink, msg, sizeof(msg)); break;
    case CloudCmd::FILE: ret = cloud_download(g_cloud_cmd.path, g_cloud_cmd.file_sink, msg, sizeof(msg)); break;
    case CloudCmd::RAW:  ret = cloud_raw(g_cloud_cmd.path, g_cloud_cmd.raw_sink); break;
    }

    // free for the next one before it is told: its answer may be the next one
    const CloudCompleteFn done = g_cloud_cmd.done;
    void *const ctx = g_cloud_cmd.done_ctx;
    __asm volatile("" ::: "memory");
    g_cloud_cmd.running = false;
    if (done) done(ctx, ret, msg);
}

static void handle_reconnect_request(void) {
    if (!g_reconnect_requested) return;
    
    g_reconnect_requested = false;
    if (g_rest_started) {
        rest_api_shutdown();
        g_rest_started = false;
    }
    set_state(CloudWifiState::DISCONNECTED);
    name_off(); cyw43_arch_deinit();
    wifi_state.init_done = false;
    set_state(CloudWifiState::STARTING);
}

// Adopt credentials from cloud_wifi_change(). Leaves the current network
// instead of cyw43_arch_deinit(): lwIP and its sockets stay valid (an
// abandoned HTTP request or the relay socket then fail by their own
// timeouts), and the REST server keeps its listening socket.
static void handle_credentials_change(void) {
    const char *ssid, *pass;
    volatile uint32_t *ack;
    uint32_t req;
    if (g_new_req != g_new_ack) { ssid = g_new_ssid; pass = g_new_pass; ack = &g_new_ack; req = g_new_req; }
    else if (g_old_req != g_old_ack) { ssid = g_old_ssid; pass = g_old_pass; ack = &g_old_ack; req = g_old_req; }
    else return;
    __asm volatile("" ::: "memory");
    if (ack == &g_old_ack && !strcmp(g_wifi_ssid, ssid) && !strcmp(g_wifi_pass, pass) &&
        (g_state == CloudWifiState::CONNECTED || is_wifi_connecting())) {
        *ack = req;                       // back on that network already
        return;
    }
    memcpy(g_wifi_ssid, ssid, sizeof(g_wifi_ssid));
    memcpy(g_wifi_pass, pass, sizeof(g_wifi_pass));
    g_cfg.auth = g_wifi_pass[0] ? DEFAULT_AUTH : CYW43_AUTH_OPEN;
    __asm volatile("" ::: "memory");
    *ack = req;
    if (!wifi_state.init_done) {          // never started, or gave up (deinit'ed)
        set_state(g_wifi_ssid[0] ? CloudWifiState::STARTING : CloudWifiState::DISCONNECTED);
        return;
    }
    cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
    // The old address survives the leave (and DHCP's reboot keeps it): the
    // first link check would then report CONNECTED with the previous
    // network's IP. With no address the link is up only once DHCP binds.
    netif_set_addr(&cyw43_state.netif[CYW43_ITF_STA], IP4_ADDR_ANY4, IP4_ADDR_ANY4, IP4_ADDR_ANY4);
    // back to no network at all (cloud_wifi_revert): idle until the next change
    set_state(g_wifi_ssid[0] ? CloudWifiState::CONNECTING : CloudWifiState::DISCONNECTED);
    wifi_state.attempt = 0;
    wifi_state.backoff_ms = 1000;
    wifi_state.connect_pending = false;
    wifi_state.next_attempt_ms = to_ms_since_boot(get_absolute_time());
}

// ---- WiFi scan (core 0) ----
// Core 1 sets g_scan_req (with done/ctx written first); core 0 runs the
// scan, fills g_scan[], sorts it and calls done. g_scan_busy covers the
// whole request on core 0 so a second request is refused, not queued.
static CloudScanResult g_scan[CLOUD_SCAN_MAX];
static int g_scan_n = 0;
static volatile bool g_scan_req = false;
static volatile bool g_scan_busy = false;
static uint32_t g_scan_start_ms = 0;
static CloudCompleteFn g_scan_done = nullptr;
static void *g_scan_ctx = nullptr;
static const uint32_t SCAN_TIMEOUT_MS = 15000;

bool cloud_wifi_scan(CloudCompleteFn done, void *done_ctx) {
    if (g_scan_req || g_scan_busy) return false;
    g_scan_done = done;
    g_scan_ctx = done_ctx;
    __asm volatile("" ::: "memory");
    g_scan_busy = true;
    g_scan_req = true;
    return true;
}

int cloud_wifi_scan_results(const CloudScanResult **out) {
    *out = g_scan;
    return g_scan_n;
}

// One access point heard (runs inside cyw43_arch_poll on core 0)
static int scan_result_cb(void *env, const cyw43_ev_scan_result_t *r) {
    (void)env;
    // a timed-out scan keeps calling back (the driver has no abort)
    if (!g_scan_running) return 0;
    if (!r || !r->ssid_len || r->ssid_len > 32) return 0;   // hidden network
    // a name with control bytes cannot be sent back: WIFISET parameters
    // end at the first byte below 0x20
    for (int k = 0; k < r->ssid_len; k++) if (r->ssid[k] < 0x20) return 0;
    char name[33];
    memcpy(name, r->ssid, r->ssid_len);
    name[r->ssid_len] = 0;
    int8_t rssi = r->rssi < -127 ? -127 : (r->rssi > 0 ? 0 : (int8_t)r->rssi);
    int i, weakest = -1;
    for (i = 0; i < g_scan_n; i++) {
        if (!strcmp(g_scan[i].ssid, name)) {           // same network: keep the strongest AP
            if (rssi > g_scan[i].rssi) { g_scan[i].rssi = rssi; g_scan[i].auth = r->auth_mode; g_scan[i].channel = (uint8_t)r->channel; }
            return 0;
        }
        if (weakest < 0 || g_scan[i].rssi < g_scan[weakest].rssi) weakest = i;
    }
    if (g_scan_n < CLOUD_SCAN_MAX) i = g_scan_n++;
    else if (rssi > g_scan[weakest].rssi) i = weakest; // full: replace the weakest
    else return 0;
    memset(g_scan[i].ssid, 0, sizeof(g_scan[i].ssid));   // NUL-padded: a reused slot keeps no tail
    memcpy(g_scan[i].ssid, name, r->ssid_len);
    g_scan[i].rssi = rssi;
    g_scan[i].auth = r->auth_mode;
    g_scan[i].channel = (uint8_t)r->channel;
    return 0;
}

static void scan_finish(int result) {
    // strongest first (insertion sort, at most 16)
    for (int i = 1; i < g_scan_n; i++) {
        CloudScanResult t = g_scan[i];
        int j = i - 1;
        while (j >= 0 && g_scan[j].rssi < t.rssi) { g_scan[j + 1] = g_scan[j]; j--; }
        g_scan[j + 1] = t;
    }
    g_scan_running = false;
    CloudCompleteFn done = g_scan_done;
    void *ctx = g_scan_ctx;
    __asm volatile("" ::: "memory");
    g_scan_busy = false;
    if (done) done(ctx, result, "");
}

static void handle_wifi_scan(void) {
    if (g_scan_running) {
        // the results arrive in cyw43_arch_poll(); nothing else polls in
        // the ERROR state or between connection attempts
        cyw43_arch_poll();
        if (!cyw43_wifi_scan_active(&cyw43_state)) scan_finish(0);
        else if (to_ms_since_boot(get_absolute_time()) - g_scan_start_ms > SCAN_TIMEOUT_MS) scan_finish(CLOUD_ERR_TIMEOUT);
        return;
    }
    if (!g_scan_req) return;
    g_scan_req = false;
    __asm volatile("" ::: "memory");
    g_scan_n = 0;
    // WiFi given up (deinit'ed) or never started: the radio has to be up
    // to scan. cyw43_arch_init blocks core 0 for ~1 s (audio stutters).
    if (!wifi_state.init_done && !wifi_init_hardware()) { scan_finish(CLOUD_ERR_NOT_CONNECTED); return; }
    // A join in progress (typically retrying a wrong or absent network at
    // first setup) is given up: the user is about to pick a network, and
    // joining during the scan can abort it. Attempts resume afterwards.
    if (wifi_state.connect_pending) {
        cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
        wifi_state.connect_pending = false;
    }
    // A timed-out scan may still be running in the driver (it has no
    // abort): starting another would mix its late results into this one
    if (cyw43_wifi_scan_active(&cyw43_state)) { scan_finish(CLOUD_ERR_BUSY); return; }
    cyw43_wifi_scan_options_t opts = {};
    if (cyw43_wifi_scan(&cyw43_state, &opts, nullptr, scan_result_cb) != 0) { scan_finish(CLOUD_ERR_BUSY); return; }
    g_scan_running = true;
    g_scan_start_ms = to_ms_since_boot(get_absolute_time());
}

static void core0_poll_loop(void) {
    while (!shutting_down) {
        // Process audio sources with minimal latency (must be on core0)
        i2s_audio_poll();
        heap_diag_poll();   // low-water mark sample, every 100 ms
        handle_credentials_change();
        handle_wifi_scan();
        
        if (is_wifi_connecting()) {
            wifi_state_machine();
        } else if (g_state == CloudWifiState::CONNECTED) {
            if (!shutting_down) {
                cyw43_arch_poll();
                rssi_poll();        // for the web interface's status, when it is looked at
                net_relay_poll();   // multiplayer relay socket (net_relay.cpp)
            }
            handle_reconnect_request();
        }
        // Run in every state: a command queued while WiFi is down must
        // fail fast (the Z80 is polling IN_PROGRESS on the status port)
        handle_cloud_command();
        rest_api_poll();    // files on their way to storage (receive.hpp), in every state too
        tight_loop_contents();
    }
}

int cloud_init(void) {
    // Start poll loop immediately on core0
    core0_poll_loop();
    return 0;
}

#define MAX_JSON_RESPONSE_SIZE 16384  // 16KB should be enough for directory listing

// Context for accumulating HTTP response. Heap, for the listing's
// duration only (16 KB idle in .bss was the biggest single static): it
// must not live on a 4 KB core stack, and it is freed only once
// http_request_and_wait() has returned, i.e. with g_http_cb_armed false.
// An abandoned request's late callbacks still receive the stale pointer as
// their arg, but cloud_receive_fn tests g_http_cb_armed before touching
// *ctx and only null-checks the pointer otherwise; a new request (which
// re-arms) cannot start until the abandoned one has completed. Callbacks
// run inside cyw43_arch_poll() on this same core (poll architecture), so
// no callback can be mid-copy when the context is freed.
typedef struct {
    char buffer[MAX_JSON_RESPONSE_SIZE];
    uint16_t offset;
    bool overflow;
} HTTP_RESPONSE_CTX;
static_assert(sizeof(HTTP_RESPONSE_CTX) == CLOUD_LIST_ANSWER, "cloud_fs.hpp CLOUD_LIST_ANSWER is the size of the listing's answer buffer");

// Context for a file download, streamed directly into the sink buffer
// buffer (no intermediate copy)
enum ChunkState {
    CHUNK_SIZE,
    CHUNK_DATA,
    CHUNK_TRAILER
};

typedef struct {
    uint8_t *buffer;
    uint8_t *const *segs;   // non-null: buffer is CLOUD_SEG_SIZE pieces
    uint32_t capacity;
    uint32_t offset;
    bool overflow;
    // Chunked transfer encoding state
    enum ChunkState state;
    uint32_t chunk_remaining;
    char size_buf[16];
    uint8_t size_buf_len;
} FILE_DOWNLOAD_CTX;

static FILE_DOWNLOAD_CTX g_download_ctx;

// Append n bytes at ctx->offset (the caller checked the capacity)
static void download_put(FILE_DOWNLOAD_CTX *ctx, const uint8_t *src, uint32_t n) {
    if (!ctx->segs) {
        memcpy(ctx->buffer + ctx->offset, src, n);
        ctx->offset += n;
        return;
    }
    while (n) {
        const uint32_t o = ctx->offset & (CLOUD_SEG_SIZE - 1);
        uint32_t k = CLOUD_SEG_SIZE - o;
        if (k > n) k = n;
        memcpy(ctx->segs[ctx->offset >> CLOUD_SEG_SHIFT] + o, src, k);
        ctx->offset += k;
        src += k;
        n -= k;
    }
}

// Custom receive callback that accumulates response data
static err_t cloud_receive_fn(void *arg, struct altcp_pcb *conn, struct pbuf *p, err_t err) {
    if (err != ERR_OK || !p) {
        return err;
    }

    HTTP_RESPONSE_CTX *ctx = (HTTP_RESPONSE_CTX*)arg;
    // With a recv_fn, lwIP's http_client leaves acknowledging the body to
    // us: without altcp_recved() the TCP window closes after TCP_WND bytes
    // and any longer listing stalls until the server gives up
    if (!ctx || !g_http_cb_armed) { // abandoned request: drop the data
        if (ctx) altcp_recved(conn, p->tot_len);
        pbuf_free(p);
        return ctx ? ERR_OK : ERR_ARG;
    }
    altcp_recved(conn, p->tot_len);
    
    // Copy data from pbuf to buffer
    uint16_t to_copy = p->tot_len;
    if (ctx->offset + to_copy >= MAX_JSON_RESPONSE_SIZE) {
        to_copy = MAX_JSON_RESPONSE_SIZE - ctx->offset - 1;
        ctx->overflow = true;
    }
    
    pbuf_copy_partial(p, ctx->buffer + ctx->offset, to_copy, 0);
    ctx->offset += to_copy;
    ctx->buffer[ctx->offset] = '\0';
    
    pbuf_free(p);
    return ERR_OK;
}

static void add_dir_entry(CloudDirSink *sink, const char *name, size_t name_len, bool is_dir, uint32_t size) {
    sink->add(sink->ctx, name, name_len, is_dir, size);
}

// Helper to check if a quote is followed by a colon (i.e., it's a JSON key)
static bool is_json_key(const char *after_quote) {
    while (*after_quote == ' ' || *after_quote == '\t') after_quote++;
    return *after_quote == ':';
}

// Parse folders array from JSON
static void parse_folders_array(const char *json, CloudDirSink *mgr) {
    const char *folders_start = strstr(json, "\"folders\":[");
    if (!folders_start) return;
    
    const char *p = folders_start + 11; // Skip "folders":[
    const char *folders_end = strchr(p, ']');
    if (!folders_end) return;
    
    while (*p && p < folders_end) {
        if (*p == '"') {
            p++; // Skip opening quote
            const char *name_start = p;
            while (*p && *p != '"') p++;
            
            if (*p == '"') {
                size_t name_len = p - name_start;
                // Add folder if it's a value (not a key) and has valid length
                if (name_len > 0 && name_len < 32 && !is_json_key(p + 1)) {
                    add_dir_entry(mgr, name_start, name_len, true, 0);
                }
                p++; // Skip closing quote
            }
        } else {
            p++;
        }
    }
}
// Parse a single file object from JSON
static bool parse_file_object(const char *obj_start, const char *obj_end, CloudDirSink *mgr) {
    // Find "name" field
    const char *name_key = strstr(obj_start, "\"name\":\"");
    if (!name_key || name_key > obj_end) return false;
    
    name_key += 8; // Skip "name":"
    const char *name_end = strchr(name_key, '"');
    if (!name_end || name_end > obj_end) return false;
    
    size_t name_len = name_end - name_key;
    if (name_len == 0 || name_len >= 32) return false;
    
    // Find "size" field
    uint32_t file_size = 0;
    const char *size_key = strstr(name_end, "\"size\":");
    if (size_key && size_key < obj_end) {
        file_size = (uint32_t)atoi(size_key + 7);
    }
    
    add_dir_entry(mgr, name_key, name_len, false, file_size);
    return true;
}

// Parse files array from JSON
static void parse_files_array(const char *json, CloudDirSink *mgr) {
    const char *files_start = strstr(json, "\"files\":[");
    if (!files_start) return;
    
    const char *p = files_start + 9; // Skip "files":[
    const char *files_end = strchr(p, ']');
    if (!files_end) return;
    
    while (*p && p < files_end) {
        if (*p == '{') {
            const char *obj_end = strchr(p, '}');
            if (!obj_end || obj_end > files_end) break;
            
            parse_file_object(p, obj_end, mgr);
            p = obj_end + 1;
        } else {
            p++;
        }
    }
}

// Simple JSON parser for cloud directory listing
// Parses: {"path":"...","folders":["..."],"files":[{"name":"...","size":123}]}
static bool parse_cloud_directory_json(const char *json, const char *path, CloudDirSink *mgr) {
    if (!json || !mgr) return false;
    // Add ".." entry for non-root directories
    if (path && strcmp(path, "/") != 0) {
        add_dir_entry(mgr, "..", 2, true, 0);
    }
    
    parse_folders_array(json, mgr);
    parse_files_array(json, mgr);
    
    return true;
}

// Normalize cloud path: strip device prefix (e.g., "cloud:") and ensure leading '/'
static void normalize_cloud_path(const char *path, char *normalized_path, size_t buffer_size) {
    const char *p = path ? path : "/";
    if (p) {
        const char *colon = strchr(p, ':');
        // Only treat as device prefix if ':' appears before any '/'
        const char *slash = strchr(p, '/');
        if (colon && (!slash || colon < slash)) {
            p = colon + 1;
        }
    }
    if (!p || *p == '\0') {
        p = "/";
    }
    if (*p != '/') {
        // prepend '/' if missing
        snprintf(normalized_path, buffer_size, "/%s", p);
    } else {
        snprintf(normalized_path, buffer_size, "%s", p);
    }
}

// Run one HTTP exchange on core 0. The request is started asynchronously
// and pumped from here, keeping lwIP AND the I2S audio path alive (the old
// sync exchange froze audio for its whole duration: the DMA replayed the
// last 2.9 ms buffer as a steady tone and the PSG queue overflowed). The
// Z80 is not in EXWAIT during any of this — it polls the manager status.
static bool http_request_and_wait(const char *hostname, const char *url, void *context,
                                   err_t (*recv_fn)(void*, struct altcp_pcb*, struct pbuf*, err_t),
                                   uint32_t timeout_ms, int *result_out, uint16_t port = 80) {
    if (g_http_in_flight && !g_http_req.complete) return false; // abandoned request still active

    snprintf(g_http_hostname, sizeof(g_http_hostname), "%s", hostname);
    snprintf(g_http_url, sizeof(g_http_url), "%s", url);
    memset(&g_http_req, 0, sizeof(g_http_req));
    g_http_req.hostname = g_http_hostname;
    g_http_req.url = g_http_url;
    g_http_req.port = port;
    g_http_req.headers_fn = http_client_header_print_fn;
    g_http_req.recv_fn = recv_fn;
    g_http_req.callback_arg = context;

    g_http_cb_armed = true;
    if (http_client_request_async(cyw43_arch_async_context(), &g_http_req) != 0) {
        g_http_cb_armed = false;
        // not started (the WiFi is gone, no memory): nothing will ever
        // complete it, and a set flag would refuse every later request
        g_http_in_flight = false;
        return false;
    }
    g_http_in_flight = true;

    absolute_time_t deadline = make_timeout_time_ms(timeout_ms);
    while (!g_http_req.complete) {
        cyw43_arch_poll();
        i2s_audio_poll();
        heap_diag_poll();   // the low-water mark must see the listing's buffer
        if (time_reached(deadline)) {
            // Abandon: the connection may still deliver callbacks later;
            // disarming makes them drop their data instead of writing
            // into a context that has been handed back
            g_http_cb_armed = false;
            return false;
        }
        tight_loop_contents();
    }

    g_http_in_flight = false;
    g_http_cb_armed = false;
    if (result_out) *result_out = g_http_req.result;
    return true;
}

static int cloud_list_dir(const char *path, CloudDirSink *sink, char *msg, size_t msg_len) {
    // the answer's buffer came with the request (and is this function's to free)
    void *given = sink->answer;
    sink->answer = nullptr;
    if (cloud_wifi_state() != CloudWifiState::CONNECTED) {
        free(given);
        snprintf(msg, msg_len, "Cloud WiFi not connected");
        return CLOUD_ERR_NOT_CONNECTED;
    }
    char normalized_path[96];
    normalize_cloud_path(path, normalized_path, sizeof(normalized_path));
    char url[128];
    snprintf(url, sizeof(url), "/list?path=%s", normalized_path);

    HTTP_RESPONSE_CTX *ctx = (HTTP_RESPONSE_CTX *)(given ? given : malloc(sizeof(HTTP_RESPONSE_CTX)));
    if (ctx) memset(ctx, 0, sizeof(HTTP_RESPONSE_CTX));
    if (!ctx) {
        heap_diag_note_oom("list answer, core 0");
        snprintf(msg, msg_len, "Out of memory (listing)");
        return CLOUD_ERR_NO_MEMORY;
    }
    int rc = 0;
    int result;
    // Every path out of http_request_and_wait() leaves g_http_cb_armed
    // false: from here on no callback writes into ctx
    if (!http_request_and_wait("api.mzpico.com", url, ctx, cloud_receive_fn, 10000, &result)) {
        snprintf(msg, msg_len, "HTTP request timeout");
        rc = CLOUD_ERR_TIMEOUT;
    } else if (result != 0) {
        snprintf(msg, msg_len, "HTTP request failed");
        rc = CLOUD_ERR_FAILED;
    } else if (ctx->overflow) {
        snprintf(msg, msg_len, "Response too large");
        rc = CLOUD_ERR_TOO_LARGE;
    } else if (!parse_cloud_directory_json(ctx->buffer, normalized_path, sink)) {
        snprintf(msg, msg_len, "Bad listing");
        rc = CLOUD_ERR_INVALID;
    }
    free(ctx);
    return rc;
}

// Download file callback - parses chunked encoding and buffers data
static err_t cloud_download_fn(void *arg, struct altcp_pcb *conn, struct pbuf *p, err_t err) {
    if (err != ERR_OK || !p) {
        return err;
    }
    
    FILE_DOWNLOAD_CTX *ctx = (FILE_DOWNLOAD_CTX*)arg;
    if (!ctx || !g_http_cb_armed) { // abandoned request: drop the data
        if (ctx) altcp_recved(conn, p->tot_len);
        pbuf_free(p);
        return ctx ? ERR_OK : ERR_ARG;
    }
    
    // Process each pbuf segment in the chain
    for (struct pbuf *q = p; q != NULL; q = q->next) {
        uint8_t *data = (uint8_t*)q->payload;
        uint16_t len = q->len;
        
        for (uint16_t i = 0; i < len; ) {
            if (ctx->state == CHUNK_SIZE) {
                // Read hex chunk size until \r\n
                if (data[i] == '\r') {
                    i++;
                    continue;
                }
                if (data[i] == '\n') {
                    i++;
                    // Parse hex size
                    ctx->size_buf[ctx->size_buf_len] = '\0';
                    ctx->chunk_remaining = strtoul(ctx->size_buf, NULL, 16);
                    ctx->size_buf_len = 0;
                    
                    if (ctx->chunk_remaining == 0) {
                        // Last chunk, just stop processing
                        pbuf_free(p);
                        return ERR_OK;
                    }
                    ctx->state = CHUNK_DATA;
                } else {
                    // Accumulate hex digit
                    if (ctx->size_buf_len < sizeof(ctx->size_buf) - 1) {
                        ctx->size_buf[ctx->size_buf_len++] = data[i];
                    }
                    i++;
                }
            } else if (ctx->state == CHUNK_DATA) {
                // Copy chunk data
                uint32_t to_copy = ctx->chunk_remaining;
                if (to_copy > len - i) {
                    to_copy = len - i;
                }
                
                // Only copy if buffer has space
                if (!ctx->overflow) {
                    if (ctx->offset + to_copy <= ctx->capacity) {
                        download_put(ctx, data + i, to_copy);
                    } else {
                        // Fill remaining space
                        uint32_t space = ctx->capacity - ctx->offset;
                        if (space > 0) download_put(ctx, data + i, space);
                        ctx->overflow = true;
                    }
                }
                
                ctx->chunk_remaining -= to_copy;
                i += to_copy;
                
                if (ctx->chunk_remaining == 0) {
                    ctx->state = CHUNK_TRAILER;
                }
            } else if (ctx->state == CHUNK_TRAILER) {
                // Skip \r\n after chunk
                if (data[i] == '\n') {
                    ctx->state = CHUNK_SIZE;
                }
                i++;
            }
        }
    }
    
    // Tell TCP stack we've processed the data
    altcp_recved(conn, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

// Download into the sink's buffer and validate it as an MZF (header plus
// the body length the header announces). sink->length = bytes to serve.
static int cloud_download(const char *path, CloudFileSink *sink, char *msg, size_t msg_len) {
    if (cloud_wifi_state() != CloudWifiState::CONNECTED) {
        snprintf(msg, msg_len, "Cloud WiFi not connected");
        return CLOUD_ERR_NOT_CONNECTED;
    }
    char normalized_path[96];
    normalize_cloud_path(path, normalized_path, sizeof(normalized_path));
    char url[128];
    snprintf(url, sizeof(url), "/download?path=%s", normalized_path);

    memset(&g_download_ctx, 0, sizeof(g_download_ctx));
    g_download_ctx.buffer = sink->buffer;
    g_download_ctx.segs = sink->segs;
    g_download_ctx.capacity = sink->capacity;

    int result;
    if (!http_request_and_wait("api.mzpico.com", url, &g_download_ctx, cloud_download_fn, 30000, &result)) {
        snprintf(msg, msg_len, "Download timeout");
        return CLOUD_ERR_TIMEOUT;
    }
    if (result != 0) {
        snprintf(msg, msg_len, "Download failed, error code: %d", result);
        return CLOUD_ERR_FAILED;
    }
    if (g_download_ctx.overflow) {
        snprintf(msg, msg_len, "File too large");
        return CLOUD_ERR_TOO_LARGE;
    }
    const uint32_t MZF_HEADER_SIZE = 128;
    const uint32_t MZF_BODY_LEN_OFFSET = 18;
    if (g_download_ctx.offset < MZF_HEADER_SIZE) {
        snprintf(msg, msg_len, "File too small (invalid MZF)");
        return CLOUD_ERR_INVALID;
    }
    uint16_t body_len;
    // the header lies in the first segment (128 < CLOUD_SEG_SIZE)
    const uint8_t *head = g_download_ctx.segs ? g_download_ctx.segs[0] : g_download_ctx.buffer;
    memcpy(&body_len, head + MZF_BODY_LEN_OFFSET, sizeof(body_len));
    const uint32_t total = MZF_HEADER_SIZE + body_len;
    if (g_download_ctx.offset < total) {
        snprintf(msg, msg_len, "File truncated (incomplete MZF)");
        return CLOUD_ERR_INVALID;
    }
    sink->length = total;
    return 0;
}

// ---- a plain GET (cloud_submit_raw) ----
// A test build may ask a server of its own (tests/fw_update/server.py)
#ifndef FW_HOST
#define FW_HOST "api.mzpico.com"
#endif
#ifndef FW_PORT
#define FW_PORT 80
#endif

static err_t cloud_raw_fn(void *arg, struct altcp_pcb *conn, struct pbuf *p, err_t err) {
    if (err != ERR_OK || !p) return err;
    altcp_recved(conn, p->tot_len);
    if (g_http_cb_armed) {                 // else abandoned: the sink may be gone
        CloudRawSink *s = (CloudRawSink *)arg;
        if (s->length <= s->capacity) {
            const uint32_t room = s->capacity - s->length;
            pbuf_copy_partial(p, s->buffer + s->length, (u16_t)(p->tot_len < room ? p->tot_len : room), 0);
            s->length += p->tot_len;       // more than capacity: too large
        }
    }
    pbuf_free(p);
    return ERR_OK;
}

static int cloud_raw(const char *url, CloudRawSink *sink) {
    if (cloud_wifi_state() != CloudWifiState::CONNECTED) return CLOUD_ERR_NOT_CONNECTED;
    int result;
    sink->length = 0;
    if (!http_request_and_wait(FW_HOST, url, sink, cloud_raw_fn, 10000, &result, FW_PORT)) return CLOUD_ERR_TIMEOUT;
    if (result != 0) return CLOUD_ERR_FAILED;
    return sink->length > sink->capacity ? CLOUD_ERR_TOO_LARGE : 0;
}

#endif // USE_PICO_W
