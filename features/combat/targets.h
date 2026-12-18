// features/combat/targets.h - who can be aimed at or clicked on, from the
// world snapshot, and where on each.
//
// Pure: a World, the eye and view angles in; candidates out, each with its
// point, its box and how far it is off the crosshair. Aim picks among them
// on the game's thread (with the command's own eye and angles); trigger
// tests the crosshair's ray against their boxes on the worker. The settings
// stay with the features: this takes a Filter.
#pragma once
#include "game/angles.h"
#include "game/world.h"
#include <cstdint>

namespace gk::combat {

enum class Kind : uint8_t { Hero, Trooper, Orb };
// Aim's point on a hero (aim.point). Troopers and orbs have one point.
enum Point : int { Head, Chest, Pelvis, Nearest };

struct Target {
    uint32_t handle = 0;
    Kind kind = Kind::Hero;
    int index = -1;              // in the world's hero[] or unit[]
    V3 point{};                  // where aim goes
    V3 lo{}, hi{};               // the collision box, world space
    float off = 0;               // degrees from the crosshair to `point`
    int health = 0;
    bool head = false;           // `point` is the head
    const char* name = "";       // the hero's name, "Trooper", "Soul orb"
};

// What a hero can't be hurt by right now, from their modifier states.
enum class Immune : uint8_t { Keep, Bullets, Spirit };

struct Filter {
    bool heroes = true, troopers = false, orbs = false;
    bool enemies_only = true;    // heroes and troopers; any orb can be taken
    Point point = Head;
    bool deny_head = false;      // the headshot limit's call: Head aims at the chest instead
    float half_fov = 180;        // degrees: anything farther off the crosshair is left out
    bool skip_invisible = false; // leave out a hero hidden from you (INVISIBLE_TO_ENEMY)
    Immune skip_immune = Immune::Keep;   // leave out a hero this can't hurt
    bool allies_only = false;
};

// Applied to weapon targeting only. Never change the player's saved filters.
inline void apply_clip(Filter& f, const game::LocalPlayer& me, bool automatic) {
    if (!automatic || me.clip == game::weapon::Clip::Normal) return;
    f.troopers = f.orbs = false;
    f.heroes = f.heroes && me.valid && me.health > 0 && !me.form && (me.team == 2 || me.team == 3) &&
               me.clip == game::weapon::Clip::Needles;
    f.allies_only = true;
    f.enemies_only = f.skip_invisible = false;
    f.skip_immune = Immune::Keep;
}

// A hero's states as the filter reads them. Each is false while the states
// are unknown: a hero is never left out on a guess.
// Bullets can't hurt them: INVULNERABLE, BULLET_INVULNERABLE, IGNORE_BULLETS,
// OUT_OF_GAME, NO_INCOMING_DAMAGE.
bool bullet_immune(const game::Hero& h);
// Abilities can't hurt them: INVULNERABLE, TECH_INVULNERABLE,
// TECH_DAMAGE_INVULNERABLE, TECH_UNTARGETABLE_BY_ENEMIES, OUT_OF_GAME,
// NO_INCOMING_DAMAGE.
bool spirit_immune(const game::Hero& h);
// Hidden from their enemies (INVISIBLE_TO_ENEMY).
bool invisible(const game::Hero& h);

// The live candidates: alive and being sent (not dormant), never the local
// player; a soul orb only once its window is open (game::rising). Line of
// sight is checked after, where a feature needs it (features/combat/sight.h).
// Returns how many were written to `out`.
int gather(const game::World& w, V3 eye, game::Angles view, const Filter& f, Target* out, int max);

// Keeps the roster finding the troopers and orbs `f` asks for: they are only
// looked for while something wants them (game/roster.h). Any thread; call
// it each time the filter is used.
void want(const Filter& f);

// Aim's point on a hero. Nearest: of the head, chest and pelvis, the one
// closest to the crosshair. `head`
// (optional) says whether the head was chosen.
V3 point_on(const game::Hero& h, Point p, V3 eye, game::Angles view, bool deny_head, bool* head = nullptr);

} // namespace gk::combat
