#pragma once
// The programs inside the firmware: "@menu", "@explorer", "@setup", "@basic".
// The headers are generated (scripts/gen_mzf_array.py) and give, per image,
// emb_<name>_data (what is in flash), emb_<name>_size (bytes as served) and
// emb_<name>_packed (unpack with src/inflate.c, #73).
#include <cstdint>
#include <cstring>

#include "emb_basic.hpp"
#include "emb_explorer.hpp"
#include "emb_menu.hpp"
#include "emb_setup.hpp"

struct EmbeddedImage {
    const char* name;       // "@menu"
    const uint8_t* data;    // in flash
    uint32_t stored;        // bytes in flash
    uint32_t size;          // bytes of the image
    bool packed;
};

inline constexpr EmbeddedImage EMBEDDED_IMAGES[] = {
    {"@menu", emb_menu_data, sizeof(emb_menu_data), emb_menu_size, emb_menu_packed},
    {"@explorer", emb_explorer_data, sizeof(emb_explorer_data), emb_explorer_size, emb_explorer_packed},
    {"@setup", emb_setup_data, sizeof(emb_setup_data), emb_setup_size, emb_setup_packed},
    {"@basic", emb_basic_data, sizeof(emb_basic_data), emb_basic_size, emb_basic_packed},
};

inline const EmbeddedImage* embedded_find(const char* name) {
    for (const auto& e : EMBEDDED_IMAGES)
        if (!strcmp(e.name, name)) return &e;
    return nullptr;
}
