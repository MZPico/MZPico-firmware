// The Settings file picker's windows: see setup_picker.hpp. No file system
// calls here (the caller feeds the entries), so the unicard host harness
// runs it unchanged.
#include "setup_picker.hpp"
#include <stdio.h>
#include <string.h>
#include <strings.h>

namespace pick {

const char THIS_DIR[] = "<this folder>";

uint8_t accept_for(const char* type, const char* key) {
    if (!strcmp(type, "fdc") && !strncmp(key, "image_disk", 10)) return A_DSK_DIR;
    if (!strcmp(type, "qd") && !strcmp(key, "image")) return A_MZQ_DIR;
    if (!strcmp(type, "sramdisk") && !strcmp(key, "image")) return A_MZF;
    return A_ANY;
}

bool dirs_ok(uint8_t accept) {
    return accept == A_DSK_DIR || accept == A_MZQ_DIR || accept == A_DIR;
}

static bool ext_is(const char* name, const char* list) {   // list: "MZF|M12"
    const char* dot = strrchr(name, '.');
    if (!dot) return false;
    const size_t n = strlen(++dot);
    for (const char* p = list; ; ) {
        const char* e = strchr(p, '|');
        const size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == n && !strncasecmp(p, dot, n)) return true;
        if (!e) return false;
        p = e + 1;
    }
}

bool accepts(uint8_t accept, const char* name) {
    switch (accept) {
    case A_DSK_DIR: return ext_is(name, "DSK");
    case A_MZQ_DIR: return ext_is(name, "MZQ");
    case A_MZF:     return ext_is(name, "MZF|M12");
    case A_RUN:     return ext_is(name, "MZF|M12|DSK|MZQ");
    case A_UF2:     return ext_is(name, "UF2");
    case A_DIR:     return false;
    default:        return true;
    }
}

const char* hint(uint8_t accept) {
    switch (accept) {
    case A_DSK_DIR: return "A DSK image or a folder";
    case A_MZQ_DIR: return "An MZQ image or a folder";
    case A_MZF:     return "An MZF program";
    case A_RUN:     return "A program or a disk image";
    case A_UF2:     return "A firmware file (.uf2)";
    case A_DIR:     return "A folder";
    default:        return "Any file";
    }
}

const char* special(uint8_t accept, unsigned i) {
    static const char* const boot[] = { "@menu", "@explorer", nullptr };
    static const char* const run[] = { "@menu", "@explorer", "@setup", "@basic", nullptr };
    const char* const* l = accept == A_MZF ? boot : accept == A_RUN ? run : nullptr;
    if (!l) return nullptr;
    for (unsigned k = 0; k <= i; k++) if (!l[k]) return nullptr;
    return l[i];
}

// "..", directories, files; then the name without case (case only to keep
// the order total: FAT has no two names that differ by case alone)
static int cmp(uint8_t ka, const char* a, uint8_t kb, const char* b) {
    if (ka != kb) return ka < kb ? -1 : 1;
    const int c = strcasecmp(a, b);
    return c ? c : strcmp(a, b);
}

void Window::start(uint8_t* b, uint8_t m, uint8_t kind, const char* name) {
    buf = b;
    mode = m;
    akind = kind;
    count = 0;
    flags = 0;
    before = 0;
    hidden = 0;
    strncpy(anchor, name, NAME_LEN);
    anchor[NAME_LEN] = 0;
}

// "  512", " 9216", "  14K", "1024K", "  12M"
static void size_text(char* o, uint8_t kind, const char* name, uint32_t size) {
    if (kind != K_FILE || name[0] == '@' || name[0] == '<') o[0] = 0;      // a special value is no file
    else if (size < 10000) snprintf(o, 6, "%5lu", (unsigned long)size);
    else if (size < 10000UL * 1024) snprintf(o, 6, "%4luK", (unsigned long)(size / 1024));
    else snprintf(o, 6, "%4luM", (unsigned long)(size / (1024UL * 1024)));
}

void Window::offer(uint8_t kind, const char* name, uint32_t size) {
    const bool back = mode == M_BEFORE || mode == M_LAST;
    if (mode == M_FIND) {
        // the first name (in list order) that begins with the anchor text
        if (kind == K_UP || strncasecmp(name, anchor, strlen(anchor)) != 0) return;
    } else if (mode != M_FIRST && mode != M_LAST) {
        // the anchor without case (an ini value may spell it differently)
        const int c = kind != akind ? (kind < akind ? -1 : 1) : strcasecmp(name, anchor);
        const bool in = mode == M_AFTER ? c > 0 : mode == M_AT ? c >= 0 : c < 0;
        if (!in) { flags |= back ? H_NEXT : H_PREV; return; }
    }
    if (back) before++;
    // its place among the kept ones (ascending)
    unsigned at = count;
    while (at && cmp(kind, name, buf[at * REC_SIZE], reinterpret_cast<const char*>(buf + at * REC_SIZE + 7)) < 0) at--;
    if (count == WIN) {
        if (back) {
            // the largest are kept: the smallest goes
            flags |= H_PREV;
            if (at == 0) return;
            memmove(buf + REC_SIZE, buf + 2 * REC_SIZE, (at - 1) * REC_SIZE);
            at--;
        } else {
            flags |= H_NEXT;
            if (at == WIN) return;
            memmove(buf + (at + 2) * REC_SIZE, buf + (at + 1) * REC_SIZE, (WIN - 1 - at) * REC_SIZE);
        }
    } else {
        memmove(buf + (at + 2) * REC_SIZE, buf + (at + 1) * REC_SIZE, (count - at) * REC_SIZE);
        count++;
    }
    uint8_t* r = buf + (at + 1) * REC_SIZE;
    memset(r, 0, REC_SIZE);
    r[0] = kind;
    size_text(reinterpret_cast<char*>(r + 1), kind, name, size);
    strncpy(reinterpret_cast<char*>(r + 7), name, NAME_LEN);
}

void Window::finish(uint8_t accept, uint8_t sel) {
    memset(buf, 0, REC_SIZE);
    buf[0] = VERSION;
    buf[1] = flags | (dirs_ok(accept) ? H_DIRS : 0);
    buf[2] = count;
    buf[3] = sel < count ? sel : 0;
    strncpy(reinterpret_cast<char*>(buf + 4), hint(accept), 28);
    if (hidden) snprintf(reinterpret_cast<char*>(buf + 33), 29, "%u not shown: path too long", (unsigned)hidden);
}

}  // namespace pick
