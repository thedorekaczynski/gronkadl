// game/minimap.h - the game's own minimap: its rows, its update, and edits
// that last for one update.
//
// Every team record keeps a row per entity it tracks on the map
// (C_CitadelTeam::m_vecFOWEntities): which entity, its class, whether the
// map shows it, its health and its position, both bytes. CHudMinimap's
// update, which the game's UI scheduler runs on the game's main thread,
// copies the rows into its icons. The app detours that update (app/
// minimap.cpp): before the game's code runs, the rows are read into a Pass
// and on_update hands it to features, which edit rows through it; after,
// the Pass puts back every value it wrote that is still as written. Nothing
// stays changed between updates, so the server's next row is never mixed
// with ours.
//
// The update is found by what it is: the function CHudMinimap's constructor
// registers (the class by its RTTI name), the one of them that walks a
// team's rows (it reads m_vecFOWEntities, from the schema). No address and
// no fingerprint of a build.
#pragma once
#include "core/base.h"
#include "core/mem.h"
#include "game/enums.h"
#include "platform/event.h"
#include <cstdint>
#include <span>

namespace gk::game::minimap {

// Class_T, a row's m_eClass: an enemy hero, and a hero of your own team.
inline enums::Value hero_class{"Class_T::", "CLASS_PLAYER", 1};
inline enums::Value ally_class{"Class_T::", "CLASS_PLAYER_ALLY", 2};

// The map's box (C_CitadelGameRules::m_vMinimapMins / Maxs), world units.
struct Bounds {
    float min_x = 0, min_y = 0, max_x = 0, max_y = 0;
    bool ok = false;
};
// A box the size of a map (Deadlock is about 10k units across), not a
// half-read or zeroed one: a wrong box puts every icon in one corner.
bool plausible(const Bounds& b);
// A world position as a row's bytes, the inverse of the game's decoding:
// each axis from the rules' minimap mins to its maxs over 0..255, the same
// direction for x and y (client 0x998C30 remaps both from mins to maxs).
// False off the map.
bool encode(const Bounds& b, V3 at, uint8_t& x, uint8_t& y);
// A row's bytes as a world position (z 0), the game's decoding. False
// without a plausible box.
bool decode(const Bounds& b, uint8_t x, uint8_t y, V3& at);

// ---- the update ----
struct Found {
    uintptr_t update = 0;
    char why[192]{};
    explicit operator bool() const { return update != 0; }
};
// CHudMinimap's update in `client`, checked against the schema's
// m_vecFOWEntities offset `fow`.
Found locate(mem::Module client, int fow);

// ---- worker ----
// Any thread: something wants the minimap edited (its tick, each time). A
// second without it and the hook reads no rows.
void want();
bool wanted();
// Finds the team records and the game rules: at most once a second, and
// only while wanted. A record already found is checked again each time.
void refresh(double now);
// The map's box, from the game rules; false until they're found.
bool bounds(Bounds& out);
int teams();
// A new world: everything found belongs to the old one.
void forget();

// ---- one update (the game's main thread) ----
struct Row {
    uintptr_t at = 0;          // the row, in its team's list
    uintptr_t list = 0;        // the list (inside the team record) and its storage, as read
    uintptr_t data = 0;
    int index = 0;             // m_nEntIndex: the entity's index (its handle's low 15 bits)
    int team = 0;              // m_nTeam: the entity's team
    int cls = 0;               // m_eClass (Class_T)
    bool visible = false;      // m_bVisibleOnMap
    uint8_t health = 0;        // m_nHealthPercent: 0..255 of the maximum
    uint8_t x = 0, y = 0;      // m_nPositionX / Y
};

class Pass {
public:
    static constexpr int kMaxRows = 1024, kMaxEdits = 512;
    // Reads every found team's rows. False when nothing could be read.
    bool begin();
    std::span<const Row> rows() const { return {rows_, (size_t)n_}; }
    bool truncated() const { return truncated_; }
    // Edits for this update only. False when the write failed.
    bool show(const Row& r, bool visible);
    bool place(const Row& r, uint8_t x, uint8_t y);
    bool health(const Row& r, uint8_t value);
    // Puts back every edit, newest first, where the row is still the same
    // entity in the same storage and holds what was written.
    void restore();
    int edits() const { return e_; }
    int restored() const { return restored_; }

private:
    struct Edit {
        uintptr_t row, list, data;
        int index, cls, offset, size;
        uint8_t was[2], now[2];
    };
    bool write(const Row& r, int offset, const uint8_t* bytes, int size);
    Row rows_[kMaxRows];
    Edit edits_[kMaxEdits];
    int n_ = 0, e_ = 0, restored_ = 0;
    bool truncated_ = false;
};

// Raised by the app's detour on the game's main thread, inside the update,
// before the game's code; the Pass is restored after it.
inline Event<Pass&> on_update{"minimap"};

} // namespace gk::game::minimap
