// game/console and game/chat: the engine's console command method, found by
// shape in the installed engine2.dll and refused when the shape is gone; a
// console line is one line; a chat line cleaned into exactly one `say`.
#include "core/mem.h"
#include "game/chat.h"
#include "game/console.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cstdio>
#include <cstring>
#include <string>

using namespace gk;
using namespace gk::test;
namespace chat = gk::game::chat;
namespace console = gk::game::console;

GK_TEST(101, "console: the engine's command method found in the installed engine2.dll") {
    Image img;
    if (!img.load_engine()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const console::Found f = console::locate(img.m);
    check((bool)f, "one CEngineClient method queues console text", "%s", f.why);
    if (!f) return;
    printf("        %s\n", f.why);
    check(mem::function_start(img.m, f.fn) == f.fn, "it is a function's start");
    check(f.slot > 0, "a vtable slot past the first", "slot %d", f.slot);
}

GK_TEST(101, "console: a copy whose import is renamed is refused") {
    Image img;
    if (!img.load_engine()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    img.duplicate();
    // The import's name: "?AddText@CCommandBuffer@@..." made "?AddTxxt@...".
    const char* name = "?AddText@CCommandBuffer@@";
    int renamed = 0;
    for (size_t i = 0; i + strlen(name) < img.copy.size(); ++i)
        if (!memcmp(&img.copy[i], name, strlen(name))) {
            img.copy[i + 5] = 'x';
            ++renamed;
        }
    check(renamed >= 1, "the import's name is in the image", "%d", renamed);
    const console::Found f = console::locate(img.c);
    check(!f, "nothing is found", "%s", f.why);
    check(strstr(f.why, "AddText") != nullptr, "and the reason names the import", "%s", f.why);
}

GK_TEST(101, "console: a line is one line") {
    check(console::one_line("buyitem upgrade_high_velocity_mag"), "a command");
    check(console::one_line("sv_cheats 1; giveitem upgrade_sharpshooter"), "the console's own ; is the console's");
    check(!console::one_line(""), "empty: no");
    check(!console::one_line("say a\nquit"), "a newline: no");
    check(!console::one_line(std::string(console::kMaxLine + 1, 'a')), "too long: no");
    check(console::one_line(std::string(console::kMaxLine, 'a')), "the longest");
}

GK_TEST(101, "chat: the chat box's send found in the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const chat::Send f = chat::locate_send(img.m);
    check((bool)f, "SendChatTextMessage, its marks and its target call", "%s", f.why);
    if (!f) return;
    printf("        %s\n", f.why);
    check(mem::function_start(img.m, f.fn) == f.fn, "it is a function's start");
    check(f.gc >= img.m.base && f.gc < img.m.base + img.m.size, "the target's global is in the module");
    check(f.slot == 0x4A0 / 8, "the target's slot is the one the send calls", "slot %d", f.slot);
}

GK_TEST(101, "chat: a copy without the target call is refused") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const chat::Send real = chat::locate_send(img.m);
    if (!real) { skip("no send in the installed client"); return; }
    img.duplicate();
    // "cmp [rdi+8],rax" after the call made "cmp [rdi+10],rax": not the target check.
    const uintptr_t at = mem::find_in(img.in_copy(real.fn), 0x400, "48 39 47 08");
    check(at != 0, "the target's compare is in the copy");
    if (!at) return;
    *(uint8_t*)(at + 3) = 0x10;
    const chat::Send f = chat::locate_send(img.c);
    check(!f, "nothing is found", "%s", f.why);
    check(strstr(f.why, "target") != nullptr, "and the reason names the target call", "%s", f.why);
}

GK_TEST(101, "chat: the channel, as the chat box builds it") {
    // Read from the game's own sends: Enter (the team) passed type 1,
    // Shift+Enter (everyone) type 2, both with the session's target at +8.
    const uint64_t target = 0x0123456789ABCDEFull;
    uint8_t ch[16];
    chat::channel(true, target, ch);
    uint32_t type = 0;
    uint64_t to = 0;
    memcpy(&type, ch, 4);
    memcpy(&to, ch + 8, 8);
    check(type == 1 && to == target, "the team: type 1, the target at +8", "%u %llX", type, (unsigned long long)to);
    chat::channel(false, target, ch);
    memcpy(&type, ch, 4);
    check(type == 2, "everyone: type 2", "%u", type);
    uint32_t pad = 1;
    memcpy(&pad, ch + 4, 4);
    check(pad == 0, "the bytes the send doesn't read are zero");
}

GK_TEST(101, "chat: a line is cleaned, not rewritten") {
    std::string out;
    // Each line is cleaned before its check, which prints `out`: a call's
    // arguments may be evaluated in any order.
    bool ok = chat::clean("gg wp", out);
    check(ok && out == "gg wp", "as typed", "%s", out.c_str());
    ok = chat::clean("a\"; quit", out);
    check(ok && out == "a\"; quit", "quotes and semicolons stay: it isn't a console line", "%s", out.c_str());
    ok = chat::clean("one\ntwo\r\x01", out);
    check(ok && out == "onetwo", "control characters dropped", "%s", out.c_str());
    ok = chat::clean("   spaced   ", out);
    check(ok && out == "spaced", "trimmed", "%s", out.c_str());
    check(!chat::clean("  \n ", out), "nothing left: nothing sent");
    check(!chat::clean("", out), "an empty line: nothing sent");
    // Too long: cut at a character, not inside one (each "é" is two bytes).
    std::string longer(chat::kMaxText - 1, 'a');
    longer += "\xC3\xA9\xC3\xA9";
    check(chat::clean(longer, out), "a long line is sent");
    check(out.size() == chat::kMaxText - 1, "cut before a character that doesn't fit", "%zu bytes", out.size());
}
