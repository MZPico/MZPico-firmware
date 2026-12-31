//#pragma once (kept minimal header style)
#pragma once
#include <stdint.h>


// WiFi connection lifecycle state
enum class CloudWifiState : uint8_t {
	INIT = 0,
	STARTING,
	CONNECTING,
	CONNECTED,
	DISCONNECTED,
	ERROR,
	NOT_SUPPORTED
};

// Query current WiFi state
CloudWifiState cloud_wifi_state(void);
// The station's IPv4 address, most significant byte first; all zero when
// not connected (or no WiFi). Callable from either core.
void cloud_wifi_ip(uint8_t out[4]);
// The configured SSID (NUL-terminated, at most `n`-1 chars; empty when none
// or no WiFi). Callable from core 1: a change in progress may tear it.
void cloud_wifi_ssid(char *out, unsigned n);
// New credentials at run time (the explorer's WiFi dialog, core 1): copied
// and handed to core 0, which leaves the current network and connects with
// them (an empty password = open network). False while the previous change
// is still being taken over by core 0, or without WiFi.
bool cloud_wifi_change(const char *ssid, const char *pass);
// The network to go back to when an unsaved change is dropped (Settings,
// core 1): remembered before the first cloud_wifi_change ("" = none was
// configured: the card then leaves the network and stays off). revert() never
// waits and touches no storage - a Z80 reset calls it; core 0 does the work
// after a change that is still on its way. Both cloud_wifi_change and
// cloud_wifi_remember are refused (false) until core 0 has taken it over.
// ssid nullptr: the network in use now.
bool cloud_wifi_remember(const char *ssid, const char *pass);
void cloud_wifi_revert(void);
constexpr unsigned CLOUD_SSID_MAX = 32, CLOUD_PASS_MAX = 63;   // 802.11 / WPA2 limits

#include <cstddef>
// Generic cloud access (sinks), used by the unicard device.
// Sinks and contexts must outlive the request and must not be stack locals
// (core 0 fills them). Completion runs on core 0: `result` 0 = OK, else a
// CLOUD_ERR_* code; `msg` is a short text.
enum {
    CLOUD_ERR_NOT_CONNECTED = 1, CLOUD_ERR_TIMEOUT = 2, CLOUD_ERR_FAILED = 3,
    CLOUD_ERR_TOO_LARGE = 4, CLOUD_ERR_BUSY = 5, CLOUD_ERR_NO_MEMORY = 6,
    CLOUD_ERR_INVALID = 7
};
// The buffer for the server's answer to a listing: CLOUD_LIST_ANSWER bytes
// from malloc, taken by whoever asks (core 1, before its own blocks: see
// unicard.cpp startCloudDir) and handed over in the sink. The listing frees
// it, however it ends; nullptr: the listing takes it itself.
constexpr unsigned CLOUD_LIST_ANSWER = 16384 + 4;
struct CloudDirSink {
    void *ctx;
    void (*add)(void *ctx, const char *name, size_t name_len, bool is_dir, uint32_t size);
    void *answer;
};
// The download target: one buffer, or (segs != nullptr) a list of
// CLOUD_SEG_SIZE pieces (lent RAM-disk pool slots); capacity in bytes
constexpr uint32_t CLOUD_SEG_SHIFT = 10;
constexpr uint32_t CLOUD_SEG_SIZE = 1u << CLOUD_SEG_SHIFT;
struct CloudFileSink {
    uint8_t *buffer;
    uint32_t capacity;
    uint32_t length; // filled on completion
    uint8_t *const *segs;
};
typedef void (*CloudCompleteFn)(void *ctx, int result, const char *msg);
// A plain GET of a small answer (the firmware update, fw_fetch.cpp): the body
// as it comes, no chunked framing. length > capacity: it did not fit. The
// answer's status is not looked at. False: another request is not finished, or
// no WiFi in this build
struct CloudRawSink {
    uint8_t *buffer;
    uint32_t capacity;
    uint32_t length;
};
bool cloud_submit_raw(const char *url, CloudRawSink *sink, CloudCompleteFn done, void *done_ctx);

// WiFi scan (the setup program's network list). Results: strongest first,
// one entry per network name (the strongest access point), hidden networks
// left out. Valid from completion until the next scan.
struct CloudScanResult {
    char ssid[33];
    int8_t rssi;        // dBm
    uint8_t auth;       // cyw43 scan auth bits: 0 = open
    uint8_t channel;
};
constexpr int CLOUD_SCAN_MAX = 16;
// Starts a scan on core 0; done(ctx, result, msg) runs on core 0 when it
// ends (0 = OK, else CLOUD_ERR_*). False while a scan is pending or without WiFi.
bool cloud_wifi_scan(CloudCompleteFn done, void *done_ctx);
int cloud_wifi_scan_results(const CloudScanResult **out);

#ifdef USE_PICO_W

// Configuration for WiFi; may be extended with static IP, cert pinning, etc.
struct CloudWifiConfig {
	const char *ssid;        // SSID string
	const char *pass;        // Passphrase (WPA2/WPA3)
	uint32_t auth;           // cyw43 auth mode constant
	uint8_t maxRetries;      // Max connection attempts before ERROR
};

// Set runtime config (call before cloud_init). Does not copy strings.
void cloud_wifi_set_config(const CloudWifiConfig &cfg);


// Retrieve last error code (implementation-specific, 0 == none)
int cloud_wifi_last_error(void);

// Request a reconnect (sets a flag processed by core1 loop)
void cloud_wifi_request_reconnect(void);

// Initialize WiFi and start poll loop on core1 (idempotent)
int cloud_init(void);

bool cloud_submit_dir(const char *path, CloudDirSink *sink, CloudCompleteFn done, void *done_ctx);
bool cloud_submit_file(const char *path, CloudFileSink *sink, CloudCompleteFn done, void *done_ctx);

#endif // USE_PICO_W
