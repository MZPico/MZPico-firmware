// The Unicard device as the web's jobs use it (web_job.hpp): core 1, inside
// the IDLE command - the Z80's own command is over and it waits for IDLE's
// answer, so the device's command state is free. What a job runs here is the
// device's own code, the same the FORM command runs: one engine, one draft.
//
// One editor at a time (docs/design/web-interface.md): the draft has an
// owner. This file takes and gives back the browser's ownership; the Z80's
// side is in onParamsComplete (errWEB), FORM PAGES and DISCARD.
#include "unicard.hpp"
#ifdef MZPICO_WEB_JOBS
#include "web_job.hpp"
#include "setup_form.hpp"
#include "ini_check.hpp"
#include "setup_page_receive.hpp"
#include "setup_page_update.hpp"
#include "wifi_secret.hpp"      // MZPICO_WIFI_SECRET: the conversion below
#include "ini_edit.hpp"
#include "config.hpp"
#include <cstdio>
#include <cstring>

uint8_t UnicardDevice::webSetupOpen() {
    if (draft_owner_ == DraftOwner::WEB) return WO_OK;
    if (draft_owner_ == DraftOwner::MZ || draft_open_) return WO_MZ;
    if (file_open_) return WO_FILE;         // the Z80 holds a file: its FIL is what the ini is read with
    updateDrop();
#ifdef MZPICO_WIFI_SECRET
    convertWifiPassword();                  // as FORM PAGES does: a plain password is scrambled in the file
    ff_res_ = FR_OK;
#endif
    draft_open_ = true;
    draft_owner_ = DraftOwner::WEB;
    publishSnapshot();
    return WO_OK;
}

void UnicardDevice::webSetupClose() {
    if (draft_owner_ != DraftOwner::WEB) return;
    draftDrop(false);
    draft_open_ = false;
    draft_owner_ = DraftOwner::NONE;
    updateDrop();
    publishSnapshot();
}

// The web password's record (web_auth.hpp) into mzpico.ini, scrambled like
// the WiFi password. It is written to the FILE at once, whoever holds a draft:
// it is set from a browser with the Receive page's code, while Setup is open
// on the MZ-800 - and it is no setting of Setup's (not shown, not saved or
// discarded with the rest). A draft with unsaved text gets the same line, or
// its Save would take the key out of the file again.
uint8_t UnicardDevice::webPasswordStore(const char* record_text) {
#ifdef MZPICO_WIFI_SECRET
    if (file_open_) return WS_FILE;             // fil_ is what the ini is written with
    if (picoConfigPath.empty()) return WS_FAILED;
    static char enc[wifi_secret::ENC_LEN + 1];  // not on the core-1 stack
    if (!wifi_secret::encode(record_text, enc)) return WS_FAILED;
    // The draft first, the file after, and both or neither: a draft left
    // with the record of before would put the OLD password back into the
    // file at its Save
    if (draft_) {
        draftBegin();
        FRESULT r = draftKey("cloud", "web_password_enc", enc);
        if (r == FR_OK) r = ini_edit::file(fil_, fno_, picoConfigPath.c_str(), "cloud", "web_password_enc", enc);
        if (draftEnd(r) != FR_OK) return WS_FAILED;
    } else if (ini_edit::file(fil_, fno_, picoConfigPath.c_str(), "cloud", "web_password_enc", enc) != FR_OK) return WS_FAILED;
    // core 0 takes the record from the snapshot: what is checked from now on
    // is what the file holds, whatever became of the request that brought it
    snprintf(web_rec_, sizeof(web_rec_), "%s", record_text);
    web_seq_++;
    publishSnapshot();
    return WS_OK;
#else
    (void)record_text;
    return WS_FAILED;           // no WiFi, no web interface (a host test without the scrambling)
#endif
}

// ---- Setup's forms for the browser ----
//
// The browser gets what the Z80 gets: the records of the FORM command
// (setup_form.hpp), made by the same code - cmdForm() and cmdDraft() are run
// here on parameters laid out as the Z80 sends them, and what they leave as
// the command's output is copied out as hex. One engine: a page, a check or a
// message that changes for the MZ-800 changes for the browser.

static size_t hex_out(char* out, const uint8_t* p, size_t n) {
    static const char H[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) { out[2 * i] = H[p[i] >> 4]; out[2 * i + 1] = H[p[i] & 15]; }
    return 2 * n;
}

// The parameters of one FORM command into buf_, as beginParams("BBSSSS")
// leaves them. false: they do not fit
bool UnicardDevice::webFormParams(uint8_t op, uint8_t n, const char* page, const char* sec, const char* key, const char* val) {
    const size_t need = 2 + strlen(page) + strlen(sec) + strlen(key) + strlen(val) + 4;
    if (need > sizeof(buf_)) return false;
    uint8_t* b = buf_;
    *b++ = op;
    *b++ = n;
    for (const char* t : { page, sec, key, val }) { const size_t l = strlen(t) + 1; memcpy(b, t, l); b += l; }
    return true;
}

// Runs it and gives the device's command state back to IDLE. What it left:
//  1 an error (code, ff), 2 a stream of records (data, len, rec), 3 output
//  bytes (data, len), 0 nothing but "done"
struct UnicardDevice::WebFormOut { uint8_t kind, code, ff; const uint8_t* data; size_t len; unsigned rec; };
void UnicardDevice::webFormRun(WebFormOut& o) {
    sts_err_ = false;
    err_code_ = 0;
    ff_res_ = FR_OK;
    phase_ = Phase::DONE;
    buf_count_ = 0;
    if (buf_[0] == form::OP_SAVE || buf_[0] == form::OP_DISCARD) cmdDraft(); else cmdForm();
    o = WebFormOut{0, 0, 0, nullptr, 0, 0};
    if (sts_err_) { o.kind = 1; o.code = err_code_; o.ff = static_cast<uint8_t>(ff_res_); }
    else if (stream_ == Stream::FORM) { o.kind = 2; o.data = form_recs_.data(); o.len = form_recs_.size(); o.rec = form_rec_size_; }
    else if (phase_ == Phase::DOUTRQ) { o.kind = 3; o.data = buf_; o.len = buf_count_; }
}
void UnicardDevice::webFormEnd() {
    streamStop();
    sts_err_ = false;
    err_code_ = 0;
    ff_res_ = FR_OK;
    phase_ = Phase::DONE;
    buf_count_ = 0;
    sts_note_ = 0;
}

static size_t web_form_error(char* out, size_t size, const char* error, const char* text, unsigned code = 0, unsigned ff = 0) {
    return static_cast<size_t>(snprintf(out, size, "{\"ok\":false,\"error\":\"%s\",\"code\":%u,\"ff\":%u,\"text\":\"%s\"}\n", error, code, ff, text));
}
static const char WEB_FILE_OPEN[] = "The MZ-800 has a file open: try again";
static const char WEB_NOT_IDLE[] = "Setup on the MZ-800 is receiving files: try when it has ended";

size_t UnicardDevice::webForm(const char* arg, char* out, size_t size) {
    // "op\x1Fn\x1Fpage\x1Fsection\x1Fkey\x1Fvalue"
    static char a[wj::ARG];
    snprintf(a, sizeof(a), "%s", arg);
    char* part[6];
    unsigned parts = 0;
    for (char* p = a; parts < 6; ) {
        part[parts++] = p;
        char* e = strchr(p, 0x1F);
        if (!e) break;
        *e = 0;
        p = e + 1;
    }
    // Only inside IDLE. Receive's poll runs the web's jobs too, and that is
    // the FORM command at work: a second one inside it would take its
    // parameters and its answer from under it
    if (!web_idle_) return web_form_error(out, size, "mz", WEB_NOT_IDLE);
    if (parts != 6) return web_form_error(out, size, "param", "A parameter is missing");
    const unsigned op = static_cast<unsigned>(atoi(part[0]));
    unsigned n = static_cast<unsigned>(atoi(part[1]));
    const bool changes = op == form::OP_SET || op == form::OP_SAVE || op == form::OP_DISCARD;
    if (op != form::OP_ROWS && op != form::OP_FIELD && op != form::OP_DIR && !changes) return web_form_error(out, size, "param", "No such operation");
    if (n > 255) return web_form_error(out, size, "param", "No such row");
    // no longer than the Z80's program can send them (its fields: 32, 32, 32, 64 bytes)
    if (strlen(part[2]) > 31 || strlen(part[3]) > 31 || strlen(part[4]) > 31 || strlen(part[5]) > 63) return web_form_error(out, size, "param", "Too long");
    // the ini is read and written with the device's one FIL
    if (file_open_) return web_form_error(out, size, "file", WEB_FILE_OPEN);
    // ...and a list the Z80 is reading (a directory, the ini's rows) would
    // end here: the FORM command begins by closing it. No program of ours
    // sends IDLE in the middle of one; another one's might. (Not the boot
    // menu's own list of entries: the menu stops reading it at 23 and idles
    // with it open - that one may go.)
    if (stream_ != Stream::NONE && stream_ != Stream::CONFIG) return web_form_error(out, size, "file", WEB_FILE_OPEN);
    // Changing is the draft's owner's. The browser needs no call for that:
    // the first change takes Setup for it, and Setup is given back below as
    // soon as nothing is unsaved - here, in one step with the change, so that
    // looking at a page keeps nobody on the MZ-800 from anything and no two
    // requests can cross (a page doing this bookkeeping lost a change that
    // way). While something is unsaved the draft stays the browser's.
    // Receive and Update work in steps the MZ-800's Setup drives (and the
    // file they are about comes from a browser anyway): not from here
    if (op == form::OP_SET && (!strcmp(part[2], rxpage::PAGE) || !strcmp(part[2], updpage::PAGE)))
        return web_form_error(out, size, "page", "This page works on the MZ-800 only");
    if (changes && draft_owner_ == DraftOwner::MZ) return web_form_error(out, size, "mz", "Setup is open on the MZ-800");
    // Save or Discard with Setup nobody's: there is nothing unsaved (any
    // more - ten minutes without a change, a reset of the MZ-800). Said, not
    // answered "saved"
    if (changes && op != form::OP_SET && draft_owner_ == DraftOwner::NONE)
        return web_form_error(out, size, "closed", "There is nothing unsaved");
    if (op == form::OP_SET && draft_owner_ == DraftOwner::NONE && webSetupOpen() != WO_OK) return web_form_error(out, size, "file", WEB_FILE_OPEN);
    // from here on every way out gives Setup back when nothing is unsaved
    struct Give {
        UnicardDevice* d; bool on;
        ~Give() { if (!on) return; if (d->draft_owner_ == DraftOwner::WEB && !d->draftPages()) d->webSetupClose(); d->publishSnapshot(); }
    } give{this, changes};
    // DISCARD 1 is "Setup is left": that is setup:close here
    if (op == form::OP_DISCARD) n = 0;
    // SAVE: the check the MZ-800's Setup runs before every save (INICHECK,
    // ini_check.hpp) runs here too - a wrong port list saved from a browser
    // is a card that halts at its next start. What it finds is the answer;
    // n = 1 says "save all the same", as the MZ-800's question does
    if (op == form::OP_SAVE && n != 1) {
        sts_err_ = false; err_code_ = 0; ff_res_ = FR_OK;
        cmdIniCheck();
        size_t at = 0;
        // the check itself could not run (no memory for it): that must not
        // keep anybody from saving - said, and "all the same" saves
        if (sts_err_) at = static_cast<size_t>(snprintf(out, size, "{\"ok\":false,\"error\":\"check\",\"errors\":0,\"found\":0,\"text\":\"The card could not check these settings\"}\n"));
        else if (chk_ && chk_n_) {
            // the first error, else the first warning; how many there are
            unsigned errors = 0, pick = 0;
            for (unsigned i = 0; i < chk_n_; i++) if (chk_[i].severity == INICHK_ERROR && !errors++) pick = i;
            static char t1[30], t2[30];
            snprintf(t1, sizeof(t1), "%s", chk_[pick].line1);
            snprintf(t2, sizeof(t2), "%s", chk_[pick].line2);
            for (char* t : { t1, t2 }) for (; *t; t++) if (*t == '"' || *t == '\\' || static_cast<unsigned char>(*t) < 0x20 || static_cast<unsigned char>(*t) > 0x7E) *t = '?';
            at = static_cast<size_t>(snprintf(out, size, "{\"ok\":false,\"error\":\"check\",\"errors\":%u,\"found\":%u,\"text\":\"%s%s%s\"}\n",
                                              errors, static_cast<unsigned>(chk_n_), t1, t2[0] ? " " : "", t2));
        }
        webFormEnd();
        if (at) return at;
    }
    if (op == form::OP_SAVE) n = 0;
    if (!webFormParams(static_cast<uint8_t>(op), static_cast<uint8_t>(n), part[2], part[3], part[4], part[5]))
        return web_form_error(out, size, "param", "Too long");
    WebFormOut o;
    webFormRun(o);
    size_t at;
    const unsigned unsaved = draftPages();
    if (o.kind == 1) at = web_form_error(out, size, "card", "", o.code, o.ff);
    else {
        at = static_cast<size_t>(snprintf(out, size, "{\"ok\":true,\"rec\":%u,\"unsaved\":%u,\"data\":\"", o.rec, unsaved));
        if (at + 2 * o.len + 8 > size) at = web_form_error(out, size, "size", "The answer is too large");
        else {
            at += hex_out(out + at, o.data, o.len);
            at += static_cast<size_t>(snprintf(out + at, size - at, "\"}\n"));
        }
    }
    webFormEnd();
    return at;        // (and `give`: nothing unsaved - saved, discarded, refused, a row that wrote nothing - Setup is nobody's again)
}

// Every row's FIELD record of a page, a few rows a call. The first piece
// begins the JSON with the page's header (from ROWS); the last ends it.
size_t UnicardDevice::webFields(const char* page, unsigned* row, char* out, size_t size, bool* end) {
    static unsigned count;
    size_t at = 0;
    WebFormOut o;
    *end = true;
    if (!web_idle_ || file_open_ || (stream_ != Stream::NONE && stream_ != Stream::CONFIG)) {
        // in the middle of the answer: the string is closed and marked cut
        if (*row) return static_cast<size_t>(snprintf(out, size, "\",\"cut\":true}\n"));
        return !web_idle_ ? web_form_error(out, size, "mz", WEB_NOT_IDLE) : web_form_error(out, size, "file", WEB_FILE_OPEN);
    }
    if (*row == 0) {
        if (!webFormParams(form::OP_ROWS, 0, page, "", "", "")) return web_form_error(out, size, "param", "Too long");
        webFormRun(o);
        if (o.kind != 2 || o.len < form::ROW_SIZE) {
            at = web_form_error(out, size, "card", "", o.kind == 1 ? o.code : 0, o.kind == 1 ? o.ff : 0);
            webFormEnd();
            return at;
        }
        count = static_cast<unsigned>(o.len / form::ROW_SIZE) - 1;
        // the header record: version, flags, rows, unsaved, title
        at = static_cast<size_t>(snprintf(out, size, "{\"ok\":true,\"rows\":%u,\"unsaved\":%u,\"owner\":%u,\"head\":\"", count,
                                          static_cast<unsigned>(draftPages()), static_cast<unsigned>(draft_owner_)));
        // the whole ROWS answer: the header and every row as it is shown
        if (at + 2 * o.len + 2 * form::FIELD_SIZE + 64 > size) { at = web_form_error(out, size, "size", "The page is too large"); webFormEnd(); return at; }
        at += hex_out(out + at, o.data, o.len);
        at += static_cast<size_t>(snprintf(out + at, size - at, "\",\"fields\":\""));
        webFormEnd();
    }
    while (*row < count && at + 2 * form::FIELD_SIZE + 40 < size) {
        if (!webFormParams(form::OP_FIELD, static_cast<uint8_t>(*row), page, "", "", "")) break;
        webFormRun(o);
        if (o.kind != 3 || o.len != form::FIELD_SIZE) {
            // the page changed under the listing (it cannot: one editor), or the ini went away
            webFormEnd();
            at += static_cast<size_t>(snprintf(out + at, size - at, "\",\"cut\":true}\n"));
            return at;
        }
        at += hex_out(out + at, o.data, o.len);
        webFormEnd();
        ++*row;
    }
    if (*row < count) { *end = false; return at; }
    at += static_cast<size_t>(snprintf(out + at, size - at, "\"}\n"));
    return at;
}

// ---- what web_job.cpp calls ----
namespace wjdev {

uint8_t setup_open() {
    UnicardDevice* d = UnicardDevice::theCard();
    return d ? d->webSetupOpen() : static_cast<uint8_t>(UnicardDevice::WO_FILE);
}

void setup_close() {
    UnicardDevice* d = UnicardDevice::theCard();
    if (d) d->webSetupClose();
}

uint8_t web_password(const char* record_text) {
    UnicardDevice* d = UnicardDevice::theCard();
    return d ? d->webPasswordStore(record_text) : static_cast<uint8_t>(UnicardDevice::WS_FAILED);
}

size_t form(const char* arg, char* out, size_t size) {
    UnicardDevice* d = UnicardDevice::theCard();
    return d ? d->webForm(arg, out, size) : static_cast<size_t>(snprintf(out, size, "{\"ok\":false,\"error\":\"card\"}\n"));
}

size_t fields(const char* page, unsigned* row, char* out, size_t size, bool* end) {
    UnicardDevice* d = UnicardDevice::theCard();
    if (d) return d->webFields(page, row, out, size, end);
    *end = true;
    return static_cast<size_t>(snprintf(out, size, "{\"ok\":false,\"error\":\"card\"}\n"));
}

// The page list of this board as JSON array elements: {"k":kind,"n":"name"},...
size_t setup_pages(char* out, size_t size) {
    static uint8_t recs[16 * form::PAGE_SIZE];
    const unsigned n = form::pages(recs, 16);
    size_t at = 0;
    for (unsigned i = 0; i < n && at + 40 < size; i++) {
        const uint8_t* r = recs + i * form::PAGE_SIZE;
        char name[form::PAGE_SIZE];
        memcpy(name, r + 1, form::PAGE_SIZE - 1);
        name[form::PAGE_SIZE - 1] = 0;
        at += static_cast<size_t>(snprintf(out + at, size - at, "%s{\"k\":%u,\"n\":\"%s\"}", i ? "," : "", static_cast<unsigned>(r[0]), name));
    }
    return at;
}

}  // namespace wjdev
#endif
