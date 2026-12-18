#pragma once
// game/sounds - the sound events the server starts on this client
// (GE_SosStartSoundEvent, in gameevents.proto): which event, by the hash of
// its name, and the entity it plays from.
//
// Some are the only sign a client gets of what another player is doing.
// Every client is sent the melee's "Player.Melee.Hold.Shared" from the
// attacker when a charge turns heavy, and "Player.Melee.Dash.Ground" when
// the heavy lunge starts; the melee ability's own fields reach only its
// owner.
//
// A name's hash is MurmurHash2 of the lowercased name with the seed
// 0x53524332 ("SRC2"), the value the message carries in soundevent_hash.
// The message's field numbers are read by name from the client's
// descriptor of the .proto file, so a renumbering doesn't go unseen.
#include "game/protobuf.h"
#include "platform/event.h"
#include <cstddef>
#include <cstdint>

namespace gk::game::sounds {

// The hash a sound event's name is sent as. Pure.
uint32_t hash(const char* name);

struct Sound {
    uint32_t hash = 0;
    int entity = -1;      // the entity it plays from; -1 for none
    double time = 0;      // when it arrived (core/clock's now)
};

// The game's main thread, as each one arrives.
inline Event<const Sound&> on_sound{"sound event"};

// CMsgSosStartSoundEvent's field numbers, by name.
struct Numbers {
    uint32_t hash = 0, entity = 0;
    bool ok() const { return hash && entity; }
};
Numbers numbers(const pb::File& gameevents);
// One message's bytes. Pure; `out.time` is left alone.
bool decode(const uint8_t* data, size_t size, const Numbers& k, Sound& out);

struct Counts { long received, decoded; };
Counts counts();

} // namespace gk::game::sounds
