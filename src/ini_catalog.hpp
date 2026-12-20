#pragma once
// The ini keys the firmware reads, for the setup program's settings editor
// (unicard INI 0x9F, modes 0 and 1). Keep this table in step with the
// readConfig() functions: a key missing here still works, but the editor
// only offers it as a raw key/value pair.
#include <stdint.h>

enum IniType : uint8_t {
    INI_STRING = 0, INI_BOOL = 1, INI_INT = 2, INI_CHOICE = 3, INI_PATH = 4, INI_PORT = 5
};

struct IniSection {
    const char* name;     // ini section type (an instance may add digits: fdc2)
    uint8_t board;        // 0 every board, 1 Deluxe only, 2 Pico W only
    uint8_t device;       // 1: a device - enabled/base_port/... apply
    const char* desc;     // <= 19 characters (shown beside the name)
};

struct IniKey {
    const char* sec;      // section type; "*" = every device, "cow" = ramdisk + pico_rd
    const char* key;
    uint8_t type;         // IniType
    int32_t min, max;     // INI_INT / INI_PORT range
    const char* dflt;     // what the firmware uses when the key is omitted ("" = none)
    const char* choices;  // INI_CHOICE: "a|b|c"; "auto" = omit the key
    const char* desc;     // <= 28 characters
};

int ini_section_count();
const IniSection& ini_section(int i);
int ini_key_count();
const IniKey& ini_key(int i);
// i-th catalog key that applies to a section type, nullptr past the end
const IniKey* ini_key_for(const char* type, int i);
// The section table entry for a type name (digits already stripped), or nullptr
const IniSection* ini_section_find(const char* type);
// Is the section type usable on this firmware build (board/W filter)
bool ini_section_supported(const IniSection& s);
