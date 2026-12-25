#pragma once
// iniparser stand-in. The unicard sim passes no dictionary (defaults);
// tests/sound_levels fills `ints` ("section:key" -> value), tests/sram_probe
// `strs` (text, read the way iniparser does: booleans by their first
// character, ints by strtol)
#include <cstdlib>
#include <map>
#include <string>
typedef struct _dictionary_ { std::map<std::string, int> ints; std::map<std::string, std::string> strs; } dictionary;
inline const char* iniparser_getstring(dictionary* d, const char* k, const char* def) {
    if (!d) return def;
    auto it = d->strs.find(k);
    return it == d->strs.end() ? def : it->second.c_str();
}
inline int iniparser_getboolean(dictionary* d, const char* k, int def) {
    if (!d) return def;
    auto it = d->strs.find(k);
    const char c = it == d->strs.end() || it->second.empty() ? 0 : it->second[0];
    if (c == 'y' || c == 'Y' || c == '1' || c == 't' || c == 'T') return 1;
    if (c == 'n' || c == 'N' || c == '0' || c == 'f' || c == 'F') return 0;
    return def;
}
inline int iniparser_getint(dictionary* d, const char* k, int def) {
    if (!d) return def;
    auto it = d->ints.find(k);
    if (it != d->ints.end()) return it->second;
    auto is = d->strs.find(k);
    return is == d->strs.end() ? def : (int)strtol(is->second.c_str(), nullptr, 0);
}
