// game/players: names cut safely, the controller class and the connection
// state enum in the installed client.dll.
#include "game/enums.h"
#include "game/players.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cstring>
#include <string>

using namespace gk;
using namespace gk::test;
namespace enums = gk::game::enums;
namespace players = gk::game::players;

GK_TEST(91, "players: a name is cut on a character boundary") {
    char out[8];
    players::copy_name(out, sizeof out, "Abrams", 32);
    check(!strcmp(out, "Abrams"), "a short name is kept whole");
    players::copy_name(out, sizeof out, "Abcdefghij", 32);
    check(!strcmp(out, "Abcdefg"), "a long one is cut to fit", "%s", out);
    // "Abcde" + U+00E9 (2 bytes) + "x": 8 bytes, one too many for 7.
    players::copy_name(out, sizeof out, "Abcdef\xC3\xA9x", 32);
    check(!strcmp(out, "Abcdef"), "the cut never splits a character", "%s", out);
    // A 4-byte character straddling the cut.
    players::copy_name(out, sizeof out, "Abcd\xF0\x9F\x98\x80z", 32);
    check(!strcmp(out, "Abcd"), "nor a 4-byte one", "%s", out);
    players::copy_name(out, sizeof out, "Abcd\xF0\x9F\x98\x80", 8);
    check(!strcmp(out, "Abcd"), "and stops at the source's end", "%s", out);
    const char unterminated[4] = {'a', 'b', 'c', 'd'};
    players::copy_name(out, sizeof out, unterminated, sizeof unterminated);
    check(!strcmp(out, "abcd"), "an unterminated source is read only to its size", "%s", out);
}

GK_TEST(91, "players: the controller class in the installed client.dll") {
    const std::string dll = deadlock_client();
    if (dll.empty()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const std::string image = slurp(dll);
    const std::string rtti = std::string(".?AV") + players::kControllerClass + "@@";
    check(image.find(rtti) != std::string::npos, "its RTTI type is there", "%s", rtti.c_str());
}

// A scoped enum (enum class) has no prefix on its names: it is found by its
// own name and read whole.
GK_TEST(91, "enums: a scoped enum is read by its name") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const enums::Table t = enums::read(img.m, "PlayerConnectedState::");
    check(t.ok, "PlayerConnectedState is found", "%s", t.why);
    if (!t.ok) return;
    const enums::Entry* connected = t.find("Connected");
    const enums::Entry* never = t.find("NeverConnected");
    const enums::Entry* gone = t.find("Disconnected");
    check(connected && connected->value == 0, "Connected is 0");
    check(never && never->value == -1, "NeverConnected is -1, read as signed");
    check(gone && gone->value > 0, "Disconnected is after it");
    check(t.entries.size() >= 5 && t.entries.size() <= 16, "a handful of states, not a run into the next enum", "%zu",
          t.entries.size());
    const enums::Table none = enums::read(img.m, "NoSuchEnumAnywhere::");
    check(!none.ok, "a name that isn't there is not found");
}
