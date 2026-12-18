// launcher/model.h - the loader's decisions, with no Windows in them: the
// load's states and what moves between them, the options and their file,
// a build's manifest, a DLL's header. Pure, so gk_tests drives every path.
#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace gk::launcher {

// ---- the load ----------------------------------------------------------------------
//   Ready -> Launching (the game isn't running: Steam starts it)
//         -> Waiting   (it is)
//   Launching -> Waiting once the process is there
//   Waiting   -> once the game is up (ready(), below):
//                  Loading    nothing of ours is in the game
//                  Loaded     the selected build already is
//                  Replacing  another build is: it is asked to unload, and
//                             Loading follows once it has left
//                  Failed     it came up on Vulkan (the overlay draws
//                             through DirectX 11)
//   Loading   -> Loaded / Failed by the transport's answer
// Cancel from Launching..Replacing stops the wait; the game stays open.
//
// No timer: the DLL waits inside the game for what each part needs (D3D11
// for the overlay, client.dll and its schema for the rest), so the loader
// only waits for the game to be up.
enum class Phase : uint8_t { Ready, Launching, Waiting, Replacing, Loading, Loaded, Failed, Cancelled };
const char* phase_name(Phase p);

// What the app must do now: the model decides, the app acts and reports back.
enum class Request : uint8_t { None, Launch, Unload, Inject };

enum class Renderer : uint8_t { None, Dx11, Vulkan };

struct Seen {
    double now = 0;              // seconds, any clock that only goes forward
    bool running = false;        // the game's process is there
    bool mapped = false;         // client.dll is in it
    Renderer renderer = Renderer::None;   // its render system, once loaded
    bool window = false;         // its window is up
    bool held = false;           // a build of ours is loaded in it
    bool held_same = false;      // ...and it is the selected file
};
// The game is up: its process, client.dll, a render system and its window.
bool ready(const Seen& s);

struct LoadRules {
    double timeout = 90;         // seconds for the game to start and come up
    double unload = 10;          // seconds for a loaded build to leave
    bool attach_only = false;    // never start the game: it must be running
};

class Load {
public:
    Phase phase() const { return phase_; }
    // Plain words, for the button and the toast.
    const std::string& why() const { return why_; }
    // Loaded: the build was already in the game (nothing was loaded now).
    bool already() const { return already_; }
    // Launching / Waiting: seconds since it began.
    double waited(double now) const { return now - began_; }
    bool busy() const;                       // Launching .. Loading
    bool can_cancel() const;                 // Launching .. Replacing
    bool done() const;                       // Loaded, Failed or Cancelled

    // A press of the primary button.
    void start(const LoadRules& rules, const Seen& s);
    void tick(const Seen& s);
    void cancel(double now);
    // The transport's answer, in Loading.
    void loaded(bool ok, const std::string& why);
    // A Launch the app could not carry out (no Steam, no game folder).
    void launch_failed(const std::string& why);
    // Back to Ready from Loaded, Failed or Cancelled.
    void reset();
    // The next thing for the app to do; each request is handed out once.
    Request take_request();

private:
    void fail(const std::string& why);
    void up(const Seen& s);
    void ask(Request r) { request_ = r; }
    Phase phase_ = Phase::Ready;
    Request request_ = Request::None;
    LoadRules rules_{};
    std::string why_;
    double began_ = 0, replace_at_ = 0;
    bool saw_running_ = false, already_ = false;
};

// ---- options -------------------------------------------------------------------------
struct Options {
    std::string game;            // deadlock.exe; empty: found through Steam
    std::string args;            // launch arguments, the user's own text, passed as typed
    int timeout = 90;            // seconds, 10..600
    std::string appid = "1422450";
    bool attach_only = false;    // never launch
    bool close_after = true;     // close the loader once loaded
    bool start_minimised = false;
    int accent = 0;              // ui::kAccents
    bool reduced_motion = false;
    int scale = 100;             // percent, 80..150
    std::string build;           // the selected DLL (a path, or empty: the current package)
    std::vector<std::string> recent;   // files picked or dropped, newest first, at most 6
    int win_x = INT32_MIN, win_y = INT32_MIN;   // physical pixels; INT32_MIN: centred
    int win_w = 0, win_h = 0;                   // logical; 0: the default size
};
inline constexpr int kAccentCount = 7;   // ui::kAccents
inline constexpr size_t kRecentMax = 6;
// The ini text ([gronkadl] key=value), and back. Unknown keys are ignored,
// out-of-range numbers clamped. `wait` and `attach` are read as timeout and
// attach_only.
Options parse_options(const std::string& ini);
std::string format_options(const Options& o);
void remember(Options& o, const std::string& file);   // to the front of `recent`

// ---- builds --------------------------------------------------------------------------
struct Build {
    std::string path;            // the DLL
    std::string name;            // what it is called in the list
    std::string version, commit, branch, built;   // from build.json; empty when unknown
    std::string sha256;          // the manifest's, lower-case hex; empty when none
    std::string game_build;      // the game build it was packaged against
    std::vector<std::string> changes;   // commit subjects since the build before it
    uint64_t size = 0;
    int64_t mtime = 0;           // unix seconds
    bool packaged = false;       // from the builds folder (false: a file picked or dropped)
    bool current = false;        // what current.ini selects
};
// build.json's fields into `b`. False when it isn't a build manifest.
bool parse_build_json(const std::string& text, Build& b);
// current.ini's payload (relative to the loader) and sha256.
bool parse_current_ini(const std::string& text, std::string& payload, std::string& sha256);
// "20261216-021925-196151" (UTC) or an ISO time: unix seconds, or 0.
int64_t parse_build_time(const std::string& s);
// Packaged builds use the manifest time even after a folder has been copied.
bool newer_build(const Build& a, const Build& b);
// The short commit with any "-dirty" mark: "1711ce9", "91a17a9 (uncommitted changes)".
std::string describe_commit(const std::string& commit);

// Whether the first bytes of a file are a 64-bit Windows DLL. `why` says
// what it is instead, in plain words.
bool check_dll(std::span<const uint8_t> head, std::string& why);

// SHA-256, streamed.
class Sha256 {
public:
    Sha256();
    void update(const void* data, size_t n);
    std::string hex();           // finishes; lower-case
private:
    void block(const uint8_t* p);
    uint32_t h_[8];
    uint8_t buf_[64];
    uint64_t total_ = 0;
    size_t used_ = 0;
};
std::string sha256_hex(std::span<const uint8_t> bytes);

// ---- words ---------------------------------------------------------------------------
// "11.0 MB", "742 KB".
std::string format_size(uint64_t bytes);
// "just now", "5 min ago", "3 h ago", "yesterday", "4 days ago", then a date.
std::string format_age(int64_t then, int64_t now);

// ---- game folder ----------------------------------------------------------------------
// Every library path in Steam's libraryfolders.vdf, unescaped, in order.
std::vector<std::string> steam_libraries(const std::string& vdf);
// The "installdir" and "buildid" of an appmanifest_<id>.acf.
bool parse_app_manifest(const std::string& acf, std::string& installdir, std::string& buildid);

} // namespace gk::launcher
