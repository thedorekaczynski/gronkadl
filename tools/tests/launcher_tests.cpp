// tools/tests/launcher_tests.cpp - the loader's pure model (launcher/model):
// the load's states, the options file, build manifests, the DLL header
// check, SHA-256, Steam's library files.
#include "tools/tests/test.h"
#include "launcher/model.h"
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

using namespace gk::launcher;
using gk::test::check;

namespace {

// The game as the watcher sees it. `up`: client.dll, DirectX 11 and its window are all there.
Seen at(double t, bool running, bool up, bool held = false, bool same = false) {
    Seen s;
    s.now = t; s.running = running; s.held = held; s.held_same = same;
    s.mapped = s.window = up;
    s.renderer = up ? Renderer::Dx11 : Renderer::None;
    return s;
}

// A PE header with the fields check_dll reads.
std::vector<uint8_t> pe(uint16_t machine, uint16_t chars, uint16_t magic) {
    std::vector<uint8_t> b(512, 0);
    b[0] = 'M'; b[1] = 'Z';
    const uint32_t off = 0x80;
    memcpy(&b[0x3c], &off, 4);
    b[off] = 'P'; b[off + 1] = 'E';
    memcpy(&b[off + 4], &machine, 2);
    memcpy(&b[off + 22], &chars, 2);
    memcpy(&b[off + 24], &magic, 2);
    return b;
}

} // namespace

GK_TEST(92, "launcher: launching through Steam, waiting for the game to come up, loading") {
    Load l;
    LoadRules rules; rules.timeout = 90;
    l.start(rules, at(0, false, false));
    check(l.phase() == Phase::Launching, "not running: Launching");
    check(l.take_request() == Request::Launch, "asks the app to launch");
    check(l.take_request() == Request::None, "each request is handed out once");
    l.tick(at(5, true, false));
    check(l.phase() == Phase::Waiting, "the process appeared: Waiting while it starts");
    check(std::fabs(l.waited(5) - 5) < 1e-9, "the wait counts from the press");
    Seen part = at(8, true, false);
    part.mapped = true; part.renderer = Renderer::Dx11;
    l.tick(part);
    check(l.phase() == Phase::Waiting, "client.dll and DirectX 11 but no window yet: still waiting");
    part.mapped = false; part.window = true;
    l.tick(part);
    check(l.phase() == Phase::Waiting, "a window but no client.dll: still waiting");
    part.mapped = true; part.renderer = Renderer::None;
    l.tick(part);
    check(l.phase() == Phase::Waiting, "no render system yet: still waiting");
    l.tick(at(9, true, true));
    check(l.phase() == Phase::Loading, "the game is up: Loading at once, no timer");
    check(l.take_request() == Request::Inject, "asks the app to inject");
    check(l.busy() && !l.can_cancel(), "loading is busy and can't be cancelled");
    l.loaded(true, "");
    check(l.phase() == Phase::Loaded && !l.already(), "the transport said yes: Loaded");
    l.reset();
    check(l.phase() == Phase::Ready && l.why().empty(), "reset goes back to Ready");
}

GK_TEST(92, "launcher: attaching to a running game, Vulkan, start it yourself") {
    LoadRules rules;
    Load up;
    up.start(rules, at(100, true, true));
    check(up.phase() == Phase::Loading, "running and up: loads at once");
    check(up.take_request() == Request::Inject, "asks to inject, not to launch");
    Load early;
    early.start(rules, at(100, true, false));
    check(early.phase() == Phase::Waiting && early.take_request() == Request::None, "running, still starting: waits");
    early.tick(at(104, true, true));
    check(early.phase() == Phase::Loading, "then loads once it's up");

    Seen vk = at(100, true, true);
    vk.renderer = Renderer::Vulkan;
    check(ready(vk), "Vulkan is up too");
    Load v;
    v.start(rules, vk);
    check(v.phase() == Phase::Failed && v.why().find("-dx11") != std::string::npos,
          "on Vulkan it stops and names the fix", "%s", v.why().c_str());
    check(v.take_request() == Request::None, "and loads nothing");

    LoadRules only = rules; only.attach_only = true;
    Load a;
    a.start(only, at(0, false, false));
    check(a.phase() == Phase::Failed && a.why().find("Options") != std::string::npos,
          "not starting the game, with no game, fails and says where to change it", "%s", a.why().c_str());
    check(a.take_request() == Request::None, "and asks for nothing");
}

GK_TEST(92, "launcher: already loaded, replacing another build") {
    LoadRules rules; rules.unload = 10;
    Load same;
    same.start(rules, at(0, true, true, true, true));
    check(same.phase() == Phase::Loaded && same.already(), "the selected build is in the game: Loaded, already");
    check(same.take_request() == Request::None, "nothing is loaded again");

    Load other;
    other.start(rules, at(0, true, true, true, false));
    check(other.phase() == Phase::Replacing, "another build is in the game: Replacing");
    check(other.take_request() == Request::Unload, "asks the app to unload it");
    other.tick(at(3, true, true, true, false));
    check(other.phase() == Phase::Replacing, "still there after 3 s: still Replacing");
    other.tick(at(4, true, true, false, false));
    check(other.phase() == Phase::Loading, "it left: Loading");
    check(other.take_request() == Request::Inject, "asks to inject");

    Load stuck;
    stuck.start(rules, at(0, true, true, true, false));
    stuck.tick(at(10.5, true, true, true, false));
    check(stuck.phase() == Phase::Failed && stuck.why().find("didn't unload") != std::string::npos,
          "a build that won't leave fails after the unload time", "%s", stuck.why().c_str());
}

GK_TEST(92, "launcher: timeouts, the game closing, cancel, failures") {
    LoadRules rules; rules.timeout = 30;
    Load slow;
    slow.start(rules, at(0, false, false));
    slow.tick(at(31, false, false));
    check(slow.phase() == Phase::Failed && slow.why().find("didn't start within 30") != std::string::npos,
          "no process within the timeout", "%s", slow.why().c_str());

    Load menu;
    menu.start(rules, at(0, false, false));
    menu.tick(at(2, true, false));
    menu.tick(at(31, true, false));
    check(menu.phase() == Phase::Failed && menu.why().find("finish starting") != std::string::npos,
          "a process that never comes up, within the timeout", "%s", menu.why().c_str());

    Load closed;
    closed.start(rules, at(0, false, false));
    closed.tick(at(2, true, false));
    closed.tick(at(3, false, false));
    check(closed.phase() == Phase::Failed && closed.why() == "Deadlock closed.", "the game closed while waiting");

    Load during;
    during.start(LoadRules{90, 10, false}, at(0, true, true));
    during.tick(at(1, false, false));
    check(during.phase() == Phase::Failed && during.why().find("while loading") != std::string::npos,
          "the game closed while loading");

    Load c;
    c.start(rules, at(0, false, false));
    check(c.can_cancel(), "launching can be cancelled");
    c.cancel(1);
    check(c.phase() == Phase::Cancelled && c.why().find("stays open") != std::string::npos, "cancel leaves the game open");
    check(c.take_request() == Request::None, "a cancelled launch asks for nothing more");

    Load bad;
    bad.start(LoadRules{90, 10, false}, at(0, true, true));
    bad.take_request();
    bad.loaded(false, "LoadLibrary failed in the game.");
    check(bad.phase() == Phase::Failed && bad.why() == "LoadLibrary failed in the game.", "the transport's reason is kept");

    Load nosteam;
    nosteam.start(rules, at(0, false, false));
    nosteam.launch_failed("Steam isn't installed.");
    check(nosteam.phase() == Phase::Failed && nosteam.why() == "Steam isn't installed.", "a launch the app couldn't do fails");

    Load twice;
    twice.start(rules, at(0, false, false));
    twice.start(rules, at(1, true, true));
    check(twice.phase() == Phase::Launching, "a second press while busy changes nothing");
    check(!twice.done() && twice.busy(), "busy, not done");
}

GK_TEST(92, "launcher: the options file") {
    const Options d = parse_options("");
    check(d.timeout == 90 && d.appid == "1422450" && !d.attach_only && d.close_after, "defaults");
    const Options old = parse_options(
        "[gronkadl]\ngame=C:\\Games\\Deadlock\\game\\bin\\win64\\deadlock.exe\npayload=builds\\x\\gronkadl.dll\n"
        "delay=7\nsettle=20\nwait=60\nattach=1\nargs=+citadel_unit_status_use_new true\nappid=1422450\nloadlibrary=1\n");
    check(old.timeout == 60 && old.attach_only, "wait and attach are read; delay and settle are ignored");
    check(old.args == "+citadel_unit_status_use_new true", "arguments are kept as typed", "%s", old.args.c_str());
    check(old.game.find("deadlock.exe") != std::string::npos, "the game path");
    const Options clamp = parse_options("[gronkadl]\ntimeout=1\nscale=400\naccent=-3\nappid=12a\n");
    check(clamp.timeout == 10 && clamp.scale == 150 && clamp.accent == 0, "out-of-range numbers clamp");
    check(clamp.appid == "1422450", "an app id that isn't a number is ignored");
    const Options other = parse_options("[other]\ntimeout=3\n[gronkadl]\nscale=120\n");
    check(other.timeout == 90 && other.scale == 120, "only the [gronkadl] section is read");

    Options o;
    o.game = "D:\\x\\deadlock.exe"; o.args = "-novid  -dev"; o.timeout = 120; o.attach_only = true;
    o.close_after = true; o.start_minimised = true; o.accent = 4; o.reduced_motion = true; o.scale = 125;
    o.build = "D:\\b\\gronkadl.dll"; o.recent = {"D:\\a.dll", "E:\\b.dll"};
    o.win_x = -1200; o.win_y = 40; o.win_w = 400; o.win_h = 600;
    const Options r = parse_options(format_options(o));
    check(r.game == o.game && r.args == o.args && r.timeout == 120 && r.attach_only && r.close_after &&
              r.start_minimised && r.accent == 4 && r.reduced_motion && r.scale == 125 && r.build == o.build &&
              r.recent == o.recent && r.win_x == -1200 && r.win_y == 40 && r.win_w == 400 &&
              r.win_h == 600,
          "every option survives a round trip");
    const Options centred = parse_options(format_options(Options{}));
    check(centred.win_x == INT32_MIN && centred.win_w == 0, "an unplaced window stays unplaced");

    Options m;
    for (int i = 0; i < 8; ++i) remember(m, "C:\\f" + std::to_string(i) + ".dll");
    check(m.recent.size() == kRecentMax && m.recent.front() == "C:\\f7.dll", "recent keeps the newest six, newest first");
    remember(m, "c:\\F3.DLL");
    check(m.recent.front() == "c:\\F3.DLL" && m.recent.size() == kRecentMax, "a file picked again moves to the front once");
}

GK_TEST(92, "launcher: build manifests and current.ini") {
    Build b;
    const char* ours = R"({"format":"gronkadl-loader-build-v2","version":"20261216-021925-196151-1711ce9-01e5f2d7",
        "commit":"1711ce9","branch":"aim-lead","built":"2026-12-16T02:19:25Z",
        "sha256":"01E5F2D78088561DEF780D0225D73D7FBEBC35B09C47DC99574C0D5C4AEAD2D1","game_build":"27334807",
        "changes":["feat: Steer camera turns the view","", "fix: one"]})";
    check(parse_build_json(ours, b), "a manifest is read");
    check(b.commit == "1711ce9" && b.branch == "aim-lead" && b.game_build == "27334807", "its fields");
    check(b.sha256 == "01e5f2d78088561def780d0225d73d7fbebc35b09c47dc99574c0d5c4aead2d1", "the hash, lower-cased");
    check(b.changes.size() == 2 && b.changes[0] == "feat: Steer camera turns the view", "changes, empty ones dropped");

    Build e;
    const char* earlier = R"({"format":"gronkadl-loader-build-v1","version":"20261214-163008-632860-91a17a9-dirty-72afdc6c",
        "commit":"91a17a9-dirty","sha256":"72afdc6ceb3265b4ba4a7490f9a2cec02f6bfe24014c5aee5435190ae34a9c9d",
        "built_utc":"20261214-163008-632860","inputs":{"installed":{"buildid":"27334807"}}})";
    check(parse_build_json(earlier, e), "a manifest with built_utc and inputs is read");
    check(e.game_build == "27334807" && e.built == "20261214-163008-632860", "the game build from inputs, the time");
    check(describe_commit(e.commit) == "91a17a9 (uncommitted changes)", "a dirty commit says so");
    check(e.changes.empty(), "no changes listed: none");

    Build x;
    check(!parse_build_json("{\"name\":\"package.json\"}", x), "a JSON that isn't a manifest is refused");
    check(!parse_build_json("not json", x), "text that isn't JSON is refused");

    std::string payload, sha;
    check(parse_current_ini("[build]\npayload=builds\\v\\gronkadl.dll\nversion=v\nsha256=01E5F2D78088561DEF780D0225D73D7FBEBC35B09C47DC99574C0D5C4AEAD2D1\n",
                            payload, sha),
          "current.ini is read");
    check(payload == "builds\\v\\gronkadl.dll" && sha.size() == 64 && sha[0] == '0' && sha[3] == '5', "its payload and hash");
    check(!parse_current_ini("[other]\npayload=x\n", payload, sha), "without [build] there is no payload");

    const int64_t t = parse_build_time("20261216-021925-196151");
    const int64_t iso = parse_build_time("2026-12-16T02:19:25Z");
    check(t == iso && t == 1797387565, "both time formats give the same unix time", "%lld", (long long)t);
    Build older, newer;
    older.packaged = newer.packaged = true;
    older.built = "20260101-120000";
    newer.built = "20260102-120000";
    older.mtime = iso;
    check(newer_build(newer, older) && !newer_build(older, newer), "a copied older package stays behind the latest release");
    older.built = newer.built;
    older.current = true;
    check(newer_build(older, newer), "current package breaks a timestamp tie");
    check(parse_build_time("yesterday") == 0 && parse_build_time("20261316-021925") == 0, "nonsense is 0");
}

GK_TEST(92, "launcher: the DLL header check") {
    std::string why;
    auto ok = pe(0x8664, 0x2022, 0x20b);
    check(check_dll(ok, why) && why.empty(), "a 64-bit DLL passes");
    check(!check_dll(pe(0x14c, 0x2102, 0x10b), why) && why.find("32-bit") != std::string::npos, "a 32-bit DLL says so");
    check(!check_dll(pe(0x8664, 0x0022, 0x20b), why) && why.find("program") != std::string::npos, "an exe says it's a program");
    check(!check_dll(pe(0xaa64, 0x2022, 0x20b), why) && why.find("x64") != std::string::npos, "an ARM64 DLL is refused");
    const std::vector<uint8_t> text = {'h', 'e', 'l', 'l', 'o'};
    check(!check_dll(text, why) && why == "This isn't a Windows DLL.", "a text file isn't a DLL");
    auto cut = ok;
    cut.resize(0x90);
    check(!check_dll(cut, why) && why.find("cut short") != std::string::npos, "a cut header is damaged");
}

GK_TEST(92, "launcher: SHA-256") {
    check(sha256_hex({}) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "the empty input");
    const std::string abc = "abc";
    check(sha256_hex({(const uint8_t*)abc.data(), abc.size()}) ==
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "\"abc\"");
    const std::string two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    check(sha256_hex({(const uint8_t*)two.data(), two.size()}) ==
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
          "the two-block message");
    Sha256 s;
    const std::string a(1000, 'a');
    for (int i = 0; i < 1000; ++i) s.update(a.data() + (i % 7), 0), s.update(a.data(), 1000);
    check(s.hex() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", "a million 'a's, streamed");
    Sha256 odd;
    const std::string msg = "The quick brown fox jumps over the lazy dog";
    for (char c : msg) odd.update(&c, 1);
    check(odd.hex() == "d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592", "one byte at a time");
}

GK_TEST(92, "launcher: words") {
    check(format_size(512) == "512 B" && format_size(742 * 1024) == "742 KB" && format_size(2849792) == "2.7 MB",
          "sizes", "%s", format_size(2849792).c_str());
    const int64_t now = 1797387565;
    check(format_age(now - 10, now) == "just now", "just now");
    check(format_age(now - 300, now) == "5 min ago", "minutes");
    check(format_age(now - 3 * 3600, now) == "3 h ago", "hours");
    check(format_age(now - 30 * 3600, now) == "yesterday", "yesterday");
    check(format_age(now - 4 * 86400, now) == "4 days ago", "days");
    check(format_age(now - 20 * 86400, now) == "Nov 26", "a date this year", "%s", format_age(now - 20 * 86400, now).c_str());
    check(format_age(now - 400 * 86400, now) == "Nov 11, 2025", "a date in another year", "%s",
          format_age(now - 400 * 86400, now).c_str());
    check(format_age(0, now) == "unknown", "no time is unknown");
}

GK_TEST(92, "launcher: Steam's library and manifest files") {
    const char* vdf = R"("libraryfolders"
{
	"0"
	{
		"path"		"C:\\Program Files (x86)\\Steam"
		"apps" { "228980" "1" }
	}
	"1"
	{
		"path"		"E:/SteamLibrary/"
		// a comment
		"apps" { "1422450" "1" }
	}
	"2" { "path" "c:\\program files (x86)\\steam" }
})";
    const auto libs = steam_libraries(vdf);
    check(libs.size() == 2, "two libraries, the repeat dropped", "%zu", libs.size());
    check(libs.size() == 2 && libs[0] == "C:\\Program Files (x86)\\Steam" && libs[1] == "E:\\SteamLibrary",
          "paths unescaped, slashes turned, trailing slash dropped");
    std::string dir, build;
    check(parse_app_manifest("\"AppState\"\n{\n\t\"appid\"\t\"1422450\"\n\t\"installdir\"\t\"Deadlock\"\n\t\"buildid\"\t\"27334807\"\n"
                             "\t\"UserConfig\" { \"language\" \"english\" }\n}",
                             dir, build),
          "an app manifest is read");
    check(dir == "Deadlock" && build == "27334807", "its folder and build");
    check(!parse_app_manifest("{}", dir, build), "a manifest without a folder");
}
