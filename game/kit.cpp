#include "game/kit.h"
#include <cstring>

#include "game/kit.generated.h"   // namespace gk::game::kit::data: the tables

namespace gk::game::kit {

std::span<const Hero> heroes() { return data::kHeroes; }
std::span<const Ability> abilities() { return data::kAbilities; }
std::span<const Form> forms() { return {data::kForms, (size_t)data::kFormCount}; }

const Hero* hero(const char* code) {
    if (!code) return nullptr;
    for (const Hero& h : data::kHeroes) if (!strcmp(h.code, code)) return &h;
    return nullptr;
}
const Hero* hero_named(const char* name) {
    if (!name) return nullptr;
    for (const Hero& h : data::kHeroes) if (!_stricmp(h.name, name)) return &h;
    return nullptr;
}
const Hero* hero_by_id(int id) {
    if (id <= 0) return nullptr;
    for (const Hero& h : data::kHeroes) if (h.id == id) return &h;
    return nullptr;
}
const Ability* ability(const char* id) {
    if (!id || !*id) return nullptr;
    for (const Ability& a : data::kAbilities) if (!strcmp(a.id, id)) return &a;
    for (const Ability& a : items()) if (!strcmp(a.id, id)) return &a;
    return nullptr;
}
std::span<const Ability> items() { return {data::kItems, (size_t)data::kItemCount}; }
const Mark* mark(const char* name) {
    if (!name) return nullptr;
    for (int i = 0; i < data::kMarkCount; ++i) if (!strcmp(data::kMarks[i].name, name)) return &data::kMarks[i];
    return nullptr;
}
std::span<const Ability> kit_of(const Hero& h) { return {data::kAbilities + h.first, h.count}; }
std::span<const Form> forms_of(const Hero& h) { return {data::kForms + h.form_first, h.form_count}; }
const Ability* signature(const Hero& h, int slot) {
    for (const Ability& a : kit_of(h)) if (a.form == 0 && a.slot == slot) return &a;
    return nullptr;
}
const Hero* owner(const Ability& a) { return hero(a.hero); }
int atlas_w() { return data::kAtlasW; }
int atlas_h() { return data::kAtlasH; }

} // namespace gk::game::kit
