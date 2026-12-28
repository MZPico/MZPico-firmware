// The Setup page "update": see setup_page_update.hpp.
#include "setup_page_update.hpp"
#include "setup_form_int.hpp"
#include "setup_picker.hpp"
#include <stdio.h>
#include <string.h>

namespace updpage {

const char PAGE[] = "update";
State now;

static void line(const char* label, const char* value, form::Sink sink, void* user) {
    form::Field& f = form::blank(form::W_INFO);
    form::two_col(f.text, label, 10, value);
    sink(f, user);
}

bool build(form::Header& h, form::Sink sink, void* user) {
    memset(&h, 0, sizeof(h));
    h.flags = form::PF_LIST;
    strcpy(h.title, "Update the firmware");
    if (!sink) return true;
    const char* name = strrchr(now.file, '/');
    name = name ? name + 1 : now.file;

    form::Field* f = &form::blank(form::W_FILE);
    form::two_col(f->text, "File", 10, name[0] ? name : "pick...");
    strcpy(f->key, "file");
    // the picker starts where the value is: on the SD card in any case
    snprintf(f->edit, sizeof(f->edit), "%s", now.file[0] ? now.file : "sd:/");
    f->flags = form::F_EMPTY | (now.file[0] ? form::F_SET : 0);
    f->aux[0] = pick::A_UF2;
    if (now.sd) {
        strcpy(f->line1, "Copy the .uf2 for this board");
        strcpy(f->line2, "to the SD card, pick it here");
    } else {
        f->flags = form::F_LOCK;
        strcpy(f->edit, "No SD card");
        strcpy(f->line1, f->edit);
    }
    sink(*f, user);
    line("Running", now.running[0] ? now.running : "dev", sink, user);

    if (now.wifi) {
        f = &form::blank(form::W_ACTION);
        form::two_col(f->text, "Latest", 10, now.latest[0] ? now.latest : "look for it...");
        strcpy(f->key, "latest");
        strcpy(f->line1, "Asks api.mzpico.com");
        if (now.latest[0]) strcpy(f->line2, now.newer ? "This is a newer version" : "Yours is up to date");
        sink(*f, user);
        // not offered again for the file that is there already
        if (now.newer && !(name[0] && now.signature == fwsig::GOOD && !strcmp(now.version, now.latest))) {
            f = &form::blank(form::W_ACTION);
            strcpy(f->text, "Download");
            strcpy(f->key, "download");
            if (!now.keys) {
                f->flags = form::F_DIM | form::F_LOCK;
                strcpy(f->edit, "Not in this build: no key");
                strcpy(f->line1, "It cannot check signatures");
            } else if (!now.sd) {
                f->flags = form::F_DIM | form::F_LOCK;
                strcpy(f->edit, "No SD card");
                strcpy(f->line1, "It needs an SD card");
            } else {
                strcpy(f->edit, "Download it? Y/N");
                strcpy(f->line1, "Onto the SD card and checked");
                strcpy(f->line2, "ESC stops. Installs nothing");
            }
            sink(*f, user);
        }
    }
    if (!name[0]) return true;

    static const char* const SIG[] = { "none", "good", "NOT VALID", "not checked" };
    static const char* const ASK[] = { "Unsigned file! Install? Y/N", "Install this version? Y/N", "Bad signature! Install? Y/N", "Not checked! Install? Y/N" };
    const unsigned g = now.signature <= fwsig::NO_KEY ? now.signature : fwsig::BAD;
    const char* v = now.version[0] ? now.version : "dev";
    line("New", v, sink, user);
    line("Signature", SIG[g], sink, user);
    f = &form::blank(form::W_ACTION);
    strcpy(f->text, "Install");
    strcpy(f->key, "install");
    if (now.unsaved) {
        f->flags = form::F_DIM | form::F_LOCK;
        strcpy(f->edit, "Save or discard first: Exit");
        strcpy(f->line1, "Setup has unsaved changes");
    } else {
        strcpy(f->edit, ASK[g]);
        strcpy(f->line1, g == fwsig::GOOD ? "Signed by the MZPico project" :
                         g == fwsig::BAD ? "Changed, or not from MZPico" : "Only install files you trust");
        strcpy(f->line2, "Settings and flash:/ stay");
    }
    sink(*f, user);
    return true;
}

struct Find { const char* key; uint8_t n, at; };
static void find(const form::Field& f, void* user) {
    Find& x = *static_cast<Find*>(user);
    if (!strcmp(f.key, x.key)) x.at = x.n;
    x.n++;
}
uint8_t row_of(const char* key) {
    form::Header h;
    Find x = { key, 0, 0 };
    build(h, find, &x);
    return x.at;
}

}  // namespace updpage
