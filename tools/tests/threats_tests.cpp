// game/threats: the table tools/threats.py writes, against the kit and the
// engine's name token; and the RTTI base check the roster finds every
// ability projectile by, over the installed client's own classes.
#include "features/parry/logic.h"
#include "game/items.h"
#include "game/kit.h"
#include "game/modifiers.h"
#include "game/properties.h"
#include "game/roster.h"
#include "game/threats.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstring>
#include <set>
#include <string>

using namespace gk;
using namespace gk::test;
namespace th = gk::game::threats;

namespace {
bool about(float a, float b, float tol = .01f) { return std::fabs(a - b) <= tol; }
}

GK_SIM_TEST(105, "threats: one row for every kit ability, each id the engine's token of its name") {
    int count = 0;
    const th::Threat* t = th::all(count);
    check(count > 100, "the table is there", "%d rows", count);
    int wrong = 0;
    const char* first = "";
    std::set<std::string> ids;
    for (int i = 0; i < count; ++i) {
        if (game::properties::ability_id(t[i].id) != t[i].token && !wrong++) first = t[i].id;
        ids.insert(t[i].id);
    }
    check(wrong == 0, "every token matches", "%d wrong, the first %s", wrong, first);
    check((int)ids.size() == count, "ids are unique");
    int missing = 0;
    const char* first_missing = "";
    for (const game::kit::Ability& a : game::kit::abilities())
        if (!th::by_id(a.id) && !missing++) first_missing = a.id;
    check(missing == 0, "every kit ability has a row", "%d missing, the first %s", missing, first_missing);
    const th::Threat* lift = th::by_id("citadel_ability_psychic_lift");
    check(lift && th::by_token(lift->token) == lift, "by token finds the same row");
    check(!th::by_id("not_an_ability") && !th::by_token(0), "an unknown name or token finds nothing");
}

GK_SIM_TEST(105, "threats: owner movement stays in the shop and out of the dodge list") {
    for (const char* id : {"upgrade_rocket_booster", "upgrade_magic_carpet", "upgrade_warp_stone"}) {
        const auto* item = game::items::by_name(id);
        check(item && item->active && item->sold && game::kit::ability(id), "shop and icon still available", "%s", id);
        check(!th::by_id(id) && !th::by_token(game::properties::ability_id(id)),
              "no threat by name or saved selection token", "%s", id);
    }
    const auto* strike = th::by_id("upgrade_phantom_strike");
    check(strike && strike->delivery == th::Delivery::Unit && strike->has(th::Flag::Movement) &&
          strike->does(th::Effect::Disarm), "Phantom Strike still disarms an enemy");
}

GK_SIM_TEST(105, "threats: Broker effects belong to the correct phase and recipient") {
    if (const auto* nap = game::items::by_name("upgrade_long_winters_nap"))
        check(nap->active && game::kit::ability(nap->name) && !th::by_id(nap->name),
              "an enemy check on waking does not send sleep to that enemy");
    if (const auto* drop = th::by_id("upgrade_icicle_drop"))
        check(about(drop->after, 1.f) && drop->does(th::Effect::Immobilize) && drop->spot(),
              "the impact delay lands at the cast's ground point");
    if (const auto* snare = th::by_id("upgrade_christmas_snare"))
        check(snare->does(th::Effect::Tether), "Christmas Snare tethers");
    if (const auto* sweater = th::by_id("upgrade_ugly_sweater"))
        check(sweater->does(th::Effect::Immobilize) && !sweater->does(th::Effect::NoMovement),
              "the wearer's silence on movement abilities stays with the wearer");
}

GK_SIM_TEST(105, "threats: the rows read as the game's data says") {
    // Wraith's Telekinesis: on the hero picked as the cast starts, when its
    // 0.45 s delay ends (the server's code; its data's tracking projectile is
    // the trail), 10 m, a stun; invulnerability stops it.
    const th::Threat* lift = th::by_id("citadel_ability_psychic_lift");
    check(lift && lift->delivery == th::Delivery::Unit, "Telekinesis lands on the hero it picked");
    if (lift) {
        check(about(lift->delay, .45f) && about(lift->channel, 1.25f) && lift->after == 0, "its delay and channel",
              "%.2f %.2f", lift->delay, lift->channel);
        check(about(lift->range, 393.7f, .5f), "its reach", "%.1f", lift->range);
        check(lift->does(th::Effect::Stun) && lift->has(th::Flag::Ultimate), "it stuns, an ultimate");
        check(!lift->through_invulnerable(), "invulnerability stops it");
    }
    // Knockdown, an item: on a hero picked within 45 m, its stun 2 s after.
    const th::Threat* knock = th::by_id("upgrade_target_stun");
    check(knock && knock->has(th::Flag::Item) && knock->delivery == th::Delivery::Unit &&
              knock->does(th::Effect::Stun) && about(knock->after, 2) && about(knock->range, 45 * 39.37f, .5f),
          "Knockdown: an item, its stun 2 s after the cast", "%.2f", knock ? knock->after : -1);
    // A passive item reaches no one, so it has no row.
    check(!th::by_id("upgrade_high_velocity_mag"), "a passive item has no row");
    // Silence Wave: its silence is set by its modifier's class, with no state
    // mask in the data.
    const th::Threat* wave = th::by_id("upgrade_targeted_silence");
    check(wave && wave->has(th::Flag::Item) && wave->delivery == th::Delivery::Projectile &&
              wave->does(th::Effect::Silence) && about(wave->speed, 2200),
          "Silence Wave: an item's projectile that silences");
    // Lash's Death Slam: a lock-on, channelled.
    const th::Threat* slam = th::by_id("citadel_ability_lash_ultimate");
    check(slam && slam->delivery == th::Delivery::LockOn && slam->has(th::Flag::Channelled), "Death Slam locks on");
    // Haze's Sleep Dagger: a bullet that puts you to sleep.
    const th::Threat* dagger = th::by_id("ability_sleep_dagger");
    check(dagger && dagger->delivery == th::Delivery::Bullet && dagger->does(th::Effect::Sleep) &&
              about(dagger->speed, 3500) && about(dagger->size, 24.5f),
          "Sleep Dagger flies as a bullet and sleeps");
    // Abrams' Seismic Impact: he leaps, a stun around his landing.
    const th::Threat* leap = th::by_id("citadel_ability_bull_leap");
    check(leap && leap->has(th::Flag::Movement) && leap->does(th::Effect::Stun), "Seismic Impact leaps and stuns");
    // Haze's Bullet Dance goes through invulnerability.
    const th::Threat* dance = th::by_id("ability_bullet_flurry");
    check(dance && dance->through_invulnerable(), "Bullet Dance goes through invulnerability");
    // Yamato's Power Slash: along her aim after 1.4 s, 22 m.
    const th::Threat* slash = th::by_id("citadel_ability_power_slash");
    check(slash && slash->delivery == th::Delivery::Aimed && about(slash->delay, 1.4f) &&
              about(slash->range, 22 * 39.37f, .5f),
          "Power Slash goes along her aim", "%.2f %.1f", slash ? slash->delay : 0, slash ? slash->range : 0);
    // Ivy's own ally tether is never used on an enemy.
    const th::Threat* tether = th::by_id("citadel_ability_tangotether");
    check(tether && tether->delivery == th::Delivery::None, "an ally-only ability threatens no one");
    char words[96];
    th::effect_names(th::Effect::Stun | th::Effect::Silence, words, sizeof words);
    check(!std::strcmp(words, "stun, silence"), "effects in plain words", "%s", words);
}

GK_TEST(105, "rtti_is: the installed client's projectile classes and their base") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const auto* nt = (const IMAGE_NT_HEADERS64*)(img.m.base + ((const IMAGE_DOS_HEADER*)img.m.base)->e_lfanew);
    const uintptr_t preferred = nt->OptionalHeader.ImageBase;
    // A stand-in object: its vtable's slot -1 holds the class's locator as
    // the loaded game would (the mapped image isn't relocated).
    struct Fake { uintptr_t col; uintptr_t slot0; };
    auto is = [&](const char* mangled, const char* base, bool& found) {
        found = false;
        const uintptr_t vt = mem::rtti_vtable(img.m, mangled, 0);
        if (!vt) return false;
        const uintptr_t col = mem::rv<uintptr_t>(vt - 8) - preferred + img.m.base;
        static Fake fake[8];
        static int next = 0;
        Fake& f = fake[next++ % 8];
        f = {col, 0};
        const uintptr_t vtable = (uintptr_t)&f.slot0;
        const uintptr_t object = (uintptr_t)&vtable;
        found = true;
        return mem::rtti_is(object, base);
    };
    bool found = false;
    const char* kBase = game::roster::kProjectileBase;
    check(is(".?AVC_Citadel_Projectile_Bebop_Hook@@", kBase, found) && found, "Bebop's hook is a projectile");
    check(is(".?AVC_CitadelProjectile@@", kBase, found) && found, "the base itself");
    check(is(".?AVC_Citadel_Projectile_Guided_Arrow@@", kBase, found) && found, "the owl is one too");
    const bool tracked = is(".?AVC_CitadelTrackedProjectile@@", kBase, found);
    check(found, "the tracked projectile class is there", "tracked derives: %s", tracked ? "yes" : "no");
    check(!is(".?AVC_CitadelPlayerPawn@@", kBase, found) && found, "a hero isn't");
    check(!is(".?AVC_Citadel_Projectile_Bebop_Hook@@", "C_CitadelProjectil", found), "a name's prefix isn't a match");
    check(!mem::rtti_is(0, kBase) && !mem::rtti_is(img.m.base, ""), "nothing for a null object or an empty name");
}

GK_TEST(105, "timed: every timer class read from a pawn is a class in the installed client") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    int n = 0;
    const auto* classes = game::modifiers::timer_classes(n);
    check(n > 0, "the list has classes");
    for (int i = 0; i < n; ++i) {
        const std::string rtti = std::string(".?AV") + classes[i].cls + "@@";
        check(mem::rtti_vtable(img.m, rtti.c_str()) != 0, "the timer's class", "%s", classes[i].cls);
        const auto* t = th::by_id(classes[i].id);
        check(t && t->timed(), "a timed threat names it", "%s", classes[i].id);
    }
}

GK_TEST(105, "parry: Naptime's gaze modifier is a class in the installed client") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const std::string rtti = std::string(".?AV") + parry::kGazeModifier + "@@";
    check(mem::rtti_vtable(img.m, rtti.c_str()) != 0, "the gaze's modifier class", "%s", parry::kGazeModifier);
    const auto* nap = th::by_id("ability_familiar_ability01");
    check(nap && nap->spell_blockable() && !nap->through_invulnerable() && nap->does(th::Effect::Sleep),
          "the data keeps its sleep an ordinary debuff a spell block refuses");
}
