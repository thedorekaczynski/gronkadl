#include "features/aim/settings.h"
#include "features/aim/feel.h"
#include "features/parry/settings.h"
#include "platform/binds.h"
#include "platform/config.h"
#include "tools/tests/test.h"
#include <filesystem>
#include <fstream>

using namespace gk;
using namespace gk::test;

namespace {
cfg::Bool first{"test.first", "First", false};
cfg::Bool second{"test.second", "Second", false};
cfg::Int amount{"test.amount", "Amount", 10};
cfg::Float ratio{"test.ratio", "Ratio", .5f};
bool key_e(int key) { return key == 'E'; }
}

GK_TEST(180, "profiles: pSilent remembers each hit chance") {
    config::set_folder((folder() + "/profiles").c_str());
    aim::legit_chance.reset();
    aim::aggressive_chance.reset();
    // At the cap, so the default is one a player without Unsafe mode can pick.
    check(aim::legit_chance == aim::kSafeHitChance && aim::aggressive_chance == aim::kSafeHitChance,
          "both profiles start at the same hit chance, the most without Unsafe mode");
    aim::profile.set(aim::Legit);
    aim::hit_chance(aim::profile).set(39);
    const auto legit = aim::feel_of(aim::smoothing_for(aim::profile), false);
    check(legit.smooth, "Legit eases in");
    aim::profile.set(aim::Aggressive);
    aim::hit_chance(aim::profile).set(94);
    const auto aggressive = aim::feel_of(aim::smoothing_for(aim::profile), true);
    check(!aggressive.smooth, "Aggressive stays direct even with Human hand enabled");
    aim::profile.set(aim::Legit);
    check(aim::hit_chance(aim::profile) == 39, "switching back restores the edited value");
    check(config::save("chance"), "saved both percentages");
    aim::profile.reset();
    aim::legit_chance.reset();
    aim::aggressive_chance.reset();
    check(config::load("chance") && aim::profile == aim::Legit && aim::hit_chance(aim::profile).get() == 39,
          "loaded the selected profile and percentage");
    aim::profile.set(aim::Aggressive);
    check(aim::hit_chance(aim::profile).get() == 94, "the other percentage survived too");
    const auto path = folder() + "/profiles/configs/legacy-aim.json";
    std::ofstream(path) << R"({"settings":{"aim.smoothing":65}})";
    check(config::load("legacy-aim") && aim::profile == aim::Legit && aim::hit_chance(aim::profile) == aim::kSafeHitChance,
          "legacy smoothing doesn't become a hit chance");
    std::ofstream(path) << R"({"settings":{"aim.smoothing":0}})";
    check(config::load("legacy-aim") && aim::profile == aim::Aggressive, "legacy direct aim stays direct");
    std::ofstream(path) << R"({"settings":{"aim.smoothing":65,"aim.profile":"Aggressive"}})";
    check(config::load("legacy-aim") && aim::profile == aim::Aggressive, "explicit profile takes precedence");
    aim::profile.reset();
    aim::legit_chance.reset();
    aim::aggressive_chance.reset();
}

GK_TEST(180, "profiles: Light melee saved as a switch loads into its choice") {
    config::set_folder((folder() + "/profiles").c_str());
    std::filesystem::create_directories(folder() + "/profiles/configs");
    const auto path = folder() + "/profiles/configs/light.json";
    parry::light_melee.set(parry::LightOff);
    std::ofstream(path) << R"({"settings":{"parry.light":true}})";
    check(config::load("light") && parry::light_melee == parry::LightSwing, "on loads as on its swing");
    parry::light_melee.set(parry::LightOff);
    std::ofstream(path) << R"({"settings":{"parry.light":"From its press"}})";
    check(config::load("light") && parry::light_melee == parry::LightSwing, "the press option loads as on its swing");
    std::ofstream(path) << R"({"settings":{"parry.light":false}})";
    check(config::load("light") && parry::light_melee == parry::LightOff, "off stays off");
    std::ofstream(path) << R"({"settings":{"parry.light":"On its swing"}})";
    check(config::load("light") && parry::light_melee == parry::LightSwing, "a named choice is itself");
    check(config::save("light") && (parry::light_melee.reset(), config::load("light")) &&
              parry::light_melee == parry::LightSwing,
          "and saves by its name");
    std::ofstream(path) << R"({"settings":{"aim.profile":true}})";
    // A load starts from the defaults: a value the choice can't read leaves its own.
    aim::profile.set(aim::profile.def() == aim::Legit ? aim::Aggressive : aim::Legit);
    check(config::load("light") && aim::profile == aim::profile.def(), "another choice ignores a switch's value");
    parry::light_melee.reset();
    aim::profile.reset();
}

GK_TEST(180, "profiles: save the switch beneath a hold and release before loading") {
    config::set_folder((folder() + "/profiles").c_str());
    binds::clear();
    first.set(true);
    check(config::save("enabled"), "saved an enabled switch");
    first.set(false);
    binds::set(&first, 'E', binds::Mode::Hold);
    const auto revision = first.version();
    binds::tick(false, nullptr, key_e);
    check(first.get(), "the key activates the switch");
    check(first && !first.stored() && first.version() == revision, "hold never dirties a saved setting");
    check(config::save("held") && first.get(), "saving leaves the active hold alone");
    check(config::load("enabled") && first.get(), "old hold cannot overwrite an enabled profile");
    check(config::load("held") && !first.get(), "a held key is not a permanent setting");
    const auto restored = binds::find(&first);
    check(restored && restored->vk == 'E' && restored->mode == binds::Mode::Hold, "hold binding round trips");
    binds::tick(false, nullptr, key_e);
    check(config::save(), "saved while the hold is active");
    binds::clear();
    check(config::load() && !first.get(), "autosave file contains the base value");
    binds::clear();
}

GK_TEST(180, "profiles: numeric shortcuts preserve the base on save and autosave") {
    config::set_folder((folder() + "/numeric-profiles").c_str());
    binds::clear();
    amount.set(30);
    ratio.set(.25f);
    binds::set(&amount, 'E', binds::Mode::Hold, 80);
    binds::set(&ratio, 'F', binds::Mode::Toggle, .75);
    check(config::save(), "saved the original values");
    binds::tick(false, nullptr, [](int key) { return key == 'E' || key == 'F'; });
    binds::tick(false, nullptr, key_e);
    check(amount.get() == 80 && ratio.get() == .75f, "hold and toggle are both active");
    check(config::save("numeric"), "saved a named profile while both are active");
    first.set(!first.stored());
    const bool edited = first.stored();
    config::autosave_tick(0);
    check(amount.get() == 80 && ratio.get() == .75f, "saving leaves both shortcuts active");
    for (const char* name : {"numeric", static_cast<const char*>(nullptr)}) {
        check(config::load(name), "loaded numeric settings");
        check(first.get() == (name ? !edited : edited), "only autosave has the unrelated edit");
        check(amount.get() == 30 && ratio.get() == .25f, "loading restores the original numbers");
        const auto hold = binds::find(&amount);
        const auto toggle = binds::find(&ratio);
        check(hold && hold->vk == 'E' && hold->mode == binds::Mode::Hold && hold->value == 80,
              "integer hold keeps its override");
        check(toggle && toggle->vk == 'F' && toggle->mode == binds::Mode::Toggle && toggle->value == .75,
              "float toggle keeps its override");
    }
    binds::clear();
    amount.reset();
    ratio.reset();
    first.reset();
}

GK_TEST(181, "profiles: moving the same key to a different switch triggers autosave") {
    config::set_folder((folder() + "/profiles").c_str());
    binds::clear();
    binds::set(&first, 'E', binds::Mode::Toggle);
    check(config::save(), "saved original mapping");
    binds::set(&first, 0, binds::Mode::Toggle);
    binds::set(&second, 'E', binds::Mode::Toggle);
    config::autosave_tick(0);
    check(config::load() && !binds::find(&first) && binds::find(&second), "mapping follows its switch");
    binds::tick(false, nullptr, key_e);
    check(second.get() && config::save() && config::load() && second.get(), "toggle value persists");
    binds::clear();
    second.reset();
}

GK_TEST(182, "profiles: malformed key entries do not displace valid ones") {
    const std::string dir = folder() + "/mixed-profile";
    config::set_folder(dir.c_str());
    check(config::save(), "scratch directory is writable");
    std::ofstream(dir + "/config.json") << R"({"binds":[
        {"path":23,"key":"K"}, {"path":"test.first","key":42},
        {"path":"test.first","key":"E","mode":"unknown"},
        {"path":"test.second","key":"E","mode":"Hold"}]})";
    check(config::load() && !binds::find(&first) && binds::find(&second), "skip wrong field types and modes");
    binds::tick(false, nullptr, key_e);
    second.set(true);
    binds::clear();
    check(second.get(), "a deliberate edit during a hold survives release");
    second.reset();
}
