#include "tools/scene.h"
#include "core/clock.h"
#include "game/kit.h"
#include "game/properties.h"
#include "game/roster.h"
#include "game/stats.h"
#include "platform/steam.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace gk::scene {

namespace {

void name(char* out, size_t n, const char* s) { strncpy_s(out, n, s, _TRUNCATE); }

game::Hero hero(const char* who, const char* player, V3 feet, float tall, int hp, int max_hp, bool enemy) {
    game::Hero h{};
    h.handle = 0x1000 + (uint32_t)feet.x;
    h.team = enemy ? 3 : 2;
    h.alive = h.known = true;
    h.enemy = enemy;
    h.health = hp;
    h.max_health = max_hp;
    h.level = 12;
    h.states.words = 12;   // read, none set: the client has every hero's
    h.origin = feet;
    h.mins = {-18, -18, 0};
    h.maxs = {18, 18, tall + 6};
    name(h.name, sizeof h.name, who);
    name(h.player, sizeof h.player, player);
    figure(h, feet, tall);
    // Its kit's four, cooldowns unknown: what the client has of another player.
    // No upgrades bought (the player data is sent for everyone).
    if (const game::kit::Hero* k = game::kit::hero_named(who))
        for (int i = 0; i < 4; ++i) {
            h.slot[i].kit = game::kit::signature(*k, i);
            h.slot[i].tiers = 0;
        }
    return h;
}

// A slot whose cooldown is known: [start, end] in the scene's clock.
void slot(game::Hero& h, int i, float start, float end) {
    game::abilities::Slot& s = h.slot[i];
    s.known = true;
    s.cooling = end > 0;
    s.cooldown_start = start;
    s.cooldown_end = end;
}

game::Unit unit(game::UnitKind k, V3 at, bool enemy, int hp) {
    game::Unit u{};
    u.handle = 0x8000 + (uint32_t)(at.x + at.y * 7);
    u.kind = k;
    u.enemy = enemy;
    u.team = enemy ? 3 : 2;
    u.origin = at;
    if (k == game::UnitKind::Trooper) {
        u.health = hp;
        u.max_health = 275;
        u.mins = {-14, -14, 0};
        u.maxs = {14, 14, 62};
    } else {
        u.from = 99;    // open: the scene's clock is 100
        u.until = 102;
    }
    return u;
}

} // namespace

void figure(game::Hero& h, V3 feet, float H) {
    // Facing the camera down -x: y is the figure's side, x its front.
    auto at = [&](float side, float up, float front = 0) { return V3{feet.x - front, feet.y + side, feet.z + up}; };
    const V3 pelvis = at(0, .52f * H), spine = at(0, .72f * H), neck = at(0, .86f * H), head = at(0, .93f * H);
    const V3 lines[][2] = {
        {pelvis, spine}, {spine, neck}, {neck, head},
        {neck, at(.13f * H, .84f * H)}, {at(.13f * H, .84f * H), at(.19f * H, .66f * H, 4)},
        {at(.19f * H, .66f * H, 4), at(.2f * H, .5f * H, 10)},
        {neck, at(-.13f * H, .84f * H)}, {at(-.13f * H, .84f * H), at(-.2f * H, .67f * H)},
        {at(-.2f * H, .67f * H), at(-.22f * H, .5f * H, -3)},
        {pelvis, at(.07f * H, .5f * H)}, {at(.07f * H, .5f * H), at(.09f * H, .27f * H, 3)},
        {at(.09f * H, .27f * H, 3), at(.1f * H, .02f * H)},
        {pelvis, at(-.07f * H, .5f * H)}, {at(-.07f * H, .5f * H), at(-.08f * H, .27f * H)},
        {at(-.08f * H, .27f * H), at(-.1f * H, .02f * H, -2)},
    };
    h.segments = 0;
    for (const auto& l : lines) h.segment[h.segments++] = {l[0], l[1]};
    h.head = head;
    h.has_head = true;
    h.chest = spine;
    h.pelvis = pelvis;
    h.has_body = true;
}

Camera camera() { return {{0, 0, 140}, 6, 0, 90}; }

void build(game::World& w) {
    w = {};
    w.serial = 1;
    w.in_match = true;
    w.local.valid = true;
    w.local.team = 2;
    w.local.health = w.local.max_health = 900;
    w.local.origin = {0, 0, 76};
    w.local.eye = camera().eye;
    w.local.pitch = camera().pitch;
    snprintf(w.local.hero, sizeof w.local.hero, "Silver");

    // The game's clock, for cooldowns: each is [start, end] in its time (a
    // match never paused, so the ability clock is the same).
    w.clock = w.ability_clock = 100;
    game::Hero haze = hero("Haze", "nightjar", {520, 170, 0}, 78, 430, 720, true);
    slot(haze, 0, 96, 104.4f);    // Sleep Dagger: 4.4 s of 8 left (another player's: the server would say only the ult)
    slot(haze, 3, 40, 162);       // the ultimate: 62 s left
    haze.unspent = 1250;
    haze.drop = {game::souls::Known::Exact, 640};   // a kill on her drops a bag of 640
    haze.slot[0].tiers = 2;       // two upgrades on the first, one on the second
    haze.slot[1].tiers = 1;
    // Items held: Knockdown and Silence Wave on Haze, Spirit Sap on Abrams.
    haze.items = 0;
    for (const char* id : {"upgrade_target_stun", "upgrade_targeted_silence"})
        haze.item[haze.items++] = game::properties::ability_id(id);
    w.hero[w.heroes++] = haze;
    game::Hero abrams = hero("Abrams", "tollbooth", {760, -260, 0}, 96, 1390, 1500, true);
    abrams.slot[3].known = abrams.slot[3].locked = true;   // not trained yet
    abrams.items = 1;
    abrams.item[0] = game::properties::ability_id("upgrade_spirit_sap");
    w.hero[w.heroes++] = abrams;
    game::Hero lost = hero("Vyper", "kettle", {1250, 40, 0}, 70, 600, 650, true);
    lost.dormant = true;
    w.hero[w.heroes++] = lost;
    game::Hero dynamo = hero("Dynamo", "ally", {640, -40, 0}, 88, 900, 1100, false);
    for (int i = 0; i < 4; ++i) slot(dynamo, i, 0, 0);    // all known and ready...
    slot(dynamo, 1, 92, 115);                              // ...but the second: 15 s left
    dynamo.slot[0].tiers = 3;                              // fully upgraded
    dynamo.slot[2].tiers = 1;
    w.hero[w.heroes++] = dynamo;

    const int hp[] = {275, 210, 120, 275};
    for (int i = 0; i < 4; ++i)
        w.unit[w.units++] = unit(game::UnitKind::Trooper, {1150.f + (i % 2) * 40, -560.f - i * 85, 0}, true, hp[i]);
    w.unit[w.units++] = unit(game::UnitKind::Trooper, {420, -420, 0}, false, 275);
    const V3 orbs[] = {{380, -120, 34}, {450, -170, 30}, {610, 330, 40}, {5200, 200, 40}};
    // An orb carries the team of the side that lost the kill: the first is the
    // other team's (yours to secure), the rest your own (yours only to deny).
    for (const V3& o : orbs) w.unit[w.units++] = unit(game::UnitKind::Orb, o, &o == orbs, 0);
    // The second is still rising out of its trooper: its window opens in half a second.
    w.unit[w.units - 3].from = 100.5f;
    w.unit[w.units - 3].until = 103.5f;
    // Souls a trooper left on the ground, and an enemy Grey Talon's owl overhead.
    // Soul bags float as high as they are big: scale x 7 + 8 over the floor.
    auto& drop = w.unit[w.units++];
    drop = unit(game::UnitKind::SoulDrop, {540, -245, 25}, true, 0);
    drop.drop_value = 425;
    drop.drop_radius = game::souls::bag_radius(2.4f);
    auto& friendly = w.unit[w.units++];
    friendly = unit(game::UnitKind::SoulDrop, {500, 210, 18}, false, 0);
    friendly.drop_value = 180;
    friendly.drop_radius = game::souls::bag_radius(1.5f);
    const V3 ground[] = {{700, -340, 6}, {735, -310, 6}};
    for (const V3& o : ground) w.unit[w.units++] = unit(game::UnitKind::GroundOrb, o, false, 0);
    w.unit[w.units++] = unit(game::UnitKind::GroundOrb, {700, 190, 6}, true, 0);
    w.unit[w.units++] = unit(game::UnitKind::Owl, {900, 260, 260}, true, 0);
}

bool load_map_props(const std::string& path, MapProps& out) {
    out = {};
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    std::string text;
    char buf[65536];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
    fclose(f);
    const nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.contains("crates") || !j.contains("sinners")) return false;
    out.map = j.value("map", "");
    auto add = [&](const nlohmann::json& e, game::UnitKind k, uint8_t variant, float tall) {
        game::Unit u{};
        u.handle = 0xA000 + (uint32_t)out.units.size();
        u.kind = k;
        u.variant = variant;
        u.origin = {e.value("x", 0.f), e.value("y", 0.f), e.value("z", 0.f)};
        u.alive = true;
        u.health = u.max_health = 1;
        u.mins = {-20, -20, 0};
        u.maxs = {20, 20, tall};
        out.units.push_back(u);
    };
    for (const auto& e : j["crates"])
        add(e, game::UnitKind::Crate, e.value("kind", "crate") == "troll" ? game::roster::kTroll : game::roster::kPlain, 40);
    for (const auto& e : j["sinners"]) add(e, game::UnitKind::Sinner, game::roster::kPlain, 90);
    return !out.units.empty();
}

void place(const MapProps& m, game::World& w, V3 me, float yaw) {
    static std::vector<game::Unit> pool;
    pool = m.units;
    game::world::keep_nearest(pool.data(), (int)pool.size(), me);
    w.heroes = 0;
    w.units = std::min((int)pool.size(), game::kMaxUnits);
    std::copy(pool.begin(), pool.begin() + w.units, w.unit);
    w.local.origin = me;
    w.local.eye = {me.x, me.y, me.z + 64};
    w.local.yaw = yaw;
    w.local.pitch = 0;
}

namespace {
std::vector<int> neighbours(const MapProps& m, float range) {
    std::vector<int> n(m.units.size(), 0);
    for (size_t i = 0; i < m.units.size(); ++i)
        for (size_t k = 0; k < m.units.size(); ++k) {
            if (i == k || m.units[k].kind != game::UnitKind::Crate) continue;
            const V3 a = m.units[i].origin, b = m.units[k].origin;
            const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
            n[i] += dx * dx + dy * dy + dz * dz <= range * range;
        }
    return n;
}
} // namespace

V3 densest(const MapProps& m, float range) {
    const std::vector<int> n = neighbours(m, range);
    size_t best = 0;
    for (size_t i = 0; i < n.size(); ++i)
        if (m.units[i].kind == game::UnitKind::Crate && n[i] > n[best]) best = i;
    return n.empty() ? V3{} : m.units[best].origin;
}

V3 median(const MapProps& m, float range) {
    const std::vector<int> n = neighbours(m, range);
    std::vector<size_t> crates;
    for (size_t i = 0; i < n.size(); ++i)
        if (m.units[i].kind == game::UnitKind::Crate) crates.push_back(i);
    if (crates.empty()) return {};
    std::nth_element(crates.begin(), crates.begin() + crates.size() / 2, crates.end(),
                     [&](size_t a, size_t b) { return n[a] < n[b]; });
    return m.units[crates[crates.size() / 2]].origin;
}

void abilities(game::World& w, game::properties::Snapshot& out) {
    namespace pr = game::properties;
    out = {};
    for (int i = 0; i < w.heroes; ++i) {
        game::abilities::Slot& ult = w.hero[i].slot[3];
        if (std::strcmp(w.hero[i].name, "Dynamo") != 0 || !ult.kit) continue;
        // Another player's ability: no entity on the client, so the formula's
        // numbers, found by the hero and the ability's id.
        ult.handle = 0;
        pr::AbilityValues& a = out.ability[out.n++];
        a.pawn = w.hero[i].handle;
        a.id = pr::ability_id(ult.kit->id);
        auto add = [&](const char* name, float value, float base, pr::Source s) {
            pr::Named& v = a.value[a.n++];
            snprintf(v.name, sizeof v.name, "%s", name);
            v.value = value;
            v.base = base;
            v.has_base = true;
            v.source = s;
        };
        add("VacuumRadius", 9 * pr::kUnitsPerMetre, 7 * pr::kUnitsPerMetre, pr::Source::Formula);
        add("AbilityChannelTime", 3, 3, pr::Source::Base);
    }
    out.time = now();
}

void as_haze(game::World& w, game::properties::Snapshot& out) {
    namespace pr = game::properties;
    namespace st = game::stats;
    constexpr uint32_t kMe = 0x7000, kDagger = 0x7100;
    w.local.pawn = kMe;
    snprintf(w.local.hero, sizeof w.local.hero, "Haze");
    game::Hero me = hero("Haze", "you", {0, 0, 0}, 78, w.local.health, w.local.max_health, false);
    me.handle = kMe;
    me.items = 0;         // read, and none held
    slot(me, 0, 0, 0);    // Sleep Dagger: known, ready
    me.slot[0].handle = kDagger;
    if (w.heroes < game::kMaxHeroes) w.hero[w.heroes++] = me;

    if (out.n < pr::kSnapAbilities && me.slot[0].kit) {
        pr::AbilityValues& a = out.ability[out.n++];
        a = {};
        a.ability = kDagger;
        a.pawn = kMe;
        a.id = pr::ability_id(me.slot[0].kit->id);
        pr::Named& v = a.value[a.n++];
        snprintf(v.name, sizeof v.name, "Damage");
        v.value = 505;
        v.base = 65;
        v.has_base = true;
        v.source = pr::Source::Live;
    }

    // Spirit power, spirit damage out, spirit resist and barrier; every
    // other stat read as 0.
    auto put = [&](uint32_t pawn, float power, float resist, float barrier) {
        if (out.heroes >= pr::kSnapHeroes) return;
        pr::HeroStats& s = out.hero[out.heroes++];
        s = {};
        s.pawn = pawn;
        for (int i = 0; i < st::kForScriptsCount; ++i) {
            const char* k = st::kForScripts[i].key;
            s.value[i] = !strcmp(k, "spirit_power") ? power : !strcmp(k, "spirit_resist") ? resist : 0;
            s.known |= 1u << i;
        }
        s.barrier = barrier;
        s.has_barrier = true;
    };
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        const bool abrams = !strcmp(h.name, "Abrams");
        put(h.handle, h.handle == kMe ? 200.f : 40.f, abrams ? 25.f : 10.f, abrams ? 50.f : 0.f);
    }
}

void props(game::World& w) {
    auto add = [&](game::UnitKind k, V3 at, uint8_t variant, int hp, int max_hp, bool dormant) {
        if (w.units >= game::kMaxUnits) return;
        game::Unit u{};
        u.handle = 0x9000 + (uint32_t)w.units;
        u.kind = k;
        u.variant = variant;
        u.origin = at;
        u.health = hp;
        u.max_health = max_hp;
        u.alive = hp > 0;
        u.dormant = dormant;
        if (k == game::UnitKind::Sinner) {
            u.state = 1;
            u.souls_per_hit = 22;
            u.team = 4;    // neutral
            u.mins = {-40, -40, 0};
            u.maxs = {40, 40, 120};
        } else {
            u.mins = {-20, -20, 0};
            u.maxs = {20, 20, 40};
        }
        w.unit[w.units++] = u;
    };
    add(game::UnitKind::Crate, {300, 120, 0}, game::roster::kPlain, 1, 1, false);
    add(game::UnitKind::Crate, {700, 380, 0}, game::roster::kHideout, 1, 1, false);
    add(game::UnitKind::Crate, {240, -200, 0}, game::roster::kPlain, 0, 1, false);   // broken
    add(game::UnitKind::Sinner, {900, -160, 0}, game::roster::kPlain, 3000, 3000, false);
    add(game::UnitKind::Sinner, {-2400, 1800, 0}, game::roster::kHideout, 3000, 3000, true);
}

namespace {

struct Coin { const char *id, *symbol, *name; double price, cap, volume, ath; int rank; double drift; };
constexpr Coin kCoins[] = {
    {"bitcoin", "btc", "Bitcoin", 91234.56, 1.81e12, 3.12e10, 126080, 1, .031},
    {"ethereum", "eth", "Ethereum", 3187.42, 3.84e11, 1.71e10, 4946.05, 2, -.022},
    {"monero", "xmr", "Monero", 412.87, 7.61e9, 1.12e8, 517.62, 18, .054},
};

// A stable made-up walk: a few slow waves and a drift.
double wave(const Coin& c, double i, double n) {
    return c.price * (1 + .011 * std::sin(i * .071) + .006 * std::sin(i * .29 + 1) + .003 * std::sin(i * 1.7) +
                      c.drift * (i / n - 1));
}

} // namespace

bool coingecko(const std::string& host, const std::string& path, int& status, std::string& body) {
    if (host != "api.coingecko.com") return false;
    status = 200;
    const double now_s = (double)time(nullptr);
    if (path.find("/coins/markets") != std::string::npos) {
        nlohmann::json all = nlohmann::json::array();
        for (const Coin& c : kCoins) {
            if (path.find(c.id) == std::string::npos) continue;
            const double day_ago = wave(c, 0, 288);   // the day chart's first point
            all.push_back({
                {"id", c.id}, {"symbol", c.symbol}, {"name", c.name},
                {"current_price", c.price}, {"market_cap", c.cap}, {"market_cap_rank", c.rank},
                {"total_volume", c.volume}, {"high_24h", c.price * 1.018}, {"low_24h", c.price * .974},
                {"price_change_24h", c.price - day_ago},
                {"price_change_percentage_24h", (c.price / day_ago - 1) * 100},
                {"price_change_percentage_1h_in_currency", c.drift * 9},
                {"price_change_percentage_24h_in_currency", (c.price / day_ago - 1) * 100},
                {"price_change_percentage_7d_in_currency", c.drift * 160},
                {"ath", c.ath}, {"ath_change_percentage", (c.price / c.ath - 1) * 100},
                {"last_updated", "2026-12-15T12:00:00.000Z"},
            });
        }
        body = all.dump();
        return true;
    }
    for (const Coin& c : kCoins) {
        const std::string chart = std::string("/coins/") + c.id + "/market_chart";
        if (path.find(chart) == std::string::npos) continue;
        int days = 1;
        if (const size_t at = path.find("days="); at != std::string::npos) days = std::max(1, atoi(path.c_str() + at + 5));
        // As CoinGecko gives it: 5-minute points for a day, hourly past that.
        const int step = days <= 1 ? 300 : 3600;
        const int n = days * 86400 / step;
        nlohmann::json prices = nlohmann::json::array();
        for (int i = 0; i <= n; ++i)
            prices.push_back({(now_s - (n - i) * step) * 1000.0, i == n ? c.price : wave(c, i * (288.0 / n), 288)});
        body = nlohmann::json{{"prices", prices}}.dump();
        return true;
    }
    status = 404;
    body = R"({"error":"coin not found"})";
    return true;
}

// ---- players ---------------------------------------------------------------------

namespace {
constexpr uint64_t kFakeSteam = 76561190000000000ull;   // below the first individual account id

struct Seat {
    const char *name, *hero;   // hero: a display name; null = only watching
    int team, level, souls, k, d, a, damage, objective, healing;
    bool bot = false, dead = false, gone = false;
};
const Seat kSeats[] = {
    {"nightowl", "Haze", 2, 21, 41250, 11, 3, 7, 38400, 9100, 1200},
    {"Pebble", "Abrams", 2, 18, 33900, 4, 5, 13, 21800, 14200, 11800},
    {"sorrel_", "Ivy", 2, 17, 30100, 3, 4, 16, 15300, 6200, 19400, false, true},
    {"Kestrel", "Grey Talon", 2, 19, 35600, 8, 6, 5, 29900, 4100, 800},
    {"Bot Dynamo", "Dynamo", 2, 15, 24800, 1, 7, 10, 9800, 3300, 6100, true},
    {"Caf\xC3\xA9 Noir", "Lash", 2, 16, 27400, 6, 8, 9, 22100, 2600, 400},
    {"moth.exe", "Vindicta", 3, 20, 39900, 12, 4, 4, 36100, 5200, 300},
    {"tidepool", "Infernus", 3, 18, 34100, 7, 6, 8, 31200, 7700, 2200},
    {"GLASSHOUSE", "Shiv", 3, 17, 31800, 9, 7, 6, 27300, 3900, 4100},
    {"Wren", "Kelvin", 3, 15, 25200, 2, 5, 18, 11700, 5800, 24600},
    {"quietly_loud", "Wraith", 3, 16, 28600, 5, 9, 7, 24400, 3100, 900, false, false, true},
    {"Bramble", "Bebop", 3, 17, 30400, 4, 6, 14, 18800, 8800, 1500},
    {"Otterpop", nullptr, 0},
    {"lowtide", nullptr, 0},
    {"caster", nullptr, 0},
};
} // namespace

void players(game::players::Snapshot& out, int watchers) {
    out = {};
    out.serial = 1;
    int n = 0;
    for (const Seat& s : kSeats) {
        game::players::Player& p = out.player[n];
        p.controller = 0x2000 + (uint32_t)n;
        p.steam_id = s.bot ? 0 : kFakeSteam + 1 + (uint64_t)n;
        name(p.name, sizeof p.name, s.name);
        p.hero = s.hero ? game::kit::hero_named(s.hero) : nullptr;
        p.team = s.hero ? s.team : 1;
        p.local = n == 0;
        p.connected = !s.gone;
        p.playing = s.hero != nullptr;
        p.alive = p.playing && !s.dead;
        p.level = s.level;
        p.souls = s.souls;
        p.kills = s.k;
        p.deaths = s.d;
        p.assists = s.a;
        p.hero_damage = s.damage;
        p.objective_damage = s.objective;
        p.healing = s.healing;
        p.camera = p.playing ? game::players::Camera::Own : game::players::Camera::Other;
        ++n;
    }
    // The relay: a name and a camera, nothing else.
    game::players::Player& relay = out.player[n];
    relay.controller = 0x2000 + (uint32_t)n;
    name(relay.name, sizeof relay.name, "SourceTV");
    relay.relay = relay.connected = true;
    relay.camera = game::players::Camera::Chase;
    ++n;
    out.count = n;
    // Who watches you, in this order: the dead teammate (sorrel_) in first
    // person, then the relay. The spectators watch someone else.
    game::players::Player* on_you[] = {&out.player[2], &relay};
    out.player[2].camera = game::players::Camera::InEye;
    for (int i = 0; i < 2 && i < watchers; ++i) {
        on_you[i]->watching_you = true;
        ++out.watchers;
    }
    out.player[n - 4].camera = game::players::Camera::Chase;   // Otterpop, on an enemy
}

void avatars(const game::players::Snapshot& s) {
    // A diagonal two-tone ground with a lighter disc: enough to read as a
    // picture at 30 px.
    const uint32_t tones[][2] = {{0x3b82f6, 0x1e3a8a}, {0xf59e0b, 0x7c2d12}, {0x10b981, 0x064e3b},
                                 {0xec4899, 0x581c87}, {0x94a3b8, 0x1e293b}, {0xef4444, 0x450a0a}};
    constexpr int kSize = 64;
    static uint8_t px[kSize * kSize * 4];
    int k = 0;
    for (int i = 0; i < s.count; ++i) {
        const game::players::Player& p = s.player[i];
        if (!p.steam_id || p.relay) continue;
        if (i == 3) continue;   // Kestrel's hasn't come yet
        const uint32_t a = tones[k % 6][0], b = tones[k % 6][1];
        ++k;
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x < kSize; ++x) {
                const float t = (x + y) / (2.f * kSize);
                const float dx = x - kSize * .5f, dy = y - kSize * .42f;
                const bool disc = dx * dx + dy * dy < (kSize * .22f) * (kSize * .22f) ||
                                  (y > kSize * .7f && dx * dx < (kSize * .34f) * (kSize * .34f));
                uint8_t* o = px + (y * kSize + x) * 4;
                for (int c = 0; c < 3; ++c) {
                    const int sh = 16 - 8 * c;
                    float v = ((a >> sh) & 255) * (1 - t) + ((b >> sh) & 255) * t;
                    if (disc) v = v * .45f + 255 * .55f;
                    o[c] = (uint8_t)v;
                }
                o[3] = 255;
            }
        steam::put_avatar(p.steam_id, px, kSize, kSize);
    }
}

} // namespace gk::scene
