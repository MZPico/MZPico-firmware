// The Setup page "Config": see setup_page_config.hpp.
#include "setup_page_config.hpp"
#include "setup_form_int.hpp"
#include <stdio.h>
#include <string.h>

namespace cfgpage {

const char PAGE[] = "Config";
State now;

// A row that loads whole settings: edit[] is the question the Z80 asks first
// ("" = none), or why it cannot (F_LOCK)
static void load_row(const char* key, const char* text, const char* line1, bool can, form::Sink sink, void* user) {
    form::Field& f = form::blank(form::W_ACTION);
    strcpy(f.text, text);
    strcpy(f.key, key);
    strcpy(f.line1, line1);
    strcpy(f.line2, "Takes effect at a restart");
    if (now.changes) strcpy(f.edit, "Replace your changes? Y/N");
    if (!can) {
        f.flags = form::F_DIM | form::F_LOCK;
        snprintf(f.edit, sizeof(f.edit), "No mzpico.bak on %s", place_name(now.used));
        strcpy(f.line1, f.edit);
        f.line2[0] = 0;
    }
    sink(f, user);
}

bool build(form::Header& h, form::Sink sink, void* user) {
    memset(&h, 0, sizeof(h));
    h.flags = form::PF_LIST;
    if (!sink) return true;
    const bool moves = now.target != now.used;
    form::Field* f = &form::blank(form::W_CHOICE);
    snprintf(f->text, sizeof(f->text), "%-21s%7s", "Settings stored on", place_name(now.target));
    strcpy(f->key, "place");
    if (moves) {
        snprintf(f->line1, sizeof(f->line1), "Until you save: %s", place_name(now.used));
        strcpy(f->line2, now.used == SD ? "The sd:/ ini becomes a .bak" : "The flash:/ ini stays there");
    } else {
        snprintf(f->line1, sizeof(f->line1), "%smzpico.ini", place_name(now.used));
        if (now.other_there) snprintf(f->line2, sizeof(f->line2), "CR: %s", place_name(now.used == SD ? FLASH : SD));
        else {
            f->flags = form::F_LOCK;
            strcpy(f->edit, now.used == SD ? "flash:/ cannot be used" : "No SD card");
            strcpy(f->line2, f->edit);
        }
    }
    sink(*f, user);
    char from[29];
    snprintf(from, sizeof(from), "From %smzpico.bak", place_name(now.used));
    load_row("previous", "Load previous settings", from, now.previous, sink, user);
    load_row("default", "Load default settings", "The WiFi network is kept", true, sink, user);
    f = &form::blank(form::W_ACTION);
    strcpy(f->text, "Check for problems");
    strcpy(f->key, "check");
    strcpy(f->line1, "Unsaved changes included");
    strcpy(f->line2, "Nothing is changed");
    sink(*f, user);
    return true;
}

}  // namespace cfgpage
