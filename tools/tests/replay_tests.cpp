// End-to-end synthetic replays. Times are relative to the newest command.
// The only inputs are byte buffers, command samples and movement fixtures.
#include "features/combat/counter.h"
#include "features/combat/forecast.h"
#include "features/combat/guards.h"
#include "features/combat/sidestep.h"
#include "features/dodge/ledger.h"
#include "game/fired.h"
#include "game/kit.h"
#include "tools/tests/simulation_inputs.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sstream>
#include <utility>

using namespace gk;
using namespace gk::test;

namespace {
namespace fd = game::fired;
namespace th = combat::threats;
namespace co = combat::counter;
namespace gd = combat::guards;
namespace ss = combat::sidestep;
namespace net = game::net;

// Deliberately synthetic field numbers. Descriptor lookup has a separate
// installed-image test. An unknown field exercises forward compatibility.
constexpr fd::Numbers fields{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
using Bytes = std::vector<uint8_t>;

Bytes message(float range = 1500, float speed = 2000) {
    Bytes b;
    put_vec(b, fields.origin, 0, 0, 40);
    put_vec(b, fields.angles, 0, 0, 0);
    for (auto [field, value] : {std::pair{fields.shooter, 12}, {fields.ability, 31},
                                {fields.shot_id, 77}, {fields.as_bullet, 1}, {91u, 42}}) {
        put_tag(b, field, 0);
        put_varint(b, value);
    }
    put_float(b, fields.range, range);
    put_float(b, fields.speed, speed);
    put_float(b, fields.radius, 10);
    return b;
}

// A capture is a sequence of little endian 32-bit lengths and serialized
// CMsgFireBullets payloads. Bound allocations and reject incomplete tails.
struct ShotTotals {
    size_t seen = 0;
    size_t rejected = 0;
    size_t abilities = 0;
};

bool read_shots(std::istream& in, const fd::Numbers& schema, ShotTotals& totals) {
    totals = {};
    Bytes bytes;
    uint32_t size;
    while (in.read(reinterpret_cast<char*>(&size), sizeof size)) {
        if (!size || size > 65535) return false;
        bytes.resize(size);
        if (!in.read(reinterpret_cast<char*>(bytes.data()), size)) return false;
        ++totals.seen;
        fd::Shot shot;
        if (!fd::decode(bytes.data(), bytes.size(), schema, shot)) ++totals.rejected;
        else if (shot.as_bullet) ++totals.abilities;
    }
    return in.eof() && !in.bad() && !in.gcount() && totals.seen;
}

struct Replay {
    static constexpr double now = 10;
    net::Sample samples[16]{};
    game::Hero mover{};
    net::Clock clock{};
    th::Victim victim{};
    th::Danger danger{};
    explicit Replay(int lead = 4, int flight = 7) {
        commands(samples, 16, lead, flight);
        for (auto& s : samples) s.at += now - 15 / 64.;
        mover.origin = {1000, 0, 0};
        mover.ground = true;
        victim.handle = 7;
    }
    // No process, callback, wall clock or input device participates.
    bool read(const Bytes& bytes, double arrived, bool removed = false) {
        danger = {};
        victim.path = {};
        clock = net::from(samples, 16);
        if (!clock.known || !(arrived <= now)) return false;
        fd::Shot shot;
        if (!fd::decode(bytes.data(), bytes.size(), fields, shot)) return false;
        shot.time = arrived;
        fd::clear();
        fd::add(shot);
        if (removed) fd::remove(shot.shooter, shot.shot_id);
        fd::Shot cached;
        const int count = fd::recent(&cached, 1, now, th::kAhead);
        fd::clear();
        if (!count || cached.shooter != 12 || cached.ability != 31) return false;
        game::motion::Rules rules;
        rules.tick = clock.interval;
        if (!combat::forecast(mover, mover.origin, th::kAhead, rules, victim.path)) return false;
        const auto* ability = game::threats::by_id("ability_sleep_dagger");
        const float age = float(now - cached.time) + clock.lead_s() + clock.interval;
        if (!ability || !th::from_shot(ability, cached, age, victim, danger)) return false;
        danger.attacker = cached.shooter;
        danger.source = cached.shot_id;
        return true;
    }
};
} // namespace

GK_SIM_TEST(114, "replay: framed bullet events use a fixed schema without loading a game image") {
    const Bytes b = message();
    const uint32_t size = static_cast<uint32_t>(b.size());
    const std::string prefix(reinterpret_cast<const char*>(&size), sizeof size);
    const std::string frame = prefix + std::string(b.begin(), b.end());
    ShotTotals totals;
    std::istringstream valid(frame + frame);
    check(read_shots(valid, fields, totals) && totals.seen == 2 && totals.abilities == 2 && !totals.rejected,
          "two complete frames");
    int accepted = 0;
    for (size_t i = 1; i < frame.size(); ++i) {
        std::istringstream cut(frame + frame.substr(0, i));
        accepted += read_shots(cut, fields, totals);
    }
    check(!accepted, "no truncated final frame is accepted");
    for (const auto& corrupt : {std::string(), std::string(4, '\0'), std::string(4, '\xff')}) {
        std::istringstream input(corrupt);
        check(!read_shots(input, fields, totals), "empty or out-of-bounds capture");
    }
    std::istringstream mixed(frame + prefix + std::string(size, '\0') + frame);
    check(read_shots(mixed, fields, totals) && totals.seen == 3 && totals.rejected == 1 && totals.abilities == 2,
          "a malformed message cannot contaminate the following frame");

    // An optional offline capture uses the numbered fields of the recorded
    // schema. These numbers apply only to this fixture format.
    if (const char* path = std::getenv("GK_REPLAY_SHOTS"); path && *path) {
        constexpr fd::Numbers recorded{1, 2, 5, 7, 9, 10, 11, 15, 18, 19, 21, 22, 23, 25, 0};
        std::ifstream file(path, std::ios::binary);
        const bool complete = read_shots(file, recorded, totals);
        check(complete && !totals.rejected, "recorded bullet events",
              "%zu events, %zu ability bullets, %zu rejected", totals.seen, totals.abilities, totals.rejected);
    }
}

GK_SIM_TEST(114, "replay: incomplete byte streams and stale entries cannot reuse a decoded shot") {
    const Bytes b = message();
    fd::Shot shot;
    check(fd::decode(b.data(), b.size(), fields, shot), "a complete event decodes");
    int errors = 0;
    for (size_t n = 0; n < b.size(); ++n) {
        // Complete prefixes may omit optional fields. A cut through a
        // field or a missing required value must never retain old data.
        shot.shot_id = 123;
        shot.speed = 9999;
        const bool decoded = fd::decode(b.data(), n, fields, shot);
        if (decoded && (!game::pb::valid(b.data(), n) || shot.shooter != 12)) ++errors;
        if (!decoded && (shot.shooter != -1 || shot.shot_id || shot.speed || shot.as_bullet)) ++errors;
        if (shot.shot_id == 123 || shot.speed == 9999) ++errors;
    }
    check(!errors, "every packet prefix has an independent result", "%zu prefixes", b.size());
    check(!fd::decode(nullptr, 1, fields, shot) && !fd::decode(b.data(), b.size(), {}, shot),
          "a missing buffer or schema cannot be decoded");
    auto broken = b;
    put_tag(broken, fields.origin, 2);
    put_varint(broken, 2);
    put_tag(broken, 1, 0);
    put_varint(broken, 1);
    check(!fd::decode(broken.data(), broken.size(), fields, shot), "wrong coordinate wire type");
    for (float v : {NAN, INFINITY, -INFINITY}) {
        broken = b;
        put_vec(broken, fields.origin, 0, v, 40);
        check(!fd::decode(broken.data(), broken.size(), fields, shot), "nonfinite origin");
    }
    fd::clear();
    for (int i = 0; i < 132; ++i) {
        shot.time = 20 + i / 64.;
        shot.shot_id = i;
        fd::add(shot);
    }
    fd::Shot got[130];
    const int count = fd::recent(got, 130, 22, 2);
    check(count == 125 && got[0].shot_id == 128 && got[count - 1].shot_id == 4,
          "wrapped history excludes future samples and discarded entries");
    check(!fd::recent(nullptr, 1, 22, 2) && !fd::recent(got, 1, NAN, 2) &&
          !fd::recent(got, 1, 22, NAN), "invalid history reads yield nothing");
    fd::clear();
}

GK_SIM_TEST(114, "replay: protobuf through the network clock, movement, contact and protection") {
    const Bytes b = message();
    // At 2000 units/s the front of this synthetic sphere first touches
    // the capsule at x=974. This oracle uses no flight or sweep helpers.
    constexpr double contact = 974. / 2000;
    std::ofstream log(folder() + "/contact.csv");
    log << "lead_ticks,in_flight,receipt_age_ticks,expected_seconds,observed_seconds,contact\n";
    for (int lead : {0, 2, 7, 12}) {
        for (int flight : {1, 7, 16}) {
            Replay r(lead, flight);
            int errors = 0, first = -1;
            for (int ticks = 0; ticks <= 52; ++ticks) {
                const double expected = contact - (ticks + lead + 1) / 64.;
                const bool touching = expected >= -52. / 2000;
                const bool seen = r.read(b, Replay::now - ticks / 64.);
                const auto& d = r.danger;
                log << lead << ',' << flight << ',' << ticks << ',' << expected << ',';
                if (seen) log << d.earliest;
                log << ',' << seen << '\n';
                if (seen != touching || (seen && (!d.line || !d.sure || d.source != 77 ||
                    d.attacker != 12 || d.victim != 7 || std::abs(d.earliest - std::fmax(0., expected)) > .0001))) {
                    if (!errors++) first = ticks;
                }
            }
            check(!errors, "age counts receipt delay, lead and one interpolation tick exactly once",
                  "lead %d, in flight %d, errors %d, first bad tick %d", lead, flight, errors, first);
        }
    }
    log.close();
    check(bool(log), "wrote the contact trace");
    Replay r;
    const bool contact_seen = r.read(b, Replay::now - 16 / 64.);
    check(contact_seen, "a fresh path still intersects");
    if (!contact_seen) return;
    const auto& d = r.danger;
    const auto duration = [](void*, const char* key, float& seconds) {
        seconds = 1.4f;
        return !std::strcmp(key, "AbilityDuration");
    };
    ss::Me me;
    me.feet = r.mover.origin;
    me.body = r.victim.body;
    ss::Pick pick;
    check(ss::due(d, me, {}, .2f, 8, pick) && pick.standing <= 0, "a clear sidestep exists");
    for (const char* id : {"citadel_ability_void_sphere", "citadel_ability_tengu_stone_form"}) {
        const auto* guard = gd::find(id);
        co::Cover cover;
        const bool known = guard && guard->cover(duration, nullptr, cover);
        check(known && co::decide(&d, 1, cover, .2f, co::Against::Disables) == 0,
              "the same decoded event fits the protective window", "%s", id);
        if (!known) continue;
        dodge::Ledger ledger;
        const int owner = gd::index_of(id);
        ledger.answer(d, owner, Replay::now);
        check(ledger.taken(d, dodge::kByDash, Replay::now), "one response reserves the event");
        ledger.take_back(owner, Replay::now);
        check(!ledger.taken(d, dodge::kByDash, Replay::now), "a refusal releases the reservation");
        ledger.answer(d, dodge::kByDash, Replay::now);
        check(ledger.taken(d, owner, Replay::now) && !ledger.taken(d, owner, Replay::now + 1),
              "the reverse reservation expires");
    }
}

GK_SIM_TEST(114, "replay: invalid packets and interrupted observations leave no previous contact") {
    Replay r;
    const auto b = message();
    constexpr double now = Replay::now;
    check(r.read(b, now), "valid event before the disruption");
    auto absent = [&](const Bytes& input, double at = Replay::now, bool removed = false) {
        return !r.read(input, at, removed) && !r.danger.threat && !r.danger.line && !r.danger.sure;
    };
    check(absent(b, now, true), "a removal cancels the matching report");
    check(absent(b, now - 4) && absent(b, now + .01), "stale and future packets");
    check(absent(message(900)), "actual range stops short");
    check(absent(message(NAN)) && absent(message(1500, INFINITY)), "bad overrides never become defaults");
    auto broken = b;
    broken.pop_back();
    check(absent(broken), "truncated outer field");
    broken = b;
    put_tag(broken, fields.angles, 2);
    put_varint(broken, 1);
    broken.push_back(0x0d);
    check(absent(broken), "truncated nested angle cannot reuse a valid direction");
    broken = b;
    put_tag(broken, fields.speed, 0);
    put_varint(broken, 0);
    check(absent(broken), "wrong wire type for speed");
    r.mover.velocity.y = 400;
    check(absent(b), "movement clears the same trajectory");
    r.mover.velocity.y = NAN;
    check(absent(b), "missing motion cancels evaluation");
    r.mover.velocity = {};
    for (auto& s : r.samples) s.acked = 0;
    check(absent(b), "missing clock stays unknown");
    r = Replay{};
    check(r.read(b, now), "clean observations recover");
}

GK_SIM_TEST(114, "replay: sample base cast shapes at fixed locations across every kit") {
    // Keep all positions in metres in the trace. A separate reference
    // compares these results with the shape fields in the ability data.
    // No placement or selected victim is invented for a missing input.
    constexpr float metre = 39.37f;
    constexpr V3 probes[] = {
        {2, 0, 0}, {6, 0, 0}, {8, 0, 0}, {8, 2, 0}, {8, -2, 0}, {8, 7, 0},
        {0, 6, 0}, {-6, 0, 0}, {12, 0, 0}, {15, 0, 0}, {17, 0, 0}, {24, 0, 0},
    };
    std::ofstream log(folder() + "/geometry.csv");
    log << "ability,forward_m,left_m,body_radius_m,model_contact\n";
    th::Caster c;
    c.handle = 3;
    c.aim = {1, 0, 0};
    c.eye = {0, 0, 36};
    th::Victim v;
    v.handle = 7;
    size_t sampled = 0;
    int invalid = 0;
    for (const auto& a : game::kit::abilities()) {
        const auto* t = game::threats::by_id(a.id);
        if (!t) continue;
        ++sampled;
        for (const auto point : probes) {
            game::Hero h;
            h.origin = point * metre;
            h.ground = true;
            if (!combat::forecast(h, h.origin, th::kAhead, {}, v.path)) {
                ++invalid;
                continue;
            }
            th::Danger d;
            const bool contact = th::from_cast(*t, c, {t->delay, t->channel}, v, d);
            if (contact && (d.threat != t || d.victim != v.handle || d.attacker != c.handle ||
                            !(d.earliest >= 0 && d.latest >= d.earliest) || !std::isfinite(d.latest))) ++invalid;
            log << a.id << ',' << point.x << ',' << point.y << ',' << v.body.radius / metre << ',' << contact << '\n';
        }
    }
    log.close();
    check(bool(log) && sampled && sampled == game::kit::abilities().size(), "every ability sampled",
          "%zu abilities, %zu probes each", sampled, std::size(probes));
    check(!invalid, "each reported contact has finite ordered times and belongs to the sampled actors",
          "%d malformed results", invalid);
}
