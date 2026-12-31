// The Setup page "Receive": see setup_page_receive.hpp.
#include "setup_page_receive.hpp"
#include "setup_form_int.hpp"
#include "setup_picker.hpp"
#include <stdio.h>
#include <string.h>

namespace rxpage {

const char PAGE[] = "Receive";
State now;

bool build(form::Header& h, form::Sink sink, void* user) {
    memset(&h, 0, sizeof(h));
    h.flags = form::PF_LIST;
    strcpy(h.title, "Files from a PC, over WiFi");
    if (!sink) return true;
    const bool up = now.ip[0] != 0;

    form::Field* f = &form::blank(form::W_INFO);
    if (up) snprintf(f->text, sizeof(f->text), "http://%u.%u.%u.%u", now.ip[0], now.ip[1], now.ip[2], now.ip[3]);
    else strcpy(f->text, "WiFi is not connected");
    strcpy(f->line1, "Open it in the PC's browser");
    sink(*f, user);

    // the name, where the PC knows such names (mDNS): a row of its own, seen
    // without the cursor on it. The row is there with WiFi down too: the
    // page's rows keep their numbers when WiFi comes or goes between two
    // commands of Setup (the list, then one row's details)
    f = &form::blank(form::W_INFO);
    if (up) {
        strcpy(f->text, "or http://mzpico.local");
        strcpy(f->line1, "The same, where the PC finds");
        strcpy(f->line2, "names ending in .local");
    } else {
        strcpy(f->text, "Connect on the WiFi page");
        f->flags = form::F_DIM;
    }
    sink(*f, user);

    f = &form::blank(form::W_FILE);
    form::two_col(f->text, "Into", 6, now.folder);
    strcpy(f->key, "into");
    snprintf(f->edit, sizeof(f->edit), "%s", now.folder);
    f->flags = form::F_EMPTY | form::F_SET;
    f->aux[0] = pick::A_DIR;
    strcpy(f->line1, "The folder the files go to");
    sink(*f, user);

    f = &form::blank(form::W_ACTION);
    strcpy(f->text, "Start");
    strcpy(f->key, "start");
    if (up) {
        strcpy(f->edit, "Receive files? Y/N");
        strcpy(f->line1, "Shows a code for the browser");
        strcpy(f->line2, "ESC ends it");
    } else {
        f->flags = form::F_DIM | form::F_LOCK;
        strcpy(f->edit, "WiFi is not connected");
        strcpy(f->line1, "See the WiFi page");
    }
    sink(*f, user);
    return true;
}

}  // namespace rxpage
