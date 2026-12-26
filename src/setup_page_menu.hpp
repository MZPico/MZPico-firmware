#pragma once
// The Settings page "Menu" (issue #29): the boot menu's own entries - the
// key_<c>=<name>|<what it starts> lines of [menu] - and what starts at
// power-on ([sramdisk] image). Two forms of setup_form.hpp:
//
//   "Menu"         one link row per entry in file order (the order the menu
//                  shows them): key, name, a short form of the target; then
//                  "Add an entry..." (a W_FILE row: the picker, class A_RUN)
//                  and "At power-on" (a W_FILE row, class A_MZF).
//                  SET key "+"  value = the target: adds an entry on a free
//                               key, named after the file; the answer's
//                               name[] is the entry's page, which the Z80
//                               opens
//                  SET key "menu=<ini key>", ACT_DEFAULT: removes the entry
//                  SET key "power": [sramdisk] image ("" / ACT_DEFAULT /
//                               "@menu" = the key goes: the boot menu)
//   "menu=<ini key>"  one entry: rows "Key", "Name", "Starts", then "Move
//                  up" and "Move down" (W_CHOICE: CR = ACT_NEXT), which swap
//                  its line with the neighbour's (issue #44, ini_move.hpp);
//                  the title shows its place ("2nd of 5"). A new key renames
//                  the line where it stands. An entry that is gone (its key
//                  was changed) is an empty page: the Z80 falls back to the
//                  list.
//
// The rules are the menu program's (manager menu.c): the key is the
// character after "key_", upper case; F Q C M are its built-in entries and
// win over an ini entry; an ini key_s takes the S key and Settings is then
// not in the menu - this page does not write one. 13 entries fit (18 menu
// items: F Q C M, 13, Settings), a name holds 24 characters, and
// name|target must fit GETCONFIG's 63.
//
// Writes go through the SETCONFIG path (UnicardDevice::applyConfig) or, for
// a move and a key change, UnicardDevice::moveConfig; both also update the
// in-memory [menu] GETCONFIG serves: the boot menu shows a change the next
// time it starts - ESC from Settings is enough.
#include "setup_form.hpp"

namespace form {
namespace menu_page {

extern const char LIST[];              // "Menu": the page's name and its label in the page list

constexpr unsigned MAX_ENTRIES = 13;   // [menu] entries the menu program shows
constexpr unsigned NAME_MAX = 24;      // menu.c: MAX_MENU_DESCRIPTION_LENGTH - 1
constexpr unsigned VALUE_MAX = 63;     // name|target: GETCONFIG's value[64]

bool is_page(const char* page);
bool build(const Ctx& c, const char* page, Header& h, Sink sink, void* user);
bool plan(const Ctx& c, const char* page, uint8_t act, const char* key, const char* value, Plan& p);

}  // namespace menu_page
}  // namespace form
