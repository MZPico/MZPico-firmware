#pragma once
#include <cstdint>
enum class CloudWifiState : uint8_t { INIT = 0, STARTING, CONNECTING, CONNECTED, DISCONNECTED, ERROR, NOT_SUPPORTED };
inline CloudWifiState g_sim_wifi_state = CloudWifiState::NOT_SUPPORTED;
inline CloudWifiState cloud_wifi_state(void) { return g_sim_wifi_state; }
inline uint8_t g_sim_ip[4];
inline void cloud_wifi_ip(uint8_t out[4]) { for (int i = 0; i < 4; i++) out[i] = g_sim_ip[i]; }
inline void cloud_wifi_ssid(char *out, unsigned n) { if (n) out[0] = 0; }
#ifdef WIFI_SECRET_SIM   // wifi.cpp: WIFISET goes through, the test sees what the card would join with
#include <string>
inline std::string g_sim_wifi_ssid, g_sim_wifi_pass;
inline std::string g_sim_wifi_old_ssid, g_sim_wifi_old_pass;
inline int g_sim_wifi_joins = 0, g_sim_wifi_busy = 0;   // busy: core 0 still has the change before this one
inline bool cloud_wifi_change(const char *s, const char *p) { if (g_sim_wifi_busy) return false; g_sim_wifi_ssid = s; g_sim_wifi_pass = p; g_sim_wifi_joins++; return true; }
inline bool cloud_wifi_remember(const char *s, const char *p) { g_sim_wifi_old_ssid = s ? s : g_sim_wifi_ssid; g_sim_wifi_old_pass = s ? p : g_sim_wifi_pass; return true; }
inline void cloud_wifi_revert(void) { if (g_sim_wifi_ssid == g_sim_wifi_old_ssid && g_sim_wifi_pass == g_sim_wifi_old_pass) return; g_sim_wifi_ssid = g_sim_wifi_old_ssid; g_sim_wifi_pass = g_sim_wifi_old_pass; g_sim_wifi_joins++; }
#else
inline bool cloud_wifi_change(const char *, const char *) { return false; }
#endif
constexpr unsigned CLOUD_SSID_MAX = 32, CLOUD_PASS_MAX = 63;
enum { CLOUD_ERR_NOT_CONNECTED = 1, CLOUD_ERR_TIMEOUT = 2, CLOUD_ERR_FAILED = 3, CLOUD_ERR_TOO_LARGE = 4, CLOUD_ERR_BUSY = 5, CLOUD_ERR_NO_MEMORY = 6, CLOUD_ERR_INVALID = 7 };
#include <cstddef>
struct CloudDirSink { void *ctx; void (*add)(void *ctx, const char *name, size_t name_len, bool is_dir, uint32_t size); };
constexpr uint32_t CLOUD_SEG_SHIFT = 10;
constexpr uint32_t CLOUD_SEG_SIZE = 1u << CLOUD_SEG_SHIFT;
struct CloudFileSink { uint8_t *buffer; uint32_t capacity; uint32_t length; uint8_t *const *segs; };
typedef void (*CloudCompleteFn)(void *ctx, int result, const char *msg);
inline bool cloud_submit_dir(const char *, CloudDirSink *, CloudCompleteFn, void *) { return false; }
inline bool cloud_submit_file(const char *, CloudFileSink *, CloudCompleteFn, void *) { return false; }
struct CloudRawSink { uint8_t *buffer; uint32_t capacity; uint32_t length; };
inline bool (*g_sim_server)(const char *url, CloudRawSink *, CloudCompleteFn, void *) = nullptr;   // draft.cpp
inline bool cloud_submit_raw(const char *u, CloudRawSink *s, CloudCompleteFn f, void *c) { return g_sim_server && g_sim_server(u, s, f, c); }
struct CloudScanResult { char ssid[33]; int8_t rssi; uint8_t auth; uint8_t channel; };
constexpr int CLOUD_SCAN_MAX = 16;
inline bool cloud_wifi_scan(CloudCompleteFn, void *) { return false; }
inline int cloud_wifi_scan_results(const CloudScanResult **out) { *out = nullptr; return 0; }
