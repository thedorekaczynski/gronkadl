// game/trace.h - the engine's own point trace: found, proven, and called.
//
// The chain (layout.h) is found from one native caller and accepted on one of
// two proofs:
//   Exact      every body hashes as recorded: the build it was derived on;
//   Structure  a relink: every body hashes as recorded once each instruction's
//              rip-relative displacement and 32-bit branch or call target is
//              counted as zero (masked_hash), and every call still lands on
//              the start of a function of exactly the recorded size (the
//              unwind table says where functions start and end). A relink
//              moves those addresses and nothing else; any other byte changed
//              is a code change, and refused.
// Either way the first traces in a match are a self-test (los.h) before any
// answer is believed: the result layout has to make sense in the world.
//
// Calling it is for the game's thread only (los.h enforces that): the physics
// world isn't built for a second thread querying while the game steps it.
#pragma once
#include "core/base.h"
#include "core/mem.h"

namespace gk::game::trace {

enum class Proof : uint8_t { None, Exact, Structure };

struct Chain {
    uintptr_t site = 0;      // the native caller the rest is found from
    uintptr_t manager = 0;   // the global holding the trace manager (the "world" argument)
    uintptr_t ray = 0, entity = 0, filter = 0, run = 0, shape = 0, result = 0, init = 0;
    uint64_t hash[7]{};      // the bodies as resolved, in that order: what the watchdog compares
    Proof proof = Proof::None;
    const char* why = "not resolved";
    explicit operator bool() const { return proof != Proof::None; }
};

Chain resolve(mem::Module client);
// Still the same code: the graph from the same caller, the same bytes.
// `why` says what moved.
bool intact(mem::Module client, const Chain& c, const char** why);

const char* proof_name(Proof p);

// The offsets in [at, at + n) of the bytes a relink moves: each
// instruction's rip-relative displacement and 32-bit branch or call target
// (decoded with MinHook's hde64), up to `max` into `out`. How many there
// are, or -1 when the code doesn't decode.
int relocations(uintptr_t at, size_t n, uint16_t* out, int max);
// FNV-1a 64 over [at, at + n) with those bytes counted as zero: the same for
// a body that was only relinked. False when it can't be read or decoded.
bool masked_hash(uintptr_t at, size_t n, uint64_t* out);

struct Hit {
    bool ran = false;        // the call returned (a fault, or no physics world: false)
    bool faulted = false;    // the engine's code faulted: stop calling it
    float fraction = -1;     // 1 = the ray reached its end
    uintptr_t entity = 0;    // what it hit, 0 for nothing
    bool start_solid = false;
    V3 end{};
    const char* why = "";    // when !ran
};

// Game thread. One call into the engine, guarded.
Hit run(const Chain& c, V3 from, V3 to, uintptr_t skip_entity, uint64_t mask);

enum class Verdict : uint8_t { Clear, Blocked, Bad };
// What a hit means for "can `from` see `target`": the ray reached the end, or
// it stopped ON the target. Nothing in between counts: a ray stopping a few
// units short is a hero pressed against a wall, not a hero in the open. A ray
// that started inside something, an impossible fraction, and a fault are
// Bad, not Clear.
Verdict judge(const Hit& h, uintptr_t target);

} // namespace gk::game::trace
