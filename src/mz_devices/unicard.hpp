// Unicard-compatible repository device: the MZ-800 side of the Unicard
// "MZFREPO" protocol on ports 0x50 (command / status) and 0x51 (data), with
// MZPico extensions in the unused command range 0x90-0xEF.
//
// Protocol reference: mz800emu src/emulator/hw-generic/unicard/unimgr.c and
// unimgr_commands.h (documented emulation, treated as the oracle), the
// Unicard mk3 firmware emu_MZFREPO.c, and docs/design/unicard-migration-plan.md.
#pragma once

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>
#include "mz_devices.hpp"
#include "common.hpp"
#include "ff.h"
#include "inflate.h"
// Jobs for core 1 and the snapshot (web_job.hpp, web_snap.hpp): only where a
// web server can ask for them - and in the host harnesses
#if defined(USE_PICO_W) || defined(UNICARD_HOST_SIM)
#define MZPICO_WEB_JOBS 1
#endif
#include "cloud_fs.hpp"
#include "unicard_net.hpp"
#include "setup_form.hpp"
#include "setup_picker.hpp"

struct IniCheckRecord;

constexpr uint8_t UNICARD_DEFAULT_BASE_PORT = 0x50;
// ini section name: the management device keeps its historical [pico_mgr]
// name, only the protocol behind it changed (Unicard on 0x50/0x51 since v0.4.0)
constexpr const char UNICARD_ID[] = "pico_mgr";
constexpr bool UNICARD_EXWAIT = true;

// Command codes (unimgr_commands.h). Names keep the Unicard spelling.
namespace uc {
enum : uint8_t {
    cmdRESET = 0x00, cmdASCII = 0x01, cmdSHASCII = 0x02, cmdSTSR = 0x03,
    cmdSTORNO = 0x04, cmdREV = 0x05, cmdREVD = 0x06, cmdBOOT = 0x07,
    cmdGDGSYNC = 0x0B,
    cmdFDDMOUNT = 0x10, cmdINTCALLER = 0x11,
    cmdGETFREE = 0x20, cmdCHDIR = 0x21, cmdGETCWD = 0x22,
    cmdSTAT = 0x30, cmdUNLINK = 0x31, cmdCHMOD = 0x32, cmdUTIME = 0x33,
    cmdRENAME = 0x34,
    cmdMKDIR = 0x40, cmdREADDIR = 0x41, cmdFILELIST = 0x42, cmdNEXT = 0x43,
    cmdOPEN = 0x50, cmdSEEK = 0x51, cmdTRUNC = 0x52, cmdSYNC = 0x53,
    cmdCLOSE = 0x54, cmdTELL = 0x55, cmdSIZE = 0x56,
    cmdRTCSETD = 0x60, cmdRTCSETT = 0x61, cmdRTCGETD = 0x62, cmdRTCGETT = 0x63,
    // MZPico extensions (docs/design/unicard-migration-plan.md)
    cmdX_LISTVOL = 0x90, cmdX_RESTART = 0x91,   // 0x94 was INIDEFAULT (v0.7.0)
    cmdX_GETCONFIG = 0x92, cmdX_WIFISTATUS = 0x93,
    cmdX_INFO = 0x95, cmdX_SETSORT = 0x96, cmdX_SERVEDSUM = 0x97, cmdX_MOUNTS = 0x98, cmdX_SETCONFIG = 0x99, cmdX_COPY = 0x9A, cmdX_CLOUDMAX = 0x9B, cmdX_WIFISET = 0x9C, cmdX_CARDINFO = 0x9D, cmdX_WIFISCAN = 0x9E, cmdX_INI = 0x9F,
    // MZPico extensions continue at 0xB0 (0x90-0x9F full, NET uses 0xA0-0xA9)
    cmdX_AUDIOSET = 0xB0,
    // 0xB1 is kept for the update check (issue #23)
    cmdX_FORM = 0xB2,                  // Settings forms: setup_form.hpp
    cmdX_INICHECK = 0xB3,              // check the ini the next boot loads: ini_check.hpp
    cmdX_IDLE = 0xB4,                  // "anything to do?" from a program waiting for a key: web_job.hpp
    // Internal: reported in status byte 1 while streaming a file
    cmdINTGETC = 0xF0, cmdINTPUTC = 0xF1
};

// Status byte 2 when ERROR is set (MZPico extension; the Unicard returns 0)
enum : uint8_t {
    errNONE = 0, errNOT_IMPLEMENTED = 1, errBAD_PARAM = 2, errOVERFLOW = 3,
    errNO_FILE = 4, errBUSY = 5, errFATFS = 6, // see status byte 3
    errCLOUD = 7, // status byte 3 = CLOUD_ERR_*
    errWEB = 8    // Setup is open in a browser: what changes the configuration is refused
};

constexpr uint8_t FA_UNIMGR_ASCII_CNV = 0x20; // OPEN mode bit: SharpASCII file
constexpr uint8_t REVD_SUBTYPE_MZPICO = 0x4D; // 'M' in REVD byte 2
}

class UnicardDevice final : public MZDevice {
public:
    UnicardDevice();
    ~UnicardDevice();
    int init() override;
    int isInterrupt() override { return 0; }
    bool needsExwait() const override { return UNICARD_EXWAIT; }
    std::vector<uint8_t> getReadPorts() const override;
    std::vector<uint8_t> getWritePorts() const override;
    static std::string getDevType() { return UNICARD_ID; }
    int readConfig(dictionary *ini) override;
    int flush() override;
    void softReset() override; // = cmdRESET: close everything, CWD root, ASCII

    RAM_FUNC static int writeCmd(MZDevice* self, uint8_t port, uint8_t dt, uint8_t high_addr);
    RAM_FUNC static int readStatus(MZDevice* self, uint8_t port, uint8_t* dt, uint8_t high_addr);
    RAM_FUNC static int writeData(MZDevice* self, uint8_t port, uint8_t dt, uint8_t high_addr);
    RAM_FUNC static int readData(MZDevice* self, uint8_t port, uint8_t* dt, uint8_t high_addr);

private:
    enum class Phase : uint8_t { DONE, PARAMRQ, DOUTRQ, ASYNC };
    enum class Stream : uint8_t { NONE, DIR_BIN, DIR_TXT, DIR_SORTED, CONFIG, WIFI_SCAN, INI, FORM, INI_CHECK };

    static constexpr uint16_t PARAM_BUFFER_SIZE = 255;
    static constexpr uint16_t REC_BUFFER_SIZE = 112;  // FILINFO 55, config record 80, INI record 112
    static constexpr uint8_t INI_RECORD_SIZE = 112;
    static constexpr uint8_t FILINFO_RECORD_SIZE = 55; // 23 + _MAX_LFN(32)
    static constexpr uint8_t WIFI_SCAN_RECORD_SIZE = 36; // ssid[33], rssi, auth, channel
    static constexpr uint8_t UC_MAX_LFN = 32;

    // --- command / parameter machinery
    void doCommand(uint8_t cmd);
    void beginParams(const char* fmt);
    void onParamByte(uint8_t data);
    void onParamsComplete();
    void setOutput(const uint8_t* p, uint16_t n, bool txt);
    void setError(uint8_t code) { sts_err_ = true; err_code_ = code; phase_ = Phase::DONE; }
    void setOk() { sts_err_ = false; err_code_ = uc::errNONE; }
    void ffDone(FRESULT r) { ff_res_ = r; if (r == FR_OK) setOk(); else setError(uc::errFATFS); phase_ = Phase::DONE; }

    // --- filesystem helpers
    void closeFile();
    void closeDir();
    bool fileOpen() const { return file_open_ || mem_ != nullptr; }
    void publishSnapshot();            // web_snap.hpp: what core 0 may show of this card
public:
    // ---- for the web's jobs (unicard_web.cpp); core 1, inside IDLE ----
    static UnicardDevice* theCard();    // the card's Unicard device, nullptr before it exists
    enum WebOpen : uint8_t { WO_OK = 0, WO_MZ = 1, WO_FILE = 2 };
    uint8_t webSetupOpen();             // the draft becomes the browser's
    void webSetupClose();               // dropped, as Setup's DISCARD on leaving
    // one slice of the waiting job, in this device. idle: from the IDLE
    // command, where the device's command state is free (Setup's forms run
    // the FORM command's code and need that)
    void webJobSlice(bool idle);
    enum WebStore : uint8_t { WS_OK = 0, WS_FILE = 1, WS_FAILED = 2 };
    uint8_t webPasswordStore(const char* record_text);   // [cloud] web_password_enc, in the file at once
    uint8_t draftOwner() const { return static_cast<uint8_t>(draft_owner_); }   // 0 nobody, 1 the MZ-800, 2 a browser
    // Setup's forms for the browser: the FORM command's own code, its answer as hex in JSON
    size_t webForm(const char* arg, char* out, size_t size);
    size_t webFields(const char* page, unsigned* row, char* out, size_t size, bool* end);
#ifdef UNICARD_HOST_SIM
    // the host tests call them as IDLE's job does
    size_t webFormIdle(const char* arg, char* out, size_t size) { web_idle_ = true; const size_t n = webForm(arg, out, size); web_idle_ = false; return n; }
    size_t webFieldsIdle(const char* page, unsigned* row, char* out, size_t size, bool* end) { web_idle_ = true; const size_t n = webFields(page, row, out, size, end); web_idle_ = false; return n; }
#endif
private:
    bool web_idle_ = false;
    struct WebFormOut;
    bool webFormParams(uint8_t op, uint8_t n, const char* page, const char* sec, const char* key, const char* val);
    void webFormRun(WebFormOut& o);
    void webFormEnd();
    bool fileEof() const;
    uint32_t fileSize() const;
    uint32_t fileTell() const;
    void packFilinfo(const FILINFO& fno, uint8_t* dst) const;
    void streamNext();      // load the next record of the active stream (dir / config)
    void streamStop();
    void cmdOpen();
    void cmdSeek();
    void cmdGetFree();
    void cmdGetCwd();
    void cmdChdir();
    void cmdStat();
    void cmdReaddir(bool txt);
    void freeSorted();
    void cmdFddMount();
    void cmdRtcGet(bool date);
    void cmdRtcSet(bool date);
    void refreshRtc();
    void cmdRev();
    void cmdRevd();
    void cmdListVol();
    void cmdGetConfig();
    void cmdInfo();
    void cmdSetConfig();
    FRESULT setConfigKey(const char* sec, const char* key, const char* val, const char* fileval);
    void cmdWifiSet();
    void cmdWifiScan();
    void cmdIni();
    void cmdForm();
    void cmdFormDir(uint8_t n, const char* path, const char* accept, const char* anchor);   // the file picker
    FRESULT pickScan(const char* dir, uint8_t accept, pick::Window& w);
    char* iniText();                   // the loaded ini or the draft of it, nullptr + status on failure
    void iniFree(char* t) { if (t != draft_) free(t); }
    static void iniQuote(char* out, const char* v);
    FRESULT applyConfig(const char* sec, const char* key, const char* val);
    void cmdIniCheck();
    // ini_move.hpp: op 1 swaps the lines of keys a and b of sec, op 2 renames a to b in place (val: a new value, or "")
    FRESULT moveConfig(const char* sec, uint8_t op, const char* a, const char* b, const char* val);
    bool formMove(const form::Plan& p);
    // Settings' unsaved changes (unicard_draft.cpp)
    void cmdDraft();                   // FORM ops SAVE and DISCARD
    void draftBegin() { draft_keep_ = draft_; }
    FRESULT draftEnd(FRESULT r);
    FRESULT draftKey(const char* sec, const char* key, const char* fileval);
    FRESULT draftMove(const char* sec, uint8_t op, const char* a, const char* b, const char* fileval);
    FRESULT draftPut(FRESULT r, char* text, size_t len);
    void draftSettle();
    FRESULT draftSave();
    uint16_t draftPages() const;       // the pages with a star: the text's and Config's
    void draftConfig(const char* key, form::Plan& p);   // the Config page's rows
    void configState();                // ... and what they show
    FRESULT draftLoad(bool previous);
    const char* draftPath() const;     // the file the next Save writes
    void updateState();                // the page "Update" (unicard_update.cpp): what it shows,
    void updateSet(const char* key, const char* val, form::Plan& p);   // ... its rows, and its end
    void updateDrop();
    void receiveState();               // the page "Receive" (unicard_receive.cpp)
    void receiveSet(const char* key, const char* val, form::Plan& p);
    void draftScramble();              // unicard_wifi.cpp
    void draftDrop(bool reset);
    bool draftLevel(MZDevice* d, uint8_t ctrl);
    void draftWifiSet(const char* ssid, const char* pass);   // these three: unicard_wifi.cpp
    void draftWifiSaved(const char* ini);
    void draftWifiRevert();
    // the scrambled WiFi password (unicard_wifi.cpp, wifi_secret.hpp)
    FRESULT storeWifiPassword(const char* pass);
    void convertWifiPassword();
    void cmdCopy();
    FRESULT writeBuffer(const char* path, const uint8_t* data, uint32_t len);
    int mountsText(char* b, int size);
    void mountEmbedded(const std::string& path, bool& handled);
    uint8_t packedByte();
    // cloud:/ paths run on core 0 (WiFi/HTTP); status bit 6 = in progress
    static bool isCloudPath(const char* p);
    void startCloudDir(const char* path);
    void startCloudFile(const char* path);
    static uint8_t* allocCloudBuf(uint32_t* cap);
    bool allocCloudTarget();           // heap, else a COW pool loan -> file_sink_
    void releaseCloudBuf();            // frees the heap buffer / returns the loan
    FRESULT writeCloudBuf(const char* path, uint32_t len);
    void finishAsync();
    static void cloudSinkAdd(void* ctx, const char* name, size_t len, bool is_dir, uint32_t size);
    static void cloudDone(void* ctx, int result, const char* msg);

    // --- state
    uint8_t cmd_ = uc::cmdRESET;
    Phase phase_ = Phase::DONE;
    bool cnv_ = false;                 // SharpASCII translation on
    FRESULT ff_res_ = FR_OK;
    uint8_t sts_pos_ = 0;              // 0..3, 4 = parked (reads 0x00)
    bool sts_err_ = false;
    uint8_t err_code_ = 0;
    uint16_t sts_note_ = 0;            // status bytes 2 and 3 of a change, save or discard: draftPages()

    const char* fmt_ = "";             // remaining parameter format ('B' byte, 'S' string)
    uint8_t buf_[PARAM_BUFFER_SIZE];   // parameter input / command output
    uint8_t* bufp_ = buf_;
    uint16_t buf_count_ = 0;           // input: free bytes; output: bytes left
    bool out_txt_ = false;

    Stream stream_ = Stream::NONE;
    uint8_t rec_[REC_BUFFER_SIZE];
    uint8_t rec_pos_ = 0;
    uint8_t rec_count_ = 0;
    DIR dir_{};
    FILINFO fno_{};                    // member: FF_MAX_LFN makes it too big for the core-1 stack
    uint16_t cfg_idx_ = 0;
    uint8_t scan_i_ = 0;      // WIFISCAN stream position
    bool restart_armed_ = false;  // RESTART answered: restart once its status is read
    // INI (0x9F) stream: mode, position, the type (mode 1) and the rows
    // parsed from the loaded ini (modes 2 and 3; freed when it ends)
    struct IniRow { std::string a, b; uint8_t flags; };
    uint8_t ini_mode_ = 0;
    uint16_t ini_i_ = 0;
    std::string ini_type_;
    std::vector<IniRow> ini_rows_;
    // FORM (0xB2) stream: the records of one page list / page (freed when it ends)
    std::vector<uint8_t> form_recs_;
    uint8_t form_rec_size_ = 0;
    uint16_t form_i_ = 0;
    static void formSink(const form::Field& f, void* user);
    // INICHECK (0xB3) stream: the problem list (ini_check.hpp), heap, freed
    // when the stream ends
    IniCheckRecord* chk_ = nullptr;
    uint8_t chk_n_ = 0, chk_i_ = 0;
    bool dir_dotdot_pending_ = false;
    // SETSORT extension (explorer listings): sort directories first, names
    // case-insensitively, optionally keep only launchable files. Records are
    // collected into a temporary heap array for the scan; freed when the
    // stream ends. Falls back to the unsorted stream when the heap is short.
    struct SortRec { uint32_t size; uint8_t attrib; char name[32]; };
    static constexpr uint16_t SORT_MAX = 256; // cloud listings only (local streams)
    uint8_t sort_flags_ = 0;
    SortRec* sorted_ = nullptr;
    uint16_t sorted_n_ = 0, sorted_i_ = 0;
    std::string cfg_section_;

    FIL fil_{};
    bool file_open_ = false;
    uint8_t file_mode_ = 0;
    const uint8_t* mem_ = nullptr;     // embedded pseudo-file (@menu etc.)
    uint32_t mem_packed_ = 0;          // non-zero: mem_ is that many packed bytes (#73)
    inflate_t inf_;                    // the unpacker of the one open packed image
    uint8_t* const* mem_seg_ = nullptr; // non-null: mem_ is CLOUD_SEG_SIZE pieces (a pool loan)
    uint32_t mem_size_ = 0, mem_pos_ = 0;
    uint16_t served_sum_ = 0;          // 16-bit sum of file bytes served since OPEN (SERVEDSUM)

    enum class AsyncKind : uint8_t { NONE, DIR, FILE, NET, SCAN };
    // MZPico NET extension (unicard_net.hpp): rooms and lockstep input vectors
    UnicardNet net_;
    void netExec();
    void netFinish(int r, int len);
    uint8_t net_out_[64];
    AsyncKind async_kind_ = AsyncKind::NONE;
    volatile bool async_done_ = false;
    volatile int async_result_ = 0;
    uint8_t* cloud_buf_ = nullptr;     // download target, allocated per transfer
    static constexpr uint32_t CLOUD_FILE_MAX = 0xBE00 + 128 + 256;
    // A tight heap (a mode=cow RAM disk keeps ~80 KB) gets a smaller
    // download buffer instead of none: the largest block that still leaves
    // CLOUD_HEAP_RESERVE free for lwIP's receive pbufs (MEM_LIBC_MALLOC)
    static constexpr uint32_t CLOUD_FILE_MIN = 4 * 1024;
    static constexpr uint32_t CLOUD_HEAP_RESERVE = 4 * 1024;
    static constexpr uint32_t CLOUD_ALLOC_STEP = 1024;
    CloudDirSink dir_sink_{};
    CloudFileSink file_sink_{};
    // A CLOUD_FILE_MAX download in the heap's largest block topped up with
    // lent COW pool slots: when the heap cannot give the full size (the
    // pool is what consumed it)
    static constexpr uint32_t CLOUD_LOAN_SEGS = (CLOUD_FILE_MAX + CLOUD_SEG_SIZE - 1) / CLOUD_SEG_SIZE;
    // Segmented target: loan_seg_[0..heap_segs_) are 1 KB pieces of the
    // heap buffer, the next loan_n_ entries lent pool slots
    uint8_t* loan_seg_[CLOUD_LOAN_SEGS] = {};
    uint8_t loan_n_ = 0;
    uint8_t heap_segs_ = 0;
    bool segmented_ = false;
    bool abandoned_ = false;           // a reset ended the session of the async transfer
    std::string copy_dst_;             // COPY from cloud: written when the download lands

    // The draft: open while Settings runs; the text only while it differs
    // from the file (nullptr = the file is what counts)
    bool draft_open_ = false;
    // Whose the open draft is (docs/design/web-interface.md, "One editor at a
    // time"): Setup on the MZ-800 (FORM PAGES ... DISCARD 1) or a browser
    // (webSetupOpen ... webSetupClose). With WEB, what the Z80 sends to change
    // the configuration answers errWEB; with MZ, the browser is told so.
    enum class DraftOwner : uint8_t { NONE = 0, MZ = 1, WEB = 2 };
    DraftOwner draft_owner_ = DraftOwner::NONE;
    uint8_t web_seq_ = 0;               // the web password's record as last stored, for the snapshot
    char web_rec_[55] = {0};
    char* draft_ = nullptr;
    uint16_t draft_pages_ = 0;         // the pages it changes (form::changed_pages); 0 exactly when draft_ is nullptr
    uint8_t place_ = 0;                // the next Save writes to this volume (cfgpage::Place); 0 = to the file in use
    bool loaded_ = false;              // the draft came from "Load ... settings": it waits for a restart
    bool restart_due_ = false;         // such settings were saved, the card runs the old ones until it restarts
    char* draft_keep_ = nullptr;       // during a change: the text to go back to if it fails
    // the sound levels before Settings changed them
    struct Level { MZDevice* dev; uint8_t ctrl, value; };
    static constexpr uint8_t DRAFT_LEVELS = 12;
    Level levels_[DRAFT_LEVELS] = {};
    uint8_t levels_n_ = 0;
    bool wifi_tried_ = false;          // the card joined an unsaved network ...
    bool wifi_old_unreadable_ = false; // ... and the saved password was unreadable before

    uint8_t rtc_day_ = 1, rtc_month_ = 1, rtc_year_ = 0, rtc_h_ = 0, rtc_m_ = 0, rtc_s_ = 0;
};
