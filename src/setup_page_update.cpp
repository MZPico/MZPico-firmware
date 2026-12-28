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
    if (!name[0]) return true;

    const char* v = now.version[0] ? now.version : "dev";
    line("New", v, sink, user);
    line("Signature", "none", sink, user);
    f = &form::blank(form::W_ACTION);
    strcpy(f->text, "Install");
    strcpy(f->key, "install");
    if (now.unsaved) {
        f->flags = form::F_DIM | form::F_LOCK;
        strcpy(f->edit, "Save or discard first: Exit");
        strcpy(f->line1, "Setup has unsaved changes");
    } else {
        strcpy(f->edit, "Unsigned file! Install? Y/N");
        strcpy(f->line1, "Only install files you trust");
        strcpy(f->line2, "Settings and flash:/ stay");
    }
    sink(*f, user);
    return true;
}

}  // namespace updpage
