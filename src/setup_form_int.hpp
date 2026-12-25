#pragma once
// Internal to the Settings forms: what setup_form.cpp and the pages in
// files of their own (setup_page_*.cpp) share. Defined in setup_form.cpp.
#include "setup_form.hpp"
#include <stddef.h>

namespace form {

constexpr unsigned PAGE_W = 28;        // the page panel, in characters

// s into d, cut to n characters; d holds n + 1
void put(char* d, const char* s, size_t n);
// "name" padded to w (cut to w - 1: a gap always separates it), then t;
// o holds PAGE_W + 1
void two_col(char* o, const char* a, unsigned w, const char* t);
// The row being composed, zeroed: one Field for every page (one context,
// core 1; a sink packs the row before the next one is started)
Field& blank(uint8_t widget);
// OP_SET's "no": code 1 and the message (28 characters)
void refuse(Plan& p, const char* msg);
// iniparser_getboolean: only the first character counts; 2 = neither
int bool_of(const char* v);

}  // namespace form
