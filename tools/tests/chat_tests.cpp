// game/chat: the engine's console command method, found by shape in the
// installed engine2.dll and refused when the shape is gone, and a chat line
// cleaned into exactly one `say`.
#include "core/mem.h"
#include "game/chat.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cstdio>
#include <cstring>
#include <string>

using namespace gk;
using namespace gk::test;
namespace chat = gk::game::chat;

GK_TEST(101, "chat: the engine's command method found in the installed engine2.dll") {
    Image img;
    if (!img.load_engine()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const chat::Found f = chat::locate(img.m);
    check((bool)f, "one CEngineClient method queues console text", "%s", f.why);
    if (!f) return;
    printf("        %s\n", f.why);
    check(mem::function_start(img.m, f.fn) == f.fn, "it is a function's start");
    check(f.slot > 0, "a vtable slot past the first", "slot %d", f.slot);
}

GK_TEST(101, "chat: a copy whose import is renamed is refused") {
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
    const chat::Found f = chat::locate(img.c);
    check(!f, "nothing is found", "%s", f.why);
    check(strstr(f.why, "AddText") != nullptr, "and the reason names the import", "%s", f.why);
}

GK_TEST(101, "chat: a line becomes one say, and nothing else") {
    char out[256];
    check(chat::command(false, "gg wp", out, sizeof out) && !strcmp(out, "say \"gg wp\""), "to everyone", "%s", out);
    check(chat::command(true, "push mid", out, sizeof out) && !strcmp(out, "say_team \"push mid\""), "to the team", "%s", out);
    check(chat::command(false, "a\"; quit", out, sizeof out) && !strcmp(out, "say \"a', quit\""),
          "a quote and a semicolon can't end it", "%s", out);
    check(chat::command(false, "one\ntwo\r\x01", out, sizeof out) && !strcmp(out, "say \"onetwo\""), "control characters dropped",
          "%s", out);
    check(chat::command(false, "   spaced   ", out, sizeof out) && !strcmp(out, "say \"spaced\""), "trimmed", "%s", out);
    check(!chat::command(false, "  \n ", out, sizeof out), "nothing left: nothing sent");
    check(!chat::command(false, "", out, sizeof out), "an empty line: nothing sent");
    // Too long: cut at a character, not inside one (each "é" is two bytes).
    std::string longer(chat::kMaxText - 1, 'a');
    longer += "\xC3\xA9\xC3\xA9";
    check(chat::command(false, longer, out, sizeof out), "a long line is sent");
    const std::string body = std::string(out).substr(5, strlen(out) - 6);
    check(body.size() == chat::kMaxText - 1, "cut before a character that doesn't fit", "%zu bytes", body.size());
    check(!chat::command(false, "hello", out, 8), "a buffer too small: nothing");
}
