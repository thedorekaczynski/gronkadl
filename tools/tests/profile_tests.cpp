#include "platform/binds.h"
#include "platform/config.h"
#include "tools/tests/test.h"
#include <fstream>

using namespace gk;
using namespace gk::test;

namespace {
cfg::Bool first{"test.first", "First", false};
cfg::Bool second{"test.second", "Second", false};
bool key_e(int key) { return key == 'E'; }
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
