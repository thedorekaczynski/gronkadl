#include "game/heroes.h"
#include <cctype>
#include <cstring>

namespace gk::game::heroes {
namespace {
using HeroName = Name;
// The game's own table: {"atlas", "Abrams"}, ... (tools/game_art.py writes it).
#include "game/hero_names.generated.h"

// Model folders that are neither the internal name nor the display name.
// Every one was read out of pak01_dir.vpk.
const Name kAliases[] = {
    {"digger", "krill"},        // Mo & Krill
    {"geist", "ghost"},         // Lady Geist
    {"archer", "orion"},        // Grey Talon
    {"engineer", "forge"},      // McGinnis
    {"gen_man", "genericperson"},
    {"detective", "atlas"},     // atlas_detective, once the prefix is trimmed
};

// Models a hero can be wearing: CCitadel_Modifier_AnimalCurse's rabbit and
// modifier_baba_hex's pigeon (m_CursedModel in their VData).
const Name kForms[] = {
    {"rabbit", "Bunny"},
    {"baba_pigeon_transform", "Pigeon"},
};

void copy(char* out, size_t n, const char* s) {
    if (!n) return;
    size_t i = 0;
    for (; s[i] && i + 1 < n; ++i) out[i] = s[i];
    out[i] = 0;
}

// "Grey Talon" -> grey_talon: how folders that use the display name spell it.
void normalise(const char* s, char* out, size_t n) {
    size_t k = 0;
    bool sep = false;
    for (; *s && k + 1 < n; ++s) {
        const char c = (char)tolower((unsigned char)*s);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            if (sep && k && k + 1 < n) out[k++] = '_';
            sep = false;
            if (k + 1 < n) out[k++] = c;
        } else sep = true;
    }
    out[k] = 0;
}

const char* form_of(const char* code) {
    for (const Name& f : kForms) if (!strcmp(f.code, code)) return f.name;
    return nullptr;
}

const char* exact(const char* code) {
    for (const Name& h : kHeroes) if (!strcmp(h.code, code)) return h.name;
    char nd[48];
    for (const Name& h : kHeroes) {
        normalise(h.name, nd, sizeof nd);
        if (!strcmp(nd, code)) return h.name;
    }
    for (const Name& a : kAliases)
        if (!strcmp(a.code, code))
            for (const Name& h : kHeroes) if (!strcmp(h.code, a.name)) return h.name;
    return nullptr;
}

// Whole, then "_x" peeled off the end (revisions, skins), then off the front.
const char* resolve(const char* code) {
    if (const char* n = exact(code)) return n;
    char buf[64];
    copy(buf, sizeof buf, code);
    while (char* u = strrchr(buf, '_')) {
        *u = 0;
        if (const char* n = exact(buf)) return n;
    }
    for (const char* s = code; (s = strchr(s, '_')) != nullptr;) {
        ++s;
        if (const char* n = exact(s)) return n;
    }
    return nullptr;
}

// The folder after "heroes*" ("heroes", "heroes_wip", ...), else the file's
// own name; lowercase, without a "hero_" prefix.
bool segment(const char* path, char* out, size_t n) {
    char lc[260];
    size_t len = 0;
    for (; path[len] && len + 1 < sizeof lc; ++len) lc[len] = path[len] == '\\' ? '/' : (char)tolower((unsigned char)path[len]);
    lc[len] = 0;
    const char* seg = nullptr;
    if (const char* h = strstr(lc, "heroes"))
        if (const char* slash = strchr(h, '/')) seg = slash + 1;
    if (!seg) { const char* s = strrchr(lc, '/'); seg = s ? s + 1 : lc; }
    size_t k = 0;
    while (seg[k] && seg[k] != '/' && seg[k] != '.' && k + 1 < n) { out[k] = seg[k]; ++k; }
    out[k] = 0;
    if (!strncmp(out, "hero_", 5)) memmove(out, out + 5, strlen(out + 5) + 1);
    return out[0] != 0;
}

// The file name without folders or extension, lowercase.
bool stem(const char* path, char* out, size_t n) {
    const char* start = path;
    for (const char* c = path; *c; ++c) if (*c == '/' || *c == '\\') start = c + 1;
    size_t k = 0;
    while (start[k] && start[k] != '.' && k + 1 < n) { out[k] = (char)tolower((unsigned char)start[k]); ++k; }
    out[k] = 0;
    return out[0] != 0;
}

// some_hero -> Some Hero, for a roster addition the table doesn't know yet.
void prettify(char* s) {
    bool up = true;
    for (char* c = s; *c; ++c) {
        if (*c == '_' || *c == '-') { *c = ' '; up = true; continue; }
        if (up) *c = (char)toupper((unsigned char)*c);
        up = false;
    }
}
} // namespace

bool name_of(const char* path, char* out, size_t n, bool* known, bool* form) {
    if (known) *known = false;
    if (form) *form = false;
    char seg[64], st[64];
    if (!path || !*path || !segment(path, seg, sizeof seg)) return false;
    // The file first: a form inside its wearer's own folder (Baba's pigeon).
    const char* f = stem(path, st, sizeof st) && strcmp(st, seg) ? form_of(st) : nullptr;
    if (!f) f = form_of(seg);
    if (f) {
        if (form) *form = true;
        if (known) *known = true;
        copy(out, n, f);
        return true;
    }
    if (const char* h = resolve(seg)) {
        if (known) *known = true;
        copy(out, n, h);
        return true;
    }
    prettify(seg);
    copy(out, n, seg);
    return true;
}

const Name* table(size_t* count) {
    *count = sizeof kHeroes / sizeof kHeroes[0];
    return kHeroes;
}

} // namespace gk::game::heroes
