#pragma once
// iniparser stand-in. The unicard sim passes no dictionary (defaults);
// tests/sound_levels fills `ints` ("section:key" -> value)
#include <map>
#include <string>
typedef struct _dictionary_ { std::map<std::string, int> ints; } dictionary;
inline const char* iniparser_getstring(dictionary*, const char*, const char* def) { return def; }
inline int iniparser_getboolean(dictionary*, const char*, int def) { return def; }
inline int iniparser_getint(dictionary* d, const char* k, int def) {
    if (!d) return def;
    auto it = d->ints.find(k);
    return it == d->ints.end() ? def : it->second;
}
