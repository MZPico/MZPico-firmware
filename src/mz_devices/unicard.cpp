// Unicard-compatible repository device. See unicard.hpp for references.
//
// Transaction model (unimgr.c): a command byte on 0x50 starts a command and
// cancels any previous one (STSR only rewinds the status pointer). Commands
// with parameters wait for them on 0x51 (BUSY), strings end at any byte
// < 0x20, and execute when the last parameter lands. Output is read from
// 0x51 (CMD_OUTPUT). With a directory open, 0x51 streams records; with a
// file open, 0x51 is getc/putc. The 4-byte status on 0x50 is re-armed by
// every data-port access or command write and parks after the 4th byte.
#include "unicard.hpp"
#include "device.hpp"
#include "file.hpp"
#include "config.hpp"
#include "cloud_fs.hpp"
#include "card_info.hpp"
#include "ini_catalog.hpp"
#include "setup_page_drives.hpp"
#include "setup_page_config.hpp"
#include "setup_page_update.hpp"
#include "setup_page_receive.hpp"
#include "receive.hpp"
#include "heap_diag.h"
#include "fw_fetch.hpp"
#include "fw_update.hpp"
#include "ini_check.hpp"
#include "ini_edit.hpp"
#include "ini_move.hpp"
#include "ff_full.hpp"
#include "wifi_secret.hpp"
#include <ctype.h>
#ifdef USE_PICO_W
#include "cow_disk.hpp"
#endif
#include "embedded_mzf.hpp"
#ifdef MZPICO_WEB_JOBS
#include "web_job.hpp"
#include "web_snap.hpp"
#endif
#include "sharpmz_ascii.h"
#include <cstring>
#include <cstdint>
#include <strings.h>
#include <cstdio>
#include <cstdlib>
#include "tz.h"
#include "clock.hpp"
#ifndef UNICARD_HOST_SIM
#include "hardware/rtc.h"
#include "pico/util/datetime.h"
#include <malloc.h>
#endif

#ifndef MZPICO_VERSION
#define MZPICO_VERSION ""
#endif

REGISTER_MZ_DEVICE(UnicardDevice)

#ifdef UNICARD_TRACE
// Diagnostic protocol trace: every port access is appended to sd:/unicard.log
// as "<kind> <A15-A8> <byte>": C=command write, W=data write, R=data read,
// S=status read; the high address byte is the Z80's A (OUT (n),A / IN A,(n))
// or B (INIR/OTIR), so a genuine OUT (n),A entry always has hi == byte and a
// bus-level phantom capture shows up as one that does not. The ring is
// flushed whenever it fills (from any handler, under EXWAIT) and at Z80
// reset, so nothing is dropped; each flush costs one SD append.
static constexpr uint16_t TRACE_N = 1024;
static uint32_t g_trace[TRACE_N];
static uint16_t g_trace_pos = 0;
static bool g_trace_started = false;
static FIL g_trace_fil;
static char g_trace_line[64 * 8 + 8];
static void trace_flush(void) {
    if (g_trace_pos == 0) return;
    BYTE mode = g_trace_started ? (FA_WRITE | FA_OPEN_APPEND) : (FA_WRITE | FA_CREATE_ALWAYS);
    if (f_open(&g_trace_fil, "sd:/unicard.log", mode) != FR_OK) { g_trace_pos = 0; return; }
    g_trace_started = true;
    for (uint16_t i = 0; i < g_trace_pos; i += 64) {
        int n = 0;
        uint16_t end = static_cast<uint16_t>(i + 64 < g_trace_pos ? i + 64 : g_trace_pos);
        for (uint16_t k = i; k < end; k++) {
            uint32_t e = g_trace[k];
            n += snprintf(g_trace_line + n, sizeof(g_trace_line) - n, "%c %02X %02X\n",
                          static_cast<char>(e >> 16), (e >> 8) & 0xff, e & 0xff);
        }
        UINT bw;
        f_write(&g_trace_fil, g_trace_line, n, &bw);
    }
    f_close(&g_trace_fil);
    g_trace_pos = 0;
}
static inline void trace(char kind, uint8_t hi, uint8_t v) {
    g_trace[g_trace_pos++] = (static_cast<uint32_t>(kind) << 16) | (hi << 8) | v;
    if (g_trace_pos >= TRACE_N) trace_flush();
}
#define TRACE(k, hi, v) trace(k, hi, v)
#else
#define TRACE(k, hi, v) do {} while (0)
#endif

// The card's one Unicard device, for the snapshot after a Z80 reset (the
// drives have gone back to the ini's images by then)
static UnicardDevice* g_snapshot_of = nullptr;
// The device whose IDLE a job runs in: its draft, its ini (with two Unicard
// sections it is the one the polling program talks to)
static UnicardDevice* g_idle_dev = nullptr;
UnicardDevice* UnicardDevice::theCard() { return g_idle_dev; }

UnicardDevice::UnicardDevice() {
#ifdef MZPICO_WEB_JOBS
    g_snapshot_of = this;
    MZDeviceManager::afterSoftReset = [] { if (g_snapshot_of) g_snapshot_of->publishSnapshot(); };
#endif
    readMappings[0].fn = UnicardDevice::readStatus;
    readMappings[1].fn = UnicardDevice::readData;
    writeMappings[0].fn = UnicardDevice::writeCmd;
    writeMappings[1].fn = UnicardDevice::writeData;
    auto readPorts = getReadPorts();
    auto writePorts = getWritePorts();
    initializePortMappings(readPorts, writePorts);
}

UnicardDevice::~UnicardDevice() {
    closeFile();
    closeDir();
    free(draft_);
}

std::vector<uint8_t> UnicardDevice::getReadPorts() const {
    return {UNICARD_DEFAULT_BASE_PORT, static_cast<uint8_t>(UNICARD_DEFAULT_BASE_PORT + 1)};
}

std::vector<uint8_t> UnicardDevice::getWritePorts() const {
    return {UNICARD_DEFAULT_BASE_PORT, static_cast<uint8_t>(UNICARD_DEFAULT_BASE_PORT + 1)};
}

int UnicardDevice::init() {
    return 0;
}

int UnicardDevice::readConfig(dictionary*) {
    // CWD starts at the first mounted volume (sd:, else flash:), so Unicard
    // software that uses "/" sees the SD root as it would on a real card
    if (device_count) {
        char vol[MAX_DEV_NAME_LENGTH + 2];
        snprintf(vol, sizeof(vol), "%s:", devices[0].name);
        f_chdrive(vol);
    }
    return 0;   // the RTC starts at its first use (clock_ensure)
}

int UnicardDevice::flush() {
    if (file_open_) f_sync(&fil_);
    return 0;
}

// Z80 reset = cmdRESET: the Unicard closes everything and forgets the
// session (its manager re-selects the charset it wants)
void UnicardDevice::softReset() {
    // Settings' unsaved changes go first (unicard_draft.cpp: no storage work)
    draftDrop(true);
    draft_open_ = false;
    draft_owner_ = DraftOwner::NONE;
#ifdef MZPICO_WEB_JOBS
    wj::core1_reset();          // a web job ends with the session
#endif
    updateDrop();
    // An in-flight cloud transfer still owns its buffers on core 0: keep
    // it (the fresh session sees "busy" until it completes)
    net_.reset();
    if (phase_ == Phase::ASYNC && async_kind_ == AsyncKind::NET) { phase_ = Phase::DONE; async_kind_ = AsyncKind::NONE; }
    if (phase_ == Phase::ASYNC && !abandoned_) {
        // A cloud listing/download of the ended session: discarded when it
        // lands (finishAsync). Its pool loan goes to the RAM disk, which
        // takes it back itself - the next program may never touch us
        abandoned_ = true;
        copy_dst_.clear();
#ifdef USE_PICO_W
        if (loan_n_ && cow_abandon_loan(loan_seg_ + heap_segs_, loan_n_, &async_done_)) loan_n_ = 0;
#endif
    }
    if (phase_ != Phase::ASYNC) {
        closeFile();
        closeDir();
    }
    cnv_ = false;
    sort_flags_ = 0;
    cmd_ = uc::cmdRESET;
    if (phase_ != Phase::ASYNC) phase_ = Phase::DONE;
    sts_pos_ = 0;
#ifdef UNICARD_TRACE
    trace_flush(); // Z80 reset: flush whatever is pending
#endif
    ff_res_ = FR_OK;
    setOk();
    if (device_count) {
        char vol[MAX_DEV_NAME_LENGTH + 4];
        snprintf(vol, sizeof(vol), "%s:/", devices[0].name);
        f_chdrive(vol);
        f_chdir(vol);
    }
}

// -------------------- helpers --------------------

void UnicardDevice::closeFile() {
    if (file_open_) { f_close(&fil_); file_open_ = false; }
    releaseCloudBuf();
    mem_ = nullptr; mem_size_ = mem_pos_ = mem_packed_ = 0;
    file_mode_ = 0;
}

// The MOUNTS text; returns its length (below n)
#ifdef MZPICO_WEB_JOBS
void UnicardDevice::webJobSlice(bool idle) {
    g_idle_dev = this;
    web_idle_ = idle;
    wj::core1_idle();
    web_idle_ = false;
}
#endif

int UnicardDevice::mountsText(char* b, int size) {
    int n = 0;
    if (fdc) for (uint8_t d = 0; d < 4 && n < size; d++)
        n += snprintf(b + n, size - n, "%d:%s\r", d + 1, fdc->currentImage(d).c_str());
    if (qd && n < size) n += snprintf(b + n, size - n, "Q:%s\r", qd->currentImage().c_str());
    if (n >= size) n = size - 1;
    return n;
}

void UnicardDevice::publishSnapshot() {
#ifdef MZPICO_WEB_JOBS
    static snap::State st;      // no local: 257 bytes on the 4 KB stack
    memset(&st, 0, sizeof(st));
    const int n = mountsText(st.mounts, sizeof(st.mounts));
    // cut short: back to the last whole line (not into a UTF-8 character)
    if (n >= static_cast<int>(sizeof(st.mounts)) - 1) {
        char* cr = strrchr(st.mounts, '\r');
        if (cr) cr[1] = 0; else st.mounts[0] = 0;
    }
    st.draft_open = draft_open_ ? 1 : 0;
    st.draft_owner = static_cast<uint8_t>(draft_owner_);
    st.web_seq = web_seq_;
    memcpy(st.web_rec, web_rec_, sizeof(st.web_rec));
    snap::publish(st);
#endif
}

void UnicardDevice::closeDir() {
    if (stream_ == Stream::DIR_BIN || stream_ == Stream::DIR_TXT) f_closedir(&dir_);
    freeSorted();
    streamStop();
}

void UnicardDevice::freeSorted() {
    free(sorted_);
    sorted_ = nullptr;
    sorted_n_ = sorted_i_ = 0;
}

void UnicardDevice::streamStop() {
    stream_ = Stream::NONE;
    rec_pos_ = rec_count_ = 0;
    if (!ini_rows_.empty()) std::vector<IniRow>().swap(ini_rows_);   // give the heap back
    if (!form_recs_.empty()) std::vector<uint8_t>().swap(form_recs_);
    if (chk_) { free(chk_); chk_ = nullptr; chk_n_ = chk_i_ = 0; }
}

bool UnicardDevice::fileEof() const {
    if (mem_) return mem_pos_ >= mem_size_;
    if (file_open_) return f_eof(&fil_) != 0;
    return false;
}

uint32_t UnicardDevice::fileSize() const {
    if (mem_) return mem_size_;
    if (file_open_) return f_size(&fil_);
    return 0;
}

uint32_t UnicardDevice::fileTell() const {
    if (mem_) return mem_pos_;
    if (file_open_) return f_tell(&fil_);
    return 0;
}

static void put_u32(uint8_t* p, uint32_t v) {
    p[0] = v & 0xff; p[1] = (v >> 8) & 0xff; p[2] = (v >> 16) & 0xff; p[3] = (v >> 24) & 0xff;
}

// FILINFO record: fsize(4) fdate(2) ftime(2) fattrib(1) fname[13] lfn_len(1) lfname[32]
void UnicardDevice::packFilinfo(const FILINFO& fno, uint8_t* p) const {
    memset(p, 0, FILINFO_RECORD_SIZE);
    put_u32(p, fno.fsize);
    p[4] = fno.fdate & 0xff; p[5] = fno.fdate >> 8;
    p[6] = fno.ftime & 0xff; p[7] = fno.ftime >> 8;
    p[8] = fno.fattrib;
#if FF_USE_LFN
    const char* sfn = fno.altname[0] ? fno.altname : fno.fname;
#else
    const char* sfn = fno.fname;
#endif
    strncpy(reinterpret_cast<char*>(p + 9), sfn, 12);
    size_t ln = strlen(fno.fname);
    if (ln > UC_MAX_LFN - 1) ln = UC_MAX_LFN - 1;
    p[22] = static_cast<uint8_t>(ln);
    memcpy(p + 23, fno.fname, ln);
}

void UnicardDevice::setOutput(const uint8_t* p, uint16_t n, bool txt) {
    if (p != buf_) memcpy(buf_, p, n);
    bufp_ = buf_;
    buf_count_ = n;
    out_txt_ = txt;
    phase_ = Phase::DOUTRQ;
    setOk();
}

// -------------------- parameter input --------------------

void UnicardDevice::beginParams(const char* fmt) {
    fmt_ = fmt;
    bufp_ = buf_;
    buf_count_ = PARAM_BUFFER_SIZE;
    for (const char* f = fmt; *f; ++f)
        if (*f == 'S') buf_count_--; // room for each string terminator
    phase_ = Phase::PARAMRQ;
    setOk();
}

void UnicardDevice::onParamByte(uint8_t data) {
    if (*fmt_ == 'B') {
        *bufp_++ = data;
        buf_count_--;
        fmt_++;
    } else {
        if (cnv_) data = sharpmz_cnv_from(data);
        if (data >= 0x20) {
            *bufp_++ = data;
            buf_count_--;
        } else {
            *bufp_++ = 0;
            fmt_++;
        }
    }
    if (buf_count_ == 0) { // overflow: command dropped
        setError(uc::errOVERFLOW);
        return;
    }
    if (*fmt_ != 0) { setOk(); return; }
    onParamsComplete();
}

void UnicardDevice::onParamsComplete() {
    phase_ = Phase::DONE;
    // Setup is open in a browser: the configuration is its to change. The
    // Z80's Setup, the explorer's "add to boot menu" and the sound levels get
    // told so; reading (GETCONFIG, INI, INICHECK) is free. A mount from the
    // explorer (FDDMOUNT) is refused too: the browser's Drives page mounts
    // what its draft says, and dropping that draft puts the drives back to
    // the file's - under a disk the explorer had just put in.
    if (draft_owner_ == DraftOwner::WEB &&
        (cmd_ == uc::cmdX_SETCONFIG || cmd_ == uc::cmdX_WIFISET || cmd_ == uc::cmdX_AUDIOSET || cmd_ == uc::cmdX_FORM ||
         cmd_ == uc::cmdFDDMOUNT)) {
        setError(uc::errWEB);
        return;
    }
    switch (cmd_) {
    case uc::cmdCHDIR:    cmdChdir(); break;
    case uc::cmdREADDIR:  cmdReaddir(false); break;
    case uc::cmdFILELIST: cmdReaddir(true); break;
    case uc::cmdOPEN:     cmdOpen(); break;
    case uc::cmdFDDMOUNT: cmdFddMount(); publishSnapshot(); break;
    case uc::cmdSTAT:     cmdStat(); break;
    case uc::cmdSEEK:     cmdSeek(); break;
    case uc::cmdMKDIR:    ffDone(f_mkdir(reinterpret_cast<char*>(buf_))); break;
    case uc::cmdUNLINK:   ffDone(f_unlink(reinterpret_cast<char*>(buf_))); break;
    case uc::cmdRENAME: {
        const char* oldp = reinterpret_cast<char*>(buf_);
        const char* newp = oldp + strlen(oldp) + 1;
        ffDone(f_rename(oldp, newp));
        break;
    }
    case uc::cmdCHMOD:
    case uc::cmdUTIME:
        setError(uc::errNOT_IMPLEMENTED); // FF_USE_CHMOD is 0 in this firmware
        break;
    case uc::cmdRTCSETD:  cmdRtcSet(true); break;
    case uc::cmdRTCSETT:  cmdRtcSet(false); break;
    case uc::cmdX_GETCONFIG: cmdGetConfig(); break;
    case uc::cmdX_SETSORT:   sort_flags_ = buf_[0]; setOk(); break;
    case uc::cmdX_SETCONFIG: cmdSetConfig(); break;
    case uc::cmdX_WIFISET:   cmdWifiSet(); break;
    case uc::cmdX_AUDIOSET: {
        // AUDIOSET section ctrl value (MZPico extension): a sound device's
        // level at run time, for the Settings Sound page preview (saving is
        // a separate SETCONFIG). ctrl 0 = volume, 1.. = the device's pans.
        const char* sec = reinterpret_cast<char*>(buf_);
        const uint8_t* p = buf_ + strlen(sec) + 1;
        MZDevice* d = MZDeviceManager::findRunning(sec);
        if (!d) { setError(uc::errNO_FILE); break; }
        if (!draftLevel(d, p[0])) { setError(uc::errBUSY); break; }
        if (d->setAudioLevel(p[0], p[1]) != 0) { setError(uc::errBAD_PARAM); break; }
        setOk();
        break;
    }
    case uc::cmdX_INI:       cmdIni(); break;
    case uc::cmdX_FORM:
        if (buf_[0] == form::OP_SAVE || buf_[0] == form::OP_DISCARD) cmdDraft(); else cmdForm();
        break;
    case uc::cmdX_COPY:      cmdCopy(); break;
    default:
        if (UnicardNet::isCmd(cmd_)) { netExec(); break; }
        setError(uc::errNOT_IMPLEMENTED);
    }
}

// -------------------- commands --------------------

void UnicardDevice::doCommand(uint8_t cmd) {
    if (cmd == uc::cmdSTSR) return; // rewinds the status pointer only (done by caller)
    if (phase_ == Phase::ASYNC) {   // core 0 owns the buffers until it completes
        sts_err_ = true; err_code_ = uc::errBUSY;
        return;
    }
    fwup::Fetch::reap();
    rx::tidy();                     // likewise an ended Receive's 16 KB, once core 0 let go of them (receive.cpp)
    cmd_ = cmd;
    restart_armed_ = false;           // a new command cancels an unread RESTART
    sts_note_ = 0;
    sts_err_ = true; err_code_ = uc::errNONE;
    phase_ = Phase::DONE;

    switch (cmd) {
    case uc::cmdRESET:
        // Setup's unsaved changes: the drives too (at a Z80 reset, which this
        // imitates, they do that themselves)
        if (draft_open_) draftDrop(false);
        softReset();
        publishSnapshot();          // the owner is nobody now: no IDLE need follow (another program's RESET)
        break;
    case uc::cmdASCII:   cnv_ = false; setOk(); break;
    case uc::cmdSHASCII: cnv_ = true;  setOk(); break;
    case uc::cmdSTORNO:  setOk(); break; // cancels parameter input / output, keeps files open
    case uc::cmdREV:     cmdRev(); break;
    case uc::cmdREVD:    cmdRevd(); break;
    case uc::cmdFDDMOUNT: beginParams("BS"); break;
    case uc::cmdINTCALLER: { uint8_t z = 0; setOutput(&z, 1, false); break; }
    case uc::cmdGETFREE: cmdGetFree(); break;
    case uc::cmdCHDIR:   beginParams("S"); break;
    case uc::cmdGETCWD:  cmdGetCwd(); break;
    case uc::cmdSTAT:    beginParams("S"); break;
    case uc::cmdUNLINK:  beginParams("S"); break;
    case uc::cmdCHMOD:   beginParams("BBS"); break;
    case uc::cmdUTIME:   beginParams("BBBBBBS"); break;
    case uc::cmdRENAME:  beginParams("SS"); break;
    case uc::cmdMKDIR:   beginParams("S"); break;
    case uc::cmdREADDIR:
    case uc::cmdFILELIST:
        closeFile();
        closeDir();
        beginParams("S");
        break;
    case uc::cmdNEXT:
        if (stream_ == Stream::NONE) { setError(uc::errBAD_PARAM); break; }
        streamNext();
        break;
    case uc::cmdOPEN:
        closeFile();
        closeDir();
        beginParams("BS");
        break;
    case uc::cmdSEEK:    beginParams("BBBBB"); break;
    case uc::cmdTRUNC:
        if (!file_open_) { setError(uc::errNO_FILE); break; }
        ffDone(f_truncate(&fil_));
        break;
    case uc::cmdSYNC:
        if (!file_open_) { setError(uc::errNO_FILE); break; }
        ffDone(f_sync(&fil_));
        break;
    case uc::cmdCLOSE:
        closeFile();
        closeDir();
        setOk();
        break;
    case uc::cmdTELL: {
        if (!fileOpen()) { setError(uc::errNO_FILE); break; }
        uint8_t o[4]; put_u32(o, fileTell()); setOutput(o, 4, false);
        break;
    }
    case uc::cmdSIZE: {
        if (!fileOpen()) { setError(uc::errNO_FILE); break; }
        uint8_t o[4]; put_u32(o, fileSize()); setOutput(o, 4, false);
        break;
    }
    case uc::cmdRTCSETD: beginParams("BBB"); break;
    case uc::cmdRTCSETT: beginParams("BBB"); break;
    case uc::cmdRTCGETD: cmdRtcGet(true); break;
    case uc::cmdRTCGETT: cmdRtcGet(false); break;
    // MZPico extensions
    case uc::cmdX_LISTVOL:    cmdListVol(); break;
    case uc::cmdX_GETCONFIG:  beginParams("S"); break;
    case uc::cmdX_WIFISTATUS: {
        // state, then the IPv4 address (4 bytes, zero when not connected);
        // clients that read only the state byte are unaffected
        // then the configured SSID, NUL-terminated (for the WiFi dialog)
        // then a flags byte: bit 0 = the stored password cannot be read by
        // this card (wifi_secret.hpp), the WiFi page asks for it again
        uint8_t s[5 + CLOUD_SSID_MAX + 1 + 1];
        s[0] = static_cast<uint8_t>(cloud_wifi_state());
        cloud_wifi_ip(s + 1);
        cloud_wifi_ssid(reinterpret_cast<char*>(s + 5), CLOUD_SSID_MAX + 1);
        uint16_t sn = static_cast<uint16_t>(5 + strlen(reinterpret_cast<char*>(s + 5)) + 1);
#ifdef MZPICO_WIFI_SECRET
        s[sn++] = wifi_secret::unreadable() ? 1 : 0;
#endif
        setOutput(s, sn, false);
        break;
    }
    case uc::cmdX_CLOUDMAX: {
        // Largest cloud file that can be loaded right now, in bytes (u32
        // LE; 0 = none / no WiFi): the download allocation, probed and freed
        uint8_t o[4] = {0, 0, 0, 0};
#ifdef USE_PICO_W
        uint32_t cap = 0;
        if (!cloud_buf_ && !loan_n_ && phase_ != Phase::ASYNC &&
            cloud_wifi_state() == CloudWifiState::CONNECTED) {
            uint8_t* b = allocCloudBuf(&cap);
            if (b) free(b); else cap = 0;
            // topped up with lendable pool slots, as allocCloudTarget() does
            if (cap < CLOUD_FILE_MAX) {
                const uint32_t hs = cap >> CLOUD_SEG_SHIFT;
                if (hs + cow_lendable() >= CLOUD_LOAN_SEGS) cap = CLOUD_FILE_MAX;
            }
        }
        put_u32(o, cap);
#endif
        setOutput(o, sizeof(o), false);
        break;
    }
    case uc::cmdX_INFO:       cmdInfo(); break;
    case uc::cmdX_WIFISCAN:   cmdWifiScan(); break;
    case uc::cmdX_RESTART:                     // see card_info.hpp
        // Setup is open in a browser: a restart from the MZ-800 would throw
        // its unsaved changes away without a word (the MZ-800's Setup, which
        // is refused, still offers "Restart the card")
        if (draft_owner_ == DraftOwner::WEB) { setError(uc::errWEB); break; }
        // The restart (flush, reboot) starts only once the Z80 has read the
        // whole status of this command (status read, sts_pos_ reaching 4):
        // started at once, the flush stops core 1 serving, and the Z80's
        // status read meets a floating bus ("Error 178/178")
        closeFile();
        closeDir();
        ff_res_ = FR_OK;
        setOk();
        restart_armed_ = true;
        break;
    case uc::cmdX_INI:        beginParams("BS"); break;
    case uc::cmdX_INICHECK:   cmdIniCheck(); break;
    case uc::cmdX_CARDINFO: {                  // see card_info.hpp
        uint8_t o[CARD_INFO_SIZE];
        card_info(o);
        setOutput(o, sizeof(o), false);
        break;
    }
    // Sum of every data byte served from the open file since OPEN: lets a
    // loader verify what the Z80 actually received against what was sent
    case uc::cmdX_SERVEDSUM:  { uint8_t s[2] = {static_cast<uint8_t>(served_sum_), static_cast<uint8_t>(served_sum_ >> 8)}; setOutput(s, 2, false); break; }
    // Current session mounts as text: "1:<path>\r2:\r3:\r4:\rQ:<path>\r"
    // (empty path = drive empty; absent device = line omitted)
    case uc::cmdX_MOUNTS: {
        const int n = mountsText(reinterpret_cast<char*>(buf_), PARAM_BUFFER_SIZE);
        setOutput(buf_, static_cast<uint16_t>(n), false);
        break;
    }
    // "Anything to do?" - sent by the menu, the explorer and Setup while they
    // wait for a key. The one place core 1 works for a web request: one slice
    // of the job that waits (web_job.hpp), under this command's EXWAIT. The
    // Z80 asked and waits for the answer; nothing is done behind its back,
    // and no other client of these ports gets this work inside its commands.
    // Output: the WiFi state (as the first byte of WIFISTATUS), then a flags
    // byte (0 for now: a program to start will be said here).
    case uc::cmdX_IDLE: {
#ifdef MZPICO_WEB_JOBS
        webJobSlice(true);          // a job may run device code that sets this command's status:
        publishSnapshot();          // setOutput below makes it IDLE's own again
#endif
        uint8_t s[2];
        s[0] = static_cast<uint8_t>(cloud_wifi_state());
        s[1] = 0;
        setOutput(s, 2, false);
        break;
    }
    case uc::cmdX_SETSORT:    beginParams("B"); break;
    case uc::cmdX_SETCONFIG:  beginParams("SSS"); break;
    case uc::cmdX_WIFISET:    beginParams("SS"); break;
    case uc::cmdX_AUDIOSET:   beginParams("SBB"); break;
    case uc::cmdX_FORM:       beginParams("BBSSSS"); break;
    case uc::cmdX_COPY:       beginParams("SS"); break;
    default:
        if (UnicardNet::isCmd(cmd)) {
#ifdef USE_PICO_W
            const char* fmt = UnicardNet::paramFormat(cmd);
            if (fmt[0]) beginParams(fmt); else netExec();
#else
            setError(uc::errNOT_IMPLEMENTED);
#endif
            break;
        }
        setError(uc::errNOT_IMPLEMENTED);
    }
}

// -------------------- MZPico NET (multiplayer relay) --------------------

void UnicardDevice::netFinish(int r, int len) {
    phase_ = Phase::DONE;
    async_kind_ = AsyncKind::NONE;
    if (r) { setError(static_cast<uint8_t>(r)); return; }
    if (len) setOutput(net_out_, static_cast<uint16_t>(len), false);
    else setOk();
}

void UnicardDevice::netExec() {
    int len = 0;
    int r = net_.exec(cmd_, buf_, net_out_, &len);
    if (r == -1) {                    // CREATE / JOIN: the relay answers on core 0
        phase_ = Phase::ASYNC;
        async_kind_ = AsyncKind::NET;
        setOk();
        phase_ = Phase::ASYNC;
        return;
    }
    netFinish(r, len);
}

static void version_numbers(uint8_t& major, uint8_t& minor) {
    major = minor = 0;
    const char* v = MZPICO_VERSION;
    if (*v == 'v' || *v == 'V') v++;
    major = static_cast<uint8_t>(strtoul(v, const_cast<char**>(&v), 10));
    if (*v == '.') minor = static_cast<uint8_t>(strtoul(v + 1, nullptr, 10));
}

static uint8_t board_byte(void) {
    uint8_t b = 0;
#ifdef BOARD_DELUXE
    b = 1;
#endif
#ifdef USE_PICO_W
    b |= 0x80;
#endif
    return b;
}

void UnicardDevice::cmdRev() {
    const char* ver = MZPICO_VERSION[0] ? MZPICO_VERSION : "dev";
#ifdef BOARD_DELUXE
    const char* board = "Deluxe";
#else
    const char* board = "Frugal";
#endif
#ifdef USE_PICO_W
    const char* w = " W";
#else
    const char* w = "";
#endif
    int n = snprintf(reinterpret_cast<char*>(buf_), PARAM_BUFFER_SIZE, "MZPico %s %s%s", ver, board, w);
    setOutput(buf_, static_cast<uint16_t>(n + 1), true); // + terminator -> 0x0D on output
}

// uc3 layout {major, minor, subtype, pc_type}; subtype 'M' marks an MZPico,
// pc_type carries the board (bit0) and Pico W (bit7)
void UnicardDevice::cmdRevd() {
    uint8_t o[4];
    version_numbers(o[0], o[1]);
    o[2] = uc::REVD_SUBTYPE_MZPICO;
    o[3] = board_byte();
    setOutput(o, 4, false);
}

void UnicardDevice::cmdInfo() {
    uint8_t o[16] = {0};
    o[0] = 1; // protocol revision of the extensions
    o[1] = board_byte();
#if defined(MZPICO_THIRD_PARTY_16M)
    o[2] = 16;
#else
    o[2] = 2;
#endif
    uint8_t f = 0;
#ifdef BOARD_DELUXE
    f |= 0x02; // sound
#endif
    f |= 0x04; // directory-mounted floppies
#ifdef USE_PICO_W
    f |= 0x01; // wifi/cloud
    f |= ucnet::INFO_FEATURE_NET; // NET vendor commands 0xA0..0xA9 (multiplayer relay)
#endif
    o[3] = f;
#ifndef UNICARD_HOST_SIM
    struct mallinfo mi = mallinfo();
    put_u32(o + 4, static_cast<uint32_t>(mi.fordblks));
#endif
    setOutput(o, sizeof(o), false);
}

void UnicardDevice::cmdListVol() {
    int n = 0;
    for (uint8_t i = 0; i < device_count; i++)
        n += snprintf(reinterpret_cast<char*>(buf_) + n, PARAM_BUFFER_SIZE - n, "%s:\r", devices[i].name);
    setOutput(buf_, static_cast<uint16_t>(n), false); // already 0x0D-separated
    // text conversion applies to volume names too
    out_txt_ = true;
}

void UnicardDevice::cmdGetFree() {
    char cwd[16];
    if (f_getcwd(cwd, sizeof(cwd)) != FR_OK) { ffDone(FR_NOT_ENABLED); return; }
    char* colon = strchr(cwd, ':');
    if (colon) colon[1] = 0;
    DWORD nclst = 0;
    FATFS* fs = nullptr;
    FRESULT r = f_getfree(cwd, &nclst, &fs);
    if (r != FR_OK || !fs) { ffDone(r == FR_OK ? FR_INT_ERR : r); return; }
    uint32_t total = (fs->n_fatent - 2) * fs->csize;
    uint32_t freesect = nclst * fs->csize;
    uint8_t o[8];
    put_u32(o, total);
    put_u32(o + 4, freesect);
    ff_res_ = FR_OK;
    setOutput(o, 8, false);
}

void UnicardDevice::cmdGetCwd() {
    FRESULT r = f_getcwd(reinterpret_cast<char*>(buf_), PARAM_BUFFER_SIZE - 1);
    if (r != FR_OK) { ffDone(r); return; }
    ff_res_ = FR_OK;
    setOutput(buf_, static_cast<uint16_t>(strlen(reinterpret_cast<char*>(buf_)) + 1), true);
}

void UnicardDevice::cmdChdir() {
    const char* path = reinterpret_cast<char*>(buf_);
    // "vol:" or "vol:/..." also switches the current drive so a later
    // relative path or GETFREE refers to that volume
    const char* colon = strchr(path, ':');
    if (colon && colon - path <= MAX_DEV_NAME_LENGTH) {
        char vol[MAX_DEV_NAME_LENGTH + 2];
        size_t n = static_cast<size_t>(colon - path);
        memcpy(vol, path, n); vol[n] = ':'; vol[n + 1] = 0;
        FRESULT r = f_chdrive(vol);
        if (r != FR_OK) { ffDone(r); return; }
        if (colon[1] == 0) { ffDone(f_chdir("/")); return; }
    }
    ffDone(f_chdir(path));
}

void UnicardDevice::cmdStat() {
    FRESULT r = f_stat(reinterpret_cast<char*>(buf_), &fno_);
    if (r != FR_OK) { ffDone(r); return; }
    ff_res_ = FR_OK;
    packFilinfo(fno_, buf_);
    setOutput(buf_, FILINFO_RECORD_SIZE, false);
}

struct UnicardDevice_SortRecCmp { uint32_t size; uint8_t attrib; char name[32]; };

static bool launchable(const char* name) {
    const char* dot = strrchr(name, '.');
    if (!dot) return false;
    return !strcasecmp(dot + 1, "MZF") || !strcasecmp(dot + 1, "M12") ||
           !strcasecmp(dot + 1, "DSK") || !strcasecmp(dot + 1, "MZQ");
}

static int sortrec_compare(const void* a, const void* b) {
    const UnicardDevice_SortRecCmp* x = static_cast<const UnicardDevice_SortRecCmp*>(a);
    const UnicardDevice_SortRecCmp* y = static_cast<const UnicardDevice_SortRecCmp*>(b);
    bool dx = x->attrib & AM_DIR, dy = y->attrib & AM_DIR;
    if (dx != dy) return dx ? -1 : 1;
    if (!strcmp(x->name, "..")) return -1;
    if (!strcmp(y->name, "..")) return 1;
    return strcasecmp(x->name, y->name);
}

void UnicardDevice::cmdReaddir(bool txt) {
    // SETSORT bit1 = launchable-only filter and a synthesized ".." for
    // non-root paths (both cheap, streamed). Sorting is done by the client
    // (SETSORT bit0 is accepted but the ordering is the client's job now) -
    // collecting every record into a firmware heap array cost tens of KB and
    // starved FatFS's per-readdir LFN allocation on the W heap.
    if (isCloudPath(reinterpret_cast<char*>(buf_))) { startCloudDir(reinterpret_cast<char*>(buf_)); return; }
    FRESULT r = f_opendir(&dir_, reinterpret_cast<char*>(buf_));
    if (r != FR_OK) { ffDone(r); return; }
    ff_res_ = FR_OK;
    stream_ = txt ? Stream::DIR_TXT : Stream::DIR_BIN;
    cmd_ = txt ? uc::cmdFILELIST : uc::cmdREADDIR;
    // ".." for a non-root path (path is "vol:...", root = "vol:" or "vol:/")
    const char* pp = strchr(reinterpret_cast<char*>(buf_), ':');
    pp = pp ? pp + 1 : reinterpret_cast<char*>(buf_);
    dir_dotdot_pending_ = !(pp[0] == 0 || (pp[0] == '/' && pp[1] == 0));
    streamNext();
}

// Load the next record of the active stream into rec_; at the end the
// stream closes (READDIR status bit drops)
void UnicardDevice::streamNext() {
    rec_pos_ = 0;
    rec_count_ = 0;
    switch (stream_) {
    case Stream::DIR_BIN:
    case Stream::DIR_TXT: {
        // Synthesize ".." for a non-root path first (FatFS f_readdir does not
        // return it), so the explorer's Back entry is present.
        if (dir_dotdot_pending_) {
            dir_dotdot_pending_ = false;
            if (stream_ == Stream::DIR_BIN) {
                memset(&fno_, 0, sizeof(fno_));
                fno_.fattrib = AM_DIR;
                fno_.fname[0] = fno_.fname[1] = '.';
                packFilinfo(fno_, rec_);
                rec_count_ = FILINFO_RECORD_SIZE;
            } else {
                int n = snprintf(reinterpret_cast<char*>(rec_), sizeof(rec_), "../\r0\r");
                rec_count_ = static_cast<uint8_t>(n);
            }
            ff_res_ = FR_OK; setOk();
            return;
        }
        FRESULT r;
        for (;;) {
            r = f_readdir(&dir_, &fno_);
            if (r != FR_OK) { closeDir(); ffDone(r); return; }
            if (fno_.fname[0] == 0) { closeDir(); ff_res_ = FR_OK; setOk(); return; } // end
            if (fno_.fattrib & (AM_HID | AM_SYS)) continue;
            // SETSORT bit1: keep directories and launchable files only
            if ((sort_flags_ & 0x02) && !(fno_.fattrib & AM_DIR) && !launchable(fno_.fname)) continue;
            break;
        }
        if (stream_ == Stream::DIR_BIN) {
            packFilinfo(fno_, rec_);
            rec_count_ = FILINFO_RECORD_SIZE;
        } else {
            // "name[/]" 0x0D "size" 0x0D  (directories report size 0)
            int n;
            if (fno_.fattrib & AM_DIR)
                n = snprintf(reinterpret_cast<char*>(rec_), sizeof(rec_), "%.*s/\r0\r", UC_MAX_LFN - 1, fno_.fname);
            else
                n = snprintf(reinterpret_cast<char*>(rec_), sizeof(rec_), "%.*s\r%lu\r", UC_MAX_LFN - 1, fno_.fname,
                             static_cast<unsigned long>(fno_.fsize));
            rec_count_ = static_cast<uint8_t>(n);
        }
        ff_res_ = FR_OK;
        setOk();
        return;
    }
    case Stream::DIR_SORTED: {
        if (sorted_i_ >= sorted_n_) { freeSorted(); streamStop(); ff_res_ = FR_OK; setOk(); return; }
        const SortRec& d = sorted_[sorted_i_++];
        memset(rec_, 0, FILINFO_RECORD_SIZE);
        put_u32(rec_, d.size);
        rec_[8] = d.attrib;
        size_t ln = strlen(d.name);
        if (ln > UC_MAX_LFN - 1) ln = UC_MAX_LFN - 1;
        rec_[22] = static_cast<uint8_t>(ln);
        memcpy(rec_ + 23, d.name, ln);
        rec_count_ = FILINFO_RECORD_SIZE;
        setOk();
        return;
    }
    case Stream::CONFIG: {
        auto it = picoConfig.begin();
        for (; it != picoConfig.end(); ++it) if (it->first == cfg_section_) break;
        if (it == picoConfig.end() || cfg_idx_ >= it->second.size()) { streamStop(); setOk(); return; }
        const auto& kv = it->second[cfg_idx_++];
        memset(rec_, 0, 80);
        strncpy(reinterpret_cast<char*>(rec_), kv.first.c_str(), 15);
        strncpy(reinterpret_cast<char*>(rec_) + 16, kv.second.c_str(), 63);
        // the stored password stays on the card (every board)
        if (wifi_secret::is_key(it->first.c_str(), kv.first.c_str())) { memset(rec_ + 16, 0, 64); if (!kv.second.empty()) strcpy(reinterpret_cast<char*>(rec_) + 16, wifi_secret::MASK); }
        rec_count_ = 80;
        setOk();
        return;
    }
    case Stream::FORM: {
        const size_t at = static_cast<size_t>(form_i_) * form_rec_size_;
        if (at >= form_recs_.size()) { streamStop(); setOk(); return; }
        memcpy(rec_, form_recs_.data() + at, form_rec_size_);
        form_i_++;
        rec_count_ = form_rec_size_;
        setOk();
        return;
    }
    case Stream::INI: {
        // 112-byte records, layout per mode: see cmdIni()
        memset(rec_, 0, INI_RECORD_SIZE);
        char* r = reinterpret_cast<char*>(rec_);
        if (ini_mode_ == 0) {
            while (ini_i_ < ini_section_count() && !ini_section_supported(ini_section(ini_i_))) ini_i_++;
            if (ini_i_ >= ini_section_count()) { streamStop(); setOk(); return; }
            const IniSection& e = ini_section(ini_i_++);
            strncpy(r, e.name, 11);
            rec_[12] = e.board;
            rec_[13] = e.device;
            strncpy(r + 14, e.desc, 28);
        } else if (ini_mode_ == 1) {
            const IniKey* k = ini_key_for(ini_type_.c_str(), ini_i_++);
            if (!k) { streamStop(); setOk(); return; }
            strncpy(r, k->key, 19);
            rec_[20] = k->type;
            put_u32(rec_ + 21, static_cast<uint32_t>(k->min));
            put_u32(rec_ + 25, static_cast<uint32_t>(k->max));
            strncpy(r + 29, k->dflt, 15);
            strncpy(r + 45, k->choices, 23);
            strncpy(r + 69, k->desc, 28);
        } else {
            if (ini_i_ >= ini_rows_.size()) { streamStop(); setOk(); return; }
            const IniRow& e = ini_rows_[ini_i_++];
            strncpy(r, e.a.c_str(), 31);
            if (ini_mode_ == 2) { strncpy(r + 32, e.b.c_str(), 11); rec_[44] = e.flags; }
            else if (e.a.size() > 31 || e.b.size() > 78) {
                // did not fit: byte 111 = 1 tells the editor not to save it
                // back (it would write the cut value); the value then has 78
                strncpy(r + 32, e.b.c_str(), 78);
                rec_[111] = 1;
            } else strncpy(r + 32, e.b.c_str(), 79);
        }
        rec_count_ = INI_RECORD_SIZE;
        setOk();
        return;
    }
    case Stream::INI_CHECK: {
        // one IniCheckRecord (96 bytes) per problem, errors first
        if (!chk_ || chk_i_ >= chk_n_) { streamStop(); setOk(); return; }
        static_assert(sizeof(IniCheckRecord) <= REC_BUFFER_SIZE, "rec_ holds one record");
        memcpy(rec_, &chk_[chk_i_++], sizeof(IniCheckRecord));
        rec_count_ = sizeof(IniCheckRecord);
        setOk();
        return;
    }
    case Stream::WIFI_SCAN: {
        // ssid[33] NUL-padded, rssi (int8 dBm), auth bits (0 = open), channel
        const CloudScanResult* r;
        int n = cloud_wifi_scan_results(&r);
        if (!r || scan_i_ >= n) { streamStop(); setOk(); return; }
        const CloudScanResult& e = r[scan_i_++];
        memset(rec_, 0, WIFI_SCAN_RECORD_SIZE);
        memcpy(rec_, e.ssid, 33);
        rec_[33] = static_cast<uint8_t>(e.rssi);
        rec_[34] = e.auth;
        rec_[35] = e.channel;
        rec_count_ = WIFI_SCAN_RECORD_SIZE;
        setOk();
        return;
    }
    default:
        streamStop();
        setOk();
    }
}

// SETCONFIG section key value: value empty = delete the key. Updates the
// in-memory config GETCONFIG serves (the menu sees it at its next start)
// and the ini file that was loaded at boot (sd:/ or flash:/), in place.
void UnicardDevice::cmdSetConfig() {
    const char* sec = reinterpret_cast<char*>(buf_);
    const char* key = sec + strlen(sec) + 1;
    const char* val = key + strlen(key) + 1;
    if (!*sec || !*key || strchr(sec, ']') || strchr(key, '=')) { setError(uc::errBAD_PARAM); return; }
    if (file_open_) { setError(uc::errBUSY); return; }   // fil_ is reused for the rewrite
    draftBegin();
    ffDone(draftEnd(applyConfig(sec, key, val)));
    sts_note_ = draftPages();
}

// One key into the loaded config and its file, with what follows from it
FRESULT UnicardDevice::applyConfig(const char* sec, const char* key, const char* val) {
#ifdef MZPICO_WIFI_SECRET
    // a password set as a key (All settings, SETCONFIG) is stored scrambled
    if (wifi_secret::is_key(sec, key) == 1) return storeWifiPassword(val);
#else
    // no WiFi on this board: removing the password (the masked row
    // stands for both keys) removes the scrambled one too
    if (wifi_secret::is_key(sec, key) == 1 && !*val) {
        const FRESULT e = setConfigKey(sec, wifi_secret::KEY_ENC, "", "");
        if (e != FR_OK) return e;
    }
#endif
    // the file gets the value as iniparser reads it back: quoted when it
    // holds ; # quotes or edge blanks (the editor sends values unquoted)
    char* q = static_cast<char*>(malloc(2 * strlen(val) + 3));   // not on the core-1 stack
    if (!q) return FR_NOT_ENOUGH_CORE;
    iniQuote(q, val);
    FRESULT r = setConfigKey(sec, key, val, q);
    free(q);
    // the zone applies at once (file dates, RTC commands, the next NTP sync)
    if (r == FR_OK && !strcasecmp(sec, "clock") && !strcasecmp(key, "timezone")) {
        if (draft_open_) clock_try_tz(val); else clock_set_tz(val);
    }
    return r;
}

// One key of the loaded config: `val` into the in-memory copy GETCONFIG
// serves, `fileval` (the same value, maybe quoted) into the ini file - or,
// while Settings has a draft open, into the draft alone
FRESULT UnicardDevice::setConfigKey(const char* sec, const char* key, const char* val, const char* fileval) {
    if (picoConfigPath.empty()) return FR_NO_FILE;
    if (draft_open_) return draftKey(sec, key, fileval);
    // the file first: what it did not take is not served either
    const FRESULT r = ini_edit::file(fil_, fno_, picoConfigPath.c_str(), sec, key, fileval);
    if (r != FR_OK) return r;
    auto it = picoConfig.begin();
    for (; it != picoConfig.end(); ++it) if (it->first == sec) break;
    if (!strcmp(key, "*") && !*val) {             // the whole section goes
        if (it != picoConfig.end()) picoConfig.erase(it);
        return FR_OK;
    }
    if (it == picoConfig.end()) { picoConfig.emplace_back(sec, SectionConfig()); it = picoConfig.end() - 1; }
    auto& kv = it->second;
    size_t k = 0;
    for (; k < kv.size(); ++k) if (kv[k].first == key) break;
    if (*val) { if (k < kv.size()) kv[k].second = val; else kv.emplace_back(key, val); }
    else if (k < kv.size()) kv.erase(kv.begin() + k);
    return FR_OK;
}

// An ini value as iniparser reads it back: unquoted values end at ';'/'#'
// and lose surrounding blanks, so such values go in double quotes with '\'
// escapes (iniparser's parse_quoted_value). out holds 2*len+3.
void UnicardDevice::iniQuote(char* out, const char* v) {
    size_t n = strlen(v);
    bool q = n && (v[0] == ' ' || v[n - 1] == ' ');
    for (const char* p = v; *p; p++) if (strchr(";#\"'\\", *p)) q = true;
    if (!q) { strcpy(out, v); return; }
    *out++ = '"';
    for (const char* p = v; *p; p++) { if (*p == '"' || *p == '\\') *out++ = '\\'; *out++ = *p; }
    *out++ = '"';
    *out = 0;
}

// A key line of the loaded ini moved without touching the rest of the file
// (ini_move.hpp): op SWAP - the lines of keys a and b of sec trade places;
// op RENAME - key a becomes key b where it stands, with its value (val
// empty) or a new one. The file first, then the same change in the
// in-memory copy GETCONFIG serves, which is in the file's order: a failed
// write leaves both as they were. A draft that is open takes the change alone.
FRESULT UnicardDevice::moveConfig(const char* sec, uint8_t op, const char* a, const char* b, const char* val) {
    if (picoConfigPath.empty()) return FR_NO_FILE;
    char* q = nullptr;
    if (*val) {
        q = static_cast<char*>(malloc(2 * strlen(val) + 3));   // not on the core-1 stack
        if (!q) return FR_NOT_ENOUGH_CORE;
        iniQuote(q, val);
    }
    const FRESULT r = draft_open_ ? draftMove(sec, op, a, b, q)
                                  : ini_move::file(fil_, fno_, picoConfigPath.c_str(), sec, static_cast<ini_move::Op>(op), a, b, q);
    free(q);
    if (r != FR_OK || draft_open_) return r;
    for (auto& s : picoConfig) {
        if (s.first != sec) continue;
        auto& kv = s.second;
        size_t ia = kv.size(), ib = kv.size();
        for (size_t k = 0; k < kv.size(); ++k) {
            if (ia == kv.size() && !strcasecmp(kv[k].first.c_str(), a)) ia = k;
            else if (ib == kv.size() && !strcasecmp(kv[k].first.c_str(), b)) ib = k;
        }
        if (ia == kv.size()) break;
        if (op == ini_move::SWAP) { if (ib < kv.size()) std::swap(kv[ia], kv[ib]); }
        else { kv[ia].first = b; if (*val) kv[ia].second = val; }
        break;
    }
    return FR_OK;
}

// WIFISET ssid password (MZPico extension): connect to another network now
// and keep it in [cloud] of the loaded ini. Empty password = open network
// (its key is removed). The live change happens even when saving fails;
// the result reports the save. With a draft open: draftWifiSet.
void UnicardDevice::cmdWifiSet() {
#ifdef MZPICO_WIFI_SECRET
    const char* ssid = reinterpret_cast<char*>(buf_);
    const char* pass = ssid + strlen(ssid) + 1;
    const size_t sl = strlen(ssid), pl = strlen(pass);
    if (!sl || sl > CLOUD_SSID_MAX || (pl && pl < 8) || pl > CLOUD_PASS_MAX) { setError(uc::errBAD_PARAM); return; }
    if (file_open_) { setError(uc::errBUSY); return; }   // fil_ is reused for the rewrite
    if (draft_open_) { draftWifiSet(ssid, pass); return; }
    // these credentials replace what the ini gave; both before core 0 sees
    // the change (an unreadable stored password stops its join attempts)
    wifi_secret::cancel_boot();
    wifi_secret::set_unreadable(false);
    if (!cloud_wifi_change(ssid, pass)) { setError(uc::errBUSY); return; }
    char* q = static_cast<char*>(malloc(2 * CLOUD_PASS_MAX + 3));   // not on the core-1 stack
    if (!q) { ffDone(FR_NOT_ENOUGH_CORE); return; }
    iniQuote(q, ssid);
    FRESULT r = setConfigKey("cloud", "wifi_ssid", ssid, q);
    // the password goes in scrambled, a plain line goes away (unicard_wifi.cpp)
    if (r == FR_OK) r = storeWifiPassword(pass);
    free(q);
    ffDone(r);
#else
    setError(uc::errNOT_IMPLEMENTED);
#endif
}

// WIFISCAN (MZPico extension): scan for networks on core 0 (async: the
// Z80 polls IN_PROGRESS), then stream one 36-byte record per network,
// strongest first (Stream::WIFI_SCAN). Up to CLOUD_SCAN_MAX networks.
void UnicardDevice::cmdWifiScan() {
#ifdef USE_PICO_W
    closeFile();                      // a reset during the scan must not leave it open
    closeDir();
    async_done_ = false;
    async_kind_ = AsyncKind::SCAN;
    if (!cloud_wifi_scan(cloudDone, this)) {
        async_kind_ = AsyncKind::NONE;
        ff_res_ = static_cast<FRESULT>(CLOUD_ERR_BUSY); setError(uc::errCLOUD);
        return;
    }
    setOk();
    phase_ = Phase::ASYNC;
#else
    setError(uc::errNOT_IMPLEMENTED);
#endif
}

// ---- INI (0x9F): the settings editor's view of mzpico.ini ----

using form::ini_line;       // the ini line parser lives in setup_form.cpp
using form::lower;
using form::section_type;

// INI mode string: mode 0 = known section types usable on this board,
// 1 = the catalog keys of a type (string = type), 2 = the sections of the
// loaded ini, 3 = the keys of one section (string = section name, its
// last definition of each key, as iniparser keeps). Streams one 112-byte
// record per STSR poll:
//   0: name[12] board@12 device@13 desc[28]@14
//   1: key[20] type@20 min@21 max@25 (i32 LE) default[16]@29 choices[24]@45 desc[28]@69
//   2: name[32] type[12]@32 flags@44 (bit0 known type, bit1 usable here, bit2 enabled=false)
//   3: key[32] value[80]@32
// Edits go through SETCONFIG; the editor reads the file again afterwards.
void UnicardDevice::cmdIni() {
    closeDir();
    ini_mode_ = buf_[0];
    ini_i_ = 0;
    const std::string arg = reinterpret_cast<char*>(buf_ + 1);
    if (ini_mode_ > 3) { setError(uc::errBAD_PARAM); return; }
    if (ini_mode_ <= 1) {
        ini_type_ = lower(arg);
        stream_ = Stream::INI;
        ff_res_ = FR_OK;
        streamNext();
        return;
    }
    char* in = iniText();
    if (!in) return;
    std::vector<IniRow>().swap(ini_rows_);
    const std::string want = lower(arg);
    std::string sec, a, v;
    int sec_row = -1;                  // mode 2: the row of the current section
    bool in_want = false;
    for (const char* p = in; *p; ) {
        const char* nl = strchr(p, '\n');
        const char* e = nl ? nl : p + strlen(p);
        const int t = ini_line(p, e, a, v);
        if (t == 1) {
            sec = a;
            in_want = lower(sec) == want;
            if (ini_mode_ == 2) {
                sec_row = -1;
                for (size_t i = 0; i < ini_rows_.size(); i++)
                    if (lower(ini_rows_[i].a) == lower(sec)) { sec_row = (int)i; break; }   // a repeated section
                if (sec_row < 0) {
                    const std::string ty = section_type(sec);
                    const IniSection* s = ini_section_find(ty.c_str());
                    uint8_t f = 0;
                    if (s) { f |= 1; if (ini_section_supported(*s)) f |= 2; }
                    ini_rows_.push_back({sec, ty, f});
                    sec_row = (int)ini_rows_.size() - 1;
                }
            }
        } else if (t == 2) {
            if (ini_mode_ == 2 && sec_row >= 0 && lower(a) == "enabled") {
                // as iniparser_getboolean(..., true) reads it at boot: the
                // first character decides (n/N/0/f/F false), anything else
                // - "off", empty - keeps the default, true
                const char c0 = v.empty() ? 0 : v[0];
                const bool off = c0 == 'n' || c0 == 'N' || c0 == '0' || c0 == 'f' || c0 == 'F';
                if (off) ini_rows_[sec_row].flags |= 4; else ini_rows_[sec_row].flags &= (uint8_t)~4;
            } else if (ini_mode_ == 3 && in_want) {
                // the stored password stays on the card (every board)
                if (wifi_secret::is_key(want.c_str(), a.c_str()) && !v.empty()) v = wifi_secret::MASK;
                size_t i = 0;
                for (; i < ini_rows_.size(); i++) if (lower(ini_rows_[i].a) == lower(a)) break;
                if (i < ini_rows_.size()) ini_rows_[i].b = v;   // the last definition wins
                else ini_rows_.push_back({a, v, 0});
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    iniFree(in);
    stream_ = Stream::INI;
    ff_res_ = FR_OK;
    streamNext();
}

// The loaded mzpico.ini as NUL-terminated text, with Settings' unsaved changes
// when there are any: given back with iniFree. nullptr with the error status set
char* UnicardDevice::iniText() {
    if (file_open_) { setError(uc::errBUSY); return nullptr; }   // fil_ is reused
    if (picoConfigPath.empty()) { ffDone(FR_NO_FILE); return nullptr; }
    if (draft_) return draft_;
    char* in = nullptr;
    const FRESULT r = ini_edit::load(fil_, fno_, picoConfigPath.c_str(), &in, nullptr);
    if (r != FR_OK) { ffDone(r); return nullptr; }
    return in;
}

// ---- FORM (0xB2): the Settings pages as rows (setup_form.hpp) ----

void UnicardDevice::formSink(const form::Field& f, void* user) {
    UnicardDevice* self = static_cast<UnicardDevice*>(user);
    // OP_FIELD: form_i_ counts down to the wanted row, packed into buf_
    if (self->form_rec_size_ != form::ROW_SIZE) {
        if (self->form_rec_size_ == 0 && self->form_i_-- == 0) { form::pack_field(f, self->buf_); self->form_rec_size_ = 1; }
        return;
    }
    const size_t at = self->form_recs_.size();
    if (at >= (form::MAX_ROWS + 1) * form::ROW_SIZE) return;
    self->form_recs_.resize(at + form::ROW_SIZE);
    form::pack_row(f, self->form_recs_.data() + at);
}

void UnicardDevice::cmdForm() {
    closeDir();
    // RESTART follows the page "Update"'s install at once. Anything else in
    // between: it failed, and a later restart must not install
    fw_update_disarm();
    const uint8_t op = buf_[0], n = buf_[1];
    // static (one context, core 1), like the plan below: a SET of the Drives
    // page mounts from under this frame (drives::applied), as deep as
    // FDDMOUNT goes from its own small one
    static std::string page;
    page = reinterpret_cast<char*>(buf_ + 2);
    const char* sec = reinterpret_cast<char*>(buf_ + 2) + page.size() + 1;
    const char* key = sec + strlen(sec) + 1;
    const char* val = key + strlen(key) + 1;
    form_i_ = 0;
    ff_res_ = FR_OK;
    if (op == form::OP_PAGES) {
        // Settings starts with this, once. A draft that is still open is not its own
        draftDrop(false);
        draft_open_ = false;
        draft_owner_ = DraftOwner::NONE;
        updateDrop();
#ifdef MZPICO_WIFI_SECRET
        // A plain WiFi password of the ini is scrambled now, in the file
        // (unicard_wifi.cpp). Its outcome is not this command's: a failure
        // leaves the plain line, which keeps working.
        convertWifiPassword();
        ff_res_ = FR_OK;
#endif
        // from here on what Settings changes stays in memory (unicard_draft.cpp)
        draft_open_ = true;
        draft_owner_ = DraftOwner::MZ;
        form_recs_.assign(16 * form::PAGE_SIZE, 0);
        form_recs_.resize(form::pages(form_recs_.data(), 16) * form::PAGE_SIZE);
        form_rec_size_ = form::PAGE_SIZE;
        stream_ = Stream::FORM;
        streamNext();
        return;
    }
    if (op == form::OP_DIR) { cmdFormDir(n, page.c_str(), sec, key); return; }
    if (op > form::OP_SET) { setError(uc::errBAD_PARAM); return; }
    // this runs on the 4 KB core-1 stack and SET ends in the ini rewrite: the card
    // record goes into rec_ (free: no stream is running), the plan is static
    form::Ctx c{nullptr, nullptr, MZPICO_VERSION, fw_update_result()};
    if (form::needs_card(page.c_str())) { card_info(rec_); c.card = rec_; }
    char* ini = nullptr;
    if (form::needs_ini(page.c_str())) {
        ini = iniText();
        if (!ini) return;
        c.ini = ini;
    }
    const bool config = !strcmp(page.c_str(), cfgpage::PAGE);
    if (config) configState();
    const bool update = !strcmp(page.c_str(), updpage::PAGE);
    if (update) updateState();
    const bool receive = !strcmp(page.c_str(), rxpage::PAGE);
    if (receive) receiveState();
    static form::Header h;
    if (op == form::OP_ROWS) {
        form_recs_.assign(form::ROW_SIZE, 0);          // the header's place
        form_rec_size_ = form::ROW_SIZE;
        const bool ok = form::build(c, page.c_str(), h, formSink, this);
        iniFree(ini);
        if (!ok) { std::vector<uint8_t>().swap(form_recs_); setError(uc::errBAD_PARAM); return; }
        form::pack_header(h, static_cast<unsigned>(form_recs_.size() / form::ROW_SIZE - 1), draftPages(), form_recs_.data());
        stream_ = Stream::FORM;
        streamNext();
        return;
    }
    if (op == form::OP_FIELD) {
        form_rec_size_ = 0;                            // formSink: pick row n
        form_i_ = n;
        const bool ok = form::build(c, page.c_str(), h, formSink, this);
        iniFree(ini);
        const bool found = form_rec_size_ != 0;
        form_i_ = 0;
        if (!ok || !found) { setError(uc::errBAD_PARAM); return; }
        setOutput(buf_, form::FIELD_SIZE, false);
        return;
    }
    // OP_SET: what it means, the write, then where the row went
    static form::Plan p;
    p.reset();
    if (config) { draftConfig(key, p); return; }
    if (update) { updateSet(key, val, p); return; }
    if (receive) { receiveSet(key, val, p); return; }
    const bool ok = form::plan(c, page.c_str(), n, sec, key, val, p);
    iniFree(ini);
    if (!ok) { setError(uc::errBAD_PARAM); return; }
    if (p.write) {
        // as SETCONFIG refuses them
        if (p.wsec.empty() || p.wkey.empty() || p.wsec.find(']') != std::string::npos || p.wkey.find('=') != std::string::npos) { setError(uc::errBAD_PARAM); return; }
        draftBegin();
        FRESULT r = applyConfig(p.wsec.c_str(), p.wkey.c_str(), p.wval.c_str());
        // a change of several keys (the RAM disks page): the rest, in order
        for (size_t i = 0; r == FR_OK && i < p.more.size(); i++)
            r = applyConfig(p.more[i].sec.c_str(), p.more[i].key.c_str(), p.more[i].val.c_str());
        r = draftEnd(r);
        if (r != FR_OK) { ffDone(r); return; }
    }
    // a key line moved or renamed in place (ini_move.hpp)
    if (p.move && !formMove(p)) return;
    if (!p.find_page.empty()) {
        ini = iniText();
        // the edit is made: a failed re-read must not report it as failed (the row stays where it is)
        if (!ini) { if (p.write || p.move) { form::pack_result(p, buf_); setOutput(buf_, form::RESULT_SIZE, false); } return; }
        c.ini = ini;
        // the Drives page: the running drive follows the file at once
        if (drives::is_page(page.c_str())) drives::applied(c, page.c_str(), p, draft_open_, loaded_ || restart_due_);
        p.row = form::find_row(c, p.find_page.c_str(), p.find_key.c_str());
        iniFree(ini);
    }
    form::pack_result(p, buf_);
    setOutput(buf_, form::RESULT_SIZE, false);
}

// OP_SET's Plan::move, out of cmdForm so that its frame - which lies under
// every form write - does not grow. false: the error status is set
bool __attribute__((noinline)) UnicardDevice::formMove(const form::Plan& p) {
    if (p.wsec.empty() || p.wsec.find(']') != std::string::npos) { setError(uc::errBAD_PARAM); return false; }
    draftBegin();
    const FRESULT r = draftEnd(moveConfig(p.wsec.c_str(), p.move, p.wkey.c_str(), p.wval.c_str(), ""));
    if (r != FR_OK) { ffDone(r); return false; }
    return true;
}

// ---- FORM op 4: one window of a directory for the Settings file picker
// (setup_picker.hpp). A window is one pass over the directory (two for a
// jump or a short "before"); nothing is kept between calls ----

// Offers every usable entry of dir ("" = the volumes and the special values)
FRESULT UnicardDevice::pickScan(const char* dir, uint8_t accept, pick::Window& w) {
    const size_t dl = strlen(dir);
    if (!dl) {
        for (unsigned i = 0; ; i++) {
            const char* s = pick::special(accept, i);
            if (!s) break;
            w.offer(pick::K_FILE, s, 0);
        }
        for (uint8_t i = 0; i < device_count; i++) {
            char vol[MAX_DEV_NAME_LENGTH + 2];
            snprintf(vol, sizeof(vol), "%s:", devices[i].name);
            if (!isCloudPath(vol)) w.offer(pick::K_DIR, vol, 0);   // device images are local files
        }
        return FR_OK;
    }
    FRESULT r = f_opendir(&dir_, dir);
    if (r != FR_OK) return r;
    w.offer(pick::K_UP, "..", 0);              // from a volume's root: to the volumes
    if (accept == pick::A_DIR) {
        if (dl + strlen(pick::THIS_DIR) <= pick::PATH_LEN) w.offer(pick::K_FILE, pick::THIS_DIR, 0);
        else w.hidden++;
    }
    for (unsigned guard = 0; guard < pick::SCAN_MAX; guard++) {
        r = f_readdir(&dir_, &fno_);
        if (r != FR_OK || !fno_.fname[0]) break;
        if (fno_.fattrib & (AM_HID | AM_SYS)) continue;
        const bool is_dir = fno_.fattrib & AM_DIR;
        if (!is_dir && !pick::accepts(accept, fno_.fname)) continue;
        // dir ends in '/': the value would be dir + name
        if (dl + strlen(fno_.fname) > pick::PATH_LEN) { w.hidden++; continue; }
        w.offer(is_dir ? pick::K_DIR : pick::K_FILE, fno_.fname, static_cast<uint32_t>(fno_.fsize));
    }
    f_closedir(&dir_);
    return r;
}

void UnicardDevice::cmdFormDir(uint8_t n, const char* path, const char* accept_s, const char* anchor_s) {
    uint8_t mode = n & 0x0F, kind = n >> 4;
    const uint8_t accept = accept_s[0] ? static_cast<uint8_t>(accept_s[0] - '0') : 0;
    if (mode > pick::M_JUMP || kind > pick::K_AUTO || accept >= pick::A_COUNT) { setError(uc::errBAD_PARAM); return; }
    // the directory with its slash ("sd:/games/"), as the values are built
    // from it; "" = the volumes. The parameters sit in buf_: copied first
    static char dir[pick::PATH_LEN + 2];
    static pick::Window w;
    char anchor[pick::NAME_LEN + 1];
    size_t dl = strlen(path);
    if (dl > pick::PATH_LEN - 1) { setError(uc::errBAD_PARAM); return; }
    memcpy(dir, path, dl + 1);
    if (dl && dir[dl - 1] != '/') { dir[dl++] = '/'; dir[dl] = 0; }
    strncpy(anchor, anchor_s, pick::NAME_LEN);
    anchor[pick::NAME_LEN] = 0;
    if (kind == pick::K_AUTO) {
        // an anchor from an ini value: a file or a directory?
        kind = pick::K_FILE;
        if (!dl) { if (strchr(anchor, ':')) kind = pick::K_DIR; }
        else if (anchor[0] && dl + strlen(anchor) <= pick::PATH_LEN) {
            char full[pick::PATH_LEN + 2];
            snprintf(full, sizeof(full), "%s%s", dir, anchor);
            if (f_stat(full, &fno_) == FR_OK && (fno_.fattrib & AM_DIR)) kind = pick::K_DIR;
        }
    }
    form_recs_.assign((pick::WIN + 1) * pick::REC_SIZE, 0);
    uint8_t* buf = form_recs_.data();
    uint8_t sel = 0;
    FRESULT r = FR_OK;
    if (mode == pick::M_JUMP) {
        w.start(buf, pick::M_FIND, 0, anchor);
        r = pickScan(dir, accept, w);
        if (r == FR_OK && w.count) {
            kind = w.entry(0)[0];
            memcpy(anchor, w.entry(0) + 7, pick::NAME_LEN + 1);
            mode = pick::M_AT;
        }
    }
    if (mode != pick::M_JUMP) {
        w.start(buf, mode, kind, anchor);
        r = pickScan(dir, accept, w);
        if (r == FR_OK && ((mode == pick::M_BEFORE && w.count < pick::WIN) || (mode == pick::M_AT && !w.count))) {
            // fewer than a window before the anchor: the first window, the
            // cursor on the entry before the anchor. Nothing at the anchor
            // (the ini names a file that is not there): the first window
            if (mode == pick::M_BEFORE && w.before) sel = static_cast<uint8_t>(w.before - 1);
            w.start(buf, pick::M_FIRST, 0, "");
            r = pickScan(dir, accept, w);
        } else if (mode == pick::M_BEFORE) sel = pick::WIN - 1;
        else if (mode == pick::M_AT && w.count < pick::WIN && (w.flags & pick::H_PREV)) {
            // the anchor is near the end: the last window, the cursor on it
            const uint8_t tail = w.count;
            w.start(buf, pick::M_LAST, 0, "");
            r = pickScan(dir, accept, w);
            if (w.count >= tail) sel = static_cast<uint8_t>(w.count - tail);
        }
    }
    if (r != FR_OK) { std::vector<uint8_t>().swap(form_recs_); ffDone(r); return; }
    w.finish(accept, sel);
    form_recs_.resize((w.count + 1u) * pick::REC_SIZE);
    form_rec_size_ = pick::REC_SIZE;
    stream_ = Stream::FORM;
    streamNext();
}

// INICHECK (0xB3, no parameters): test-parse the mzpico.ini the NEXT boot
// loads (sd:/ first, then flash:/ - read from the card now, Settings may
// just have rewritten it; its unsaved changes are checked in their file's
// place) and stream what is wrong with it, one 96-byte
// record per STSR poll (ini_check.hpp IniCheckRecord): severity (1 warning,
// 2 error), code, section[16], key[20], two text lines [29] each. No record
// = the configuration is fine. Nothing is created and no running device is
// touched; the Z80 is held by EXWAIT for the file read, as for INI.
void UnicardDevice::cmdIniCheck() {
    closeDir();                                          // ends a stream, frees an earlier list
    if (file_open_) { setError(uc::errBUSY); return; }   // fil_ is reused
    chk_ = static_cast<IniCheckRecord*>(malloc(sizeof(IniCheckRecord) * INI_CHECK_MAX_RECORDS));
    if (!chk_) { ffDone(FR_NOT_ENOUGH_CORE); return; }
    // the unsaved changes as the file the next Save makes; moved to flash:/,
    // the one on sd:/ will be gone
    char* text = draft_;
    if (!text && place_) {
        // it cannot be read, so Save could not move it either: there is no
        // text to judge, and what is in the other place is not the question
        const FRESULT r = ini_edit::load(fil_, fno_, picoConfigPath.c_str(), &text, nullptr);
        if (r != FR_OK) { streamStop(); ffDone(r); return; }
    }
    // the list and this text are not there at the next boot
    const uint32_t held = sizeof(IniCheckRecord) * INI_CHECK_MAX_RECORDS + 8 + (text ? strlen(text) + 9 : 0);
    const int n = ini_check_run(&fil_, &fno_, chk_, INI_CHECK_MAX_RECORDS, held, draftPath(), text,
                                place_ == cfgpage::FLASH ? picoConfigPath.c_str() : nullptr);
    iniFree(text);
    if (n < 0) { streamStop(); ffDone(FR_NOT_ENOUGH_CORE); return; }
    chk_n_ = static_cast<uint8_t>(n);
    chk_i_ = 0;
    stream_ = Stream::INI_CHECK;
    ff_res_ = FR_OK;
    streamNext();
}

void UnicardDevice::cmdGetConfig() {
    cfg_section_ = reinterpret_cast<char*>(buf_);
    cfg_idx_ = 0;
    stream_ = Stream::CONFIG;
    streamNext();
}

// "@menu", "@explorer", "@setup", "@basic": embedded MZF images served
// read-only. A packed one (#73) is unpacked as it is read: mem_ then points
// at the packed bytes and only packedByte() may look at them
void UnicardDevice::mountEmbedded(const std::string& path, bool& handled) {
    const EmbeddedImage* e = embedded_find(path.c_str());
    handled = e != nullptr;
    if (!e) return;
    mem_ = e->data;
    mem_size_ = e->size;
    mem_packed_ = e->packed ? e->stored : 0;
    mem_pos_ = 0;
    if (mem_packed_) inflate_start(&inf_, mem_, mem_packed_);
}

// The byte at mem_pos_ of a packed image. The unpacker only goes forward:
// after a SEEK it skips ahead, or starts again from the first byte
// (a read after a SEEK backward near the end of BASIC unpacks all of it
// first, some 50-70 ms under EXWAIT; our programs read front to back)
uint8_t UnicardDevice::packedByte() {
    if (inflate_tell(&inf_) > mem_pos_) inflate_start(&inf_, mem_, mem_packed_);
    if (inflate_tell(&inf_) < mem_pos_) inflate_read(&inf_, nullptr, mem_pos_ - inflate_tell(&inf_));
    uint8_t b = 0;
    inflate_read(&inf_, &b, 1);
    return b;
}

void UnicardDevice::cmdOpen() {
    file_mode_ = buf_[0];
    served_sum_ = 0;
    const char* path = reinterpret_cast<char*>(buf_ + 1);
    if (isCloudPath(path)) { startCloudFile(path); return; }
    if (path[0] == '@') {
        bool handled;
        mountEmbedded(path, handled);
        if (!handled || (file_mode_ & FA_WRITE)) { mem_ = nullptr; mem_packed_ = 0; ffDone(FR_NO_FILE); return; }
        file_mode_ = (file_mode_ & uc::FA_UNIMGR_ASCII_CNV) | FA_READ;
        ff_res_ = FR_OK;
        setOk();
        return;
    }
    FRESULT r = f_open(&fil_, path, file_mode_ & ~uc::FA_UNIMGR_ASCII_CNV);
    if (r != FR_OK) { ffDone(r); return; }
    file_open_ = true;
    ffDone(FR_OK);
}

void UnicardDevice::cmdSeek() {
    if (!fileOpen()) { setError(uc::errNO_FILE); return; }
    uint8_t mode = buf_[0];
    uint32_t off = buf_[1] | (buf_[2] << 8) | (buf_[3] << 16) | (static_cast<uint32_t>(buf_[4]) << 24);
    int64_t size = fileSize(), cur = fileTell(), target;
    switch (mode) {
    case 0: target = off; break;                // from start
    case 1: target = size - (int64_t)off; break; // distance from end
    case 2: target = cur + (int64_t)off; break;  // forward
    case 3: target = cur - (int64_t)off; break;  // backward
    default: setError(uc::errBAD_PARAM); return;
    }
    if (target < 0) target = 0;
    if (mem_) {
        if (target > size) target = size;
        mem_pos_ = static_cast<uint32_t>(target);
        ffDone(FR_OK);
        return;
    }
    ffDone(f_lseek(&fil_, static_cast<FSIZE_t>(target)));
}

// FDDMOUNT: device ids follow the uc3 numbering, 0-3 = floppy drives,
// 5 = Quick Disk. An empty path ejects. Session-only (not saved to the
// ini), matching the manager's mount semantics.
void UnicardDevice::cmdFddMount() {
    uint8_t dev = buf_[0];
    const char* path = reinterpret_cast<char*>(buf_ + 1);
    if (dev <= 3) {
        if (!fdc) { setError(uc::errNOT_IMPLEMENTED); return; }
        if (path[0] == 0) { fdc->ejectDrive(dev); ffDone(FR_OK); return; }
        if (fdc->setDriveContent(dev, path) < 0) { ffDone(FR_NO_FILE); return; }
        ffDone(FR_OK);
        return;
    }
    if (dev == 5) {
        if (!qd) { setError(uc::errNOT_IMPLEMENTED); return; }
        qd->setDriveContent(path);
        // an eject (empty path) leaves no disk by design; a mount that did
        // not end with a disk in the drive is an error, not a silent success
        ffDone(path[0] == 0 || qd->hasDisk() ? FR_OK : FR_NO_FILE);
        return;
    }
    setError(uc::errBAD_PARAM);
}

// The Unicard RTC (as the real card and mz800emu unimgr): 3 binary bytes,
// D,M,Y-1980 (RTCGETD/RTCSETD) and H,M,S (RTCGETT/RTCSETT), local time.
// The cached fields answer while the clock is not set (1.1.1980 00:00:00).
void UnicardDevice::refreshRtc() {
#ifndef UNICARD_HOST_SIM
    tz_tm t;
    if (clock_now_local(&t)) {
        rtc_day_ = t.day; rtc_month_ = t.month; rtc_year_ = static_cast<uint8_t>(t.year - 1980);
        rtc_h_ = t.hour; rtc_m_ = t.min; rtc_s_ = t.sec;
    }
#endif
}

void UnicardDevice::cmdRtcGet(bool date) {
    refreshRtc();
    uint8_t o[3];
    if (date) { o[0] = rtc_day_; o[1] = rtc_month_; o[2] = rtc_year_; }
    else      { o[0] = rtc_h_;   o[1] = rtc_m_;     o[2] = rtc_s_; }
    setOutput(o, 3, false);
}

void UnicardDevice::cmdRtcSet(bool date) {
    // the half that is not being set comes from the running clock, so a
    // date alone does not rewind the time (or a time alone the date)
    refreshRtc();
    tz_tm t = {static_cast<int16_t>(1980 + rtc_year_), static_cast<int8_t>(rtc_month_), static_cast<int8_t>(rtc_day_),
               static_cast<int8_t>(rtc_h_), static_cast<int8_t>(rtc_m_), static_cast<int8_t>(rtc_s_), 0};
    if (date) { t.day = static_cast<int8_t>(buf_[0]); t.month = static_cast<int8_t>(buf_[1]); t.year = static_cast<int16_t>(1980 + buf_[2]); }
    else      { t.hour = static_cast<int8_t>(buf_[0]); t.min = static_cast<int8_t>(buf_[1]); t.sec = static_cast<int8_t>(buf_[2]); }
    // real days per month, 1980..2107 (what a FAT date holds); a refused
    // set leaves the cached fields as they were
    const bool ok = buf_[0] < 128 && buf_[1] < 128 && buf_[2] < 128 && tz_valid_local(&t);
#ifndef UNICARD_HOST_SIM
    if (!ok || !clock_set_local(&t)) { setError(uc::errBAD_PARAM); return; }
#else
    if (!ok) { setError(uc::errBAD_PARAM); return; }
#endif
    rtc_day_ = t.day; rtc_month_ = t.month; rtc_year_ = static_cast<uint8_t>(t.year - 1980);
    rtc_h_ = t.hour; rtc_m_ = t.min; rtc_s_ = t.sec;
    ff_res_ = FR_OK;                  // status byte 3: no stale FatFS code
    setOk();
    phase_ = Phase::DONE;
}

// -------------------- cloud (core 0 async) --------------------

bool UnicardDevice::isCloudPath(const char* p) {
    return (p[0] == 'c' || p[0] == 'C') && !strncasecmp(p, "cloud:", 6);
}

void UnicardDevice::cloudSinkAdd(void* ctx, const char* name, size_t len, bool is_dir, uint32_t size) {
    auto* d = static_cast<UnicardDevice*>(ctx);
    if (!d->sorted_ || d->sorted_n_ >= SORT_MAX) return;
    SortRec& r = d->sorted_[d->sorted_n_];
    r.size = size;
    r.attrib = is_dir ? AM_DIR : AM_ARC;
    if (len > sizeof(r.name) - 1) len = sizeof(r.name) - 1;
    memcpy(r.name, name, len); r.name[len] = 0;
    if ((d->sort_flags_ & 0x02) && !is_dir && !launchable(r.name)) return; // filtered
    d->sorted_n_++;
}

void UnicardDevice::cloudDone(void* ctx, int result, const char*) {
    auto* d = static_cast<UnicardDevice*>(ctx);
    d->async_result_ = result;
    __asm volatile("" ::: "memory");
    d->async_done_ = true;
}

void UnicardDevice::startCloudDir(const char* path) {
#ifdef USE_PICO_W
    closeFile();
    closeDir();
    // A listing takes two blocks: 16 KB for the server's answer and 10 KB
    // to sort in. Both are taken HERE, the large one first, and the answer's
    // is handed to core 0 with the request. Before, core 0 took the 16 KB a
    // moment after these 10 KB: with the free memory in two pieces (seen on
    // a card after power-on: a block of 21.8 KB and 16.4 KB never used
    // above the arena, 40 KB in all) the 10 KB went into the block and the
    // 16 KB fit nowhere - the allocator asks for a whole new piece when the
    // top is too small, and 16,388 bytes are more than 16,384.
    void* answer = malloc(CLOUD_LIST_ANSWER);
    if (!answer) heap_diag_note_oom("list answer");
    sorted_ = answer ? static_cast<SortRec*>(malloc(sizeof(SortRec) * SORT_MAX)) : nullptr;
    if (answer && !sorted_) heap_diag_note_oom("list sort");
    if (!sorted_) { free(answer); ff_res_ = static_cast<FRESULT>(CLOUD_ERR_NO_MEMORY); setError(uc::errCLOUD); return; }
    sorted_n_ = sorted_i_ = 0;
    dir_sink_.ctx = this;
    dir_sink_.add = cloudSinkAdd;
    dir_sink_.answer = answer;          // the listing's from here, also to free
    async_done_ = false;
    async_kind_ = AsyncKind::DIR;
    if (!cloud_submit_dir(path, &dir_sink_, cloudDone, this)) {
        free(answer);
        dir_sink_.answer = nullptr;
        freeSorted();
        ff_res_ = static_cast<FRESULT>(CLOUD_ERR_BUSY); setError(uc::errCLOUD);
        return;
    }
    cmd_ = uc::cmdREADDIR;
    setOk();
    phase_ = Phase::ASYNC;
#else
    (void)path;
    ffDone(FR_INVALID_DRIVE);
#endif
}

// The largest download buffer, up to CLOUD_FILE_MAX, that keeps the
// reserve free (the size is unknown until the chunked download lands;
// finishAsync() shrinks it to the received length). nullptr: none.
uint8_t* UnicardDevice::allocCloudBuf(uint32_t* cap_out) {
    for (uint32_t cap = CLOUD_FILE_MAX; ; cap -= CLOUD_ALLOC_STEP) {
        uint8_t* b = static_cast<uint8_t*>(malloc(cap));
        if (b) {
            void* reserve = malloc(CLOUD_HEAP_RESERVE);
            if (reserve) { free(reserve); *cap_out = cap; return b; }
            free(b);
        }
        if (cap < CLOUD_FILE_MIN + CLOUD_ALLOC_STEP) return nullptr;
    }
}

// The download target into file_sink_: the full CLOUD_FILE_MAX from the
// heap; else the heap's largest block topped up to CLOUD_FILE_MAX with
// lent COW RAM-disk pool slots (a cloud launch and the RAM disk are not
// used at once, and only slots holding nothing are lent); else the
// largest heap block alone. false: nothing at all.
bool UnicardDevice::allocCloudTarget() {
    uint32_t cap = 0;
    cloud_buf_ = allocCloudBuf(&cap);
    segmented_ = false;
    loan_n_ = heap_segs_ = 0;
#ifdef USE_PICO_W
    if (cap < CLOUD_FILE_MAX) {
        const uint32_t hs = cap >> CLOUD_SEG_SHIFT;          // whole 1 KB heap pieces
        const uint32_t need = CLOUD_LOAN_SEGS - hs;
        if (cow_loan(loan_seg_ + hs, need)) {
            for (uint32_t i = 0; i < hs; i++) loan_seg_[i] = cloud_buf_ + (i << CLOUD_SEG_SHIFT);
            heap_segs_ = static_cast<uint8_t>(hs);
            loan_n_ = static_cast<uint8_t>(need);
            if (!hs && cloud_buf_) { free(cloud_buf_); cloud_buf_ = nullptr; }
            segmented_ = true;
            file_sink_.buffer = nullptr;
            file_sink_.segs = loan_seg_;
            file_sink_.capacity = CLOUD_FILE_MAX;
            file_sink_.length = 0;
            return true;
        }
    }
#endif
    if (!cloud_buf_) return false;
    file_sink_.buffer = cloud_buf_;
    file_sink_.segs = nullptr;
    file_sink_.capacity = cap;
    file_sink_.length = 0;
    return true;
}

void UnicardDevice::releaseCloudBuf() {
#ifdef USE_PICO_W
    if (loan_n_) cow_unloan(loan_seg_ + heap_segs_, loan_n_);
#endif
    loan_n_ = heap_segs_ = 0;
    segmented_ = false;
    if (cloud_buf_) { free(cloud_buf_); cloud_buf_ = nullptr; }
    mem_seg_ = nullptr;
}

FRESULT UnicardDevice::writeCloudBuf(const char* path, uint32_t len) {
    if (!segmented_) return writeBuffer(path, cloud_buf_, len);
    FRESULT r = f_open(&fil_, path, FA_WRITE | FA_CREATE_ALWAYS);
    if (r != FR_OK) return r;
    for (uint32_t off = 0; off < len && r == FR_OK; off += CLOUD_SEG_SIZE) {
        const uint32_t n = len - off < CLOUD_SEG_SIZE ? len - off : CLOUD_SEG_SIZE;
        UINT bw = 0;
        r = f_write(&fil_, loan_seg_[off >> CLOUD_SEG_SHIFT], n, &bw);
        if (r == FR_OK && bw != n) r = ff_full(path);
    }
    FRESULT rc = f_close(&fil_);
    return r != FR_OK ? r : rc;
}

void UnicardDevice::startCloudFile(const char* path) {
#ifdef USE_PICO_W
    if (file_mode_ & FA_WRITE) { ffDone(FR_WRITE_PROTECTED); return; }
    if (!allocCloudTarget()) { heap_diag_note_oom("file"); ff_res_ = static_cast<FRESULT>(CLOUD_ERR_NO_MEMORY); setError(uc::errCLOUD); return; }
    async_done_ = false;
    async_kind_ = AsyncKind::FILE;
    if (!cloud_submit_file(path, &file_sink_, cloudDone, this)) {
        releaseCloudBuf();
        ff_res_ = static_cast<FRESULT>(CLOUD_ERR_BUSY); setError(uc::errCLOUD);
        return;
    }
    setOk();
    phase_ = Phase::ASYNC;
#else
    (void)path;
    ffDone(FR_INVALID_DRIVE);
#endif
}

// Core 1, on the first port access after core 0 reported completion
void UnicardDevice::finishAsync() {
    if (phase_ == Phase::ASYNC && async_kind_ == AsyncKind::NET) {
        int len = 0;
        int r = net_.asyncPoll(net_out_, &len);
        if (r == 0) return;           // still waiting for the relay
        netFinish(r == 1 ? 0 : r, len);
        return;
    }
    if (phase_ != Phase::ASYNC || !async_done_) return;
    __asm volatile("" ::: "memory");
    int result = async_result_;
    phase_ = Phase::DONE;
    if (abandoned_) {                 // its session was reset: nobody waits for it
        abandoned_ = false;
#ifdef USE_PICO_W
        cow_reap_abandoned();         // before async_done_ can be reused
#endif
        if (async_kind_ == AsyncKind::DIR) freeSorted();
        else if (async_kind_ != AsyncKind::SCAN) releaseCloudBuf();
        copy_dst_.clear();
        async_kind_ = AsyncKind::NONE;
        return;
    }
    if (result) {
        if (async_kind_ == AsyncKind::DIR) freeSorted();
        else if (async_kind_ != AsyncKind::SCAN) releaseCloudBuf();
        // A file that only overflowed a heap-reduced buffer is a memory
        // shortage, not a file over the cloud limit
        if (async_kind_ == AsyncKind::FILE && result == CLOUD_ERR_TOO_LARGE &&
            file_sink_.capacity < CLOUD_FILE_MAX)
            result = CLOUD_ERR_NO_MEMORY;
        copy_dst_.clear();            // a failed COPY must not hijack the next OPEN
        async_kind_ = AsyncKind::NONE;
        ff_res_ = static_cast<FRESULT>(result);
        setError(uc::errCLOUD);
        return;
    }
    if (async_kind_ == AsyncKind::SCAN) {
        scan_i_ = 0;
        stream_ = Stream::WIFI_SCAN;
        ff_res_ = FR_OK;
        streamNext();
        async_kind_ = AsyncKind::NONE;
        return;
    }
    if (async_kind_ == AsyncKind::DIR) {
        if (sort_flags_ & 0x01) qsort(sorted_, sorted_n_, sizeof(SortRec), sortrec_compare);
        sorted_i_ = 0;
        stream_ = Stream::DIR_SORTED;
        ff_res_ = FR_OK;
        streamNext();
        async_kind_ = AsyncKind::NONE;
        return;
    }
    // Give back the unused tail of the download buffer (an in-place shrink)
    if (!segmented_ && cloud_buf_ && file_sink_.length && file_sink_.length < file_sink_.capacity) {
        void* p = realloc(cloud_buf_, file_sink_.length);
        if (p) cloud_buf_ = static_cast<uint8_t*>(p);
    }
    if (!copy_dst_.empty()) {
        // COPY from the cloud: the download is written out here, under
        // EXWAIT of the status read that observed completion
        ffDone(writeCloudBuf(copy_dst_.c_str(), file_sink_.length));
        releaseCloudBuf();
        copy_dst_.clear();
    } else {
        mem_ = segmented_ ? loan_seg_[0] : cloud_buf_;
        mem_seg_ = segmented_ ? loan_seg_ : nullptr;
        mem_size_ = file_sink_.length;
        mem_pos_ = 0;
        mem_packed_ = 0;
        file_mode_ = (file_mode_ & uc::FA_UNIMGR_ASCII_CNV) | FA_READ;
        ff_res_ = FR_OK;
        setOk();
    }
    async_kind_ = AsyncKind::NONE;
}

FRESULT UnicardDevice::writeBuffer(const char* path, const uint8_t* data, uint32_t len) {
    FRESULT r = f_open(&fil_, path, FA_WRITE | FA_CREATE_ALWAYS);
    if (r != FR_OK) return r;
    UINT bw = 0;
    r = f_write(&fil_, data, len, &bw);
    FRESULT rc = f_close(&fil_);
    if (r != FR_OK) return r;
    if (bw != len) return ff_full(path);
    return rc;
}

// COPY src dst: a cloud source downloads asynchronously (status bit 6, the
// Z80 polls) and is written to dst when it lands; a local source is copied
// synchronously in 2 KB chunks (heap). Refused while a file is open (fil_).
void UnicardDevice::cmdCopy() {
    const char* src = reinterpret_cast<char*>(buf_);
    const char* dst = src + strlen(src) + 1;
    if (!*src || !*dst) { setError(uc::errBAD_PARAM); return; }
    if (file_open_ || mem_) { setError(uc::errBUSY); return; }
    if (isCloudPath(dst)) { ffDone(FR_WRITE_PROTECTED); return; }
    if (isCloudPath(src)) {
        copy_dst_ = dst;
        file_mode_ = FA_READ;
        startCloudFile(src);
        if (phase_ != Phase::ASYNC) copy_dst_.clear();   // refused / not a W build
        return;
    }
    FIL* in = static_cast<FIL*>(malloc(sizeof(FIL)));
    uint8_t* chunk = static_cast<uint8_t*>(malloc(2048));
    if (!in || !chunk) { free(in); free(chunk); ffDone(FR_NOT_ENOUGH_CORE); return; }
    FRESULT r = f_open(in, src, FA_READ);
    if (r == FR_OK) {
        r = f_open(&fil_, dst, FA_WRITE | FA_CREATE_ALWAYS);
        if (r == FR_OK) {
            for (;;) {
                UINT br = 0, bw = 0;
                r = f_read(in, chunk, 2048, &br);
                if (r != FR_OK || br == 0) break;
                r = f_write(&fil_, chunk, br, &bw);
                if (r != FR_OK) break;
                if (bw != br) { r = ff_full(dst); break; }
            }
            FRESULT rc = f_close(&fil_);
            if (r == FR_OK) r = rc;
            // a partial copy is worse than none (a cut mzpico.ini on sd:/
            // would win at the next boot): remove it
            if (r != FR_OK) f_unlink(dst);
        }
        f_close(in);
    }
    free(in); free(chunk);
    ffDone(r);
}


// -------------------- port handlers (core 1, EXWAIT) --------------------

RAM_FUNC int UnicardDevice::writeCmd(MZDevice* self, uint8_t, uint8_t dt, uint8_t hi) {
    auto* d = static_cast<UnicardDevice*>(self);
    TRACE('C', hi, dt);
    d->sts_pos_ = 0;
    d->finishAsync();
#ifdef MZPICO_WEB_JOBS
    wj::core1_tidy();           // a given-up web job lets go of its folder
#endif
    d->doCommand(dt);
    return 0;
}

RAM_FUNC int UnicardDevice::writeData(MZDevice* self, uint8_t, uint8_t dt, uint8_t hi) {
    auto* d = static_cast<UnicardDevice*>(self);
    TRACE('W', hi, dt);
    d->sts_pos_ = 0;
    d->finishAsync();
    if (d->phase_ == Phase::ASYNC) { d->sts_err_ = true; d->err_code_ = uc::errBUSY; return 0; }
    d->sts_err_ = true; d->err_code_ = uc::errNONE;
    if (d->phase_ == Phase::PARAMRQ) { d->onParamByte(dt); return 0; }
    // putc into the open file
    if (!d->file_open_ || !(d->file_mode_ & FA_WRITE)) { d->err_code_ = uc::errNO_FILE; return 0; }
    d->cmd_ = uc::cmdINTPUTC;
    UINT bw = 0;
    d->ff_res_ = f_write(&d->fil_, &dt, 1, &bw);
    if (d->ff_res_ != FR_OK) { d->err_code_ = uc::errFATFS; return 0; }
    if (bw != 1) { d->ff_res_ = FR_DISK_ERR; d->err_code_ = uc::errFATFS; return 0; }
    d->setOk();
    return 0;
}

RAM_FUNC int UnicardDevice::readData(MZDevice* self, uint8_t, uint8_t* dt, uint8_t hi) {
    auto* d = static_cast<UnicardDevice*>(self);
    d->sts_pos_ = 0;
    d->finishAsync();
    uint8_t ret = 0x00;
    if (d->phase_ == Phase::ASYNC) { d->sts_err_ = true; d->err_code_ = uc::errBUSY; *dt = 0; return 0; }
    d->sts_err_ = true; d->err_code_ = uc::errNONE;

    if (d->phase_ == Phase::DOUTRQ) {
        ret = *d->bufp_++;
        d->buf_count_--;
        if (d->out_txt_) {
            if (ret == 0) ret = 0x0D;
            if (d->cnv_) ret = sharpmz_cnv_to(ret);
        }
        if (d->buf_count_ == 0) d->phase_ = Phase::DONE;
        d->setOk();
    } else if (d->stream_ != Stream::NONE) {
        ret = d->rec_[d->rec_pos_++];
        if (d->stream_ == Stream::DIR_TXT && d->cnv_) ret = sharpmz_cnv_to(ret);
        d->rec_count_--;
        if (d->rec_count_ == 0) d->streamNext(); // may close the stream / raise an error
        else d->setOk();
    } else if (d->mem_) {
        d->cmd_ = uc::cmdINTGETC;
        if (d->mem_pos_ < d->mem_size_) {
            ret = d->mem_packed_ ? d->packedByte()
                : d->mem_seg_
                ? d->mem_seg_[d->mem_pos_ >> CLOUD_SEG_SHIFT][d->mem_pos_ & (CLOUD_SEG_SIZE - 1)]
                : d->mem_[d->mem_pos_];
            d->mem_pos_++;
            if (d->file_mode_ & uc::FA_UNIMGR_ASCII_CNV) ret = sharpmz_cnv_to(ret);
        }
        d->served_sum_ += ret;
        d->setOk();
    } else if (d->file_open_) {
        d->cmd_ = uc::cmdINTGETC;
        UINT br = 0;
        uint8_t v = 0;
        d->ff_res_ = f_read(&d->fil_, &v, 1, &br);
        if (d->ff_res_ != FR_OK) { d->err_code_ = uc::errFATFS; *dt = 0; return 0; }
        if (br == 1) ret = (d->file_mode_ & uc::FA_UNIMGR_ASCII_CNV) ? sharpmz_cnv_to(v) : v;
        d->served_sum_ += ret;
        d->setOk();
    } else {
        d->err_code_ = uc::errBAD_PARAM; // unexpected data-port read
    }
    TRACE('R', hi, ret);
    *dt = ret;
    return 0;
}

RAM_FUNC int UnicardDevice::readStatus(MZDevice* self, uint8_t, uint8_t* dt, uint8_t hi) {
    auto* d = static_cast<UnicardDevice*>(self);
    uint8_t ret = 0;
    if (d->sts_pos_ == 0) d->finishAsync();
    switch (d->sts_pos_) {
    case 0:
        if (d->phase_ == Phase::PARAMRQ) ret |= 0x01;
        if (d->phase_ == Phase::DOUTRQ)  ret |= 0x02;
        if (d->phase_ == Phase::ASYNC)   ret |= 0x40;
        if (d->stream_ != Stream::NONE)  ret |= 0x04;
        if (d->fileOpen()) {
            if (d->file_mode_ & FA_READ)  ret |= 0x08;
            if (d->file_mode_ & FA_WRITE) ret |= 0x10;
            if (d->fileEof())             ret |= 0x20;
        }
        if (d->sts_err_) ret |= 0x80;
        break;
    case 1:
        ret = d->cmd_;
        break;
    case 2:
        if (d->sts_err_) ret = d->err_code_;
        else if (d->phase_ == Phase::DOUTRQ || d->phase_ == Phase::PARAMRQ)
            ret = static_cast<uint8_t>(d->buf_count_ > 255 ? 255 : d->buf_count_);
        else if (d->stream_ != Stream::NONE) ret = d->rec_count_;
        else ret = static_cast<uint8_t>(d->sts_note_);
        break;
    case 3:
        ret = d->sts_note_ && !d->sts_err_ ? static_cast<uint8_t>(d->sts_note_ >> 8) : static_cast<uint8_t>(d->ff_res_);
        break;
    default:
        ret = 0x00; // parked
    }
    if (d->sts_pos_ < 4) d->sts_pos_++;
    if (d->restart_armed_ && d->sts_pos_ == 4 && d->cmd_ == uc::cmdX_RESTART) {
        d->restart_armed_ = false;
        card_restart();
    }
    TRACE('S', hi, ret);
    *dt = ret;
    return 0;
}
