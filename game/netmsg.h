#pragma once
// game/netmsg - the network messages the client receives, as their
// protobuf bytes.
//
// Each network channel (networksystem.dll's CNetChan) works through its
// queued messages in ProcessMessages, on the game's main thread. Before a
// message reaches its handlers it is offered to every message filter
// installed on the channel (INetChannel's InstallMessageFilter); a filter
// that returns true takes it. Ours returns false: it only reads.
//
// The app hooks ProcessMessages and installs the filter for the length of
// each call (added before, taken out after, on that thread), so no channel
// ever holds a pointer into this DLL between calls.
//
// A message is a CNetMessage: its vtable's slot 5 returns its id
// (`mov eax, id; ret`) and slot 1 the protobuf inside it
// (`lea rax, [rcx + offset]`). Both are read from the code, not called. The
// protobuf is written out by its own virtuals, protobuf 3.21's Message:
// ByteSizeLong (slot 7), then _InternalSerialize (slot 11) into a buffer,
// with an EpsCopyOutputStream in array mode (its end pointer first). The
// slots are trusted only on a vtable whose slot 8 reads and slot 14 writes
// the same cached-size field (GetCachedSize, SetCachedSize).
//
// Which messages: the ones in Known, their ids from the game's own enums
// (game/protobuf). The rest pass by untouched.
//
// Found by shape in networksystem.dll: CNetChan's vtable (RTTI); its
// ProcessMessages, the slot whose function names "CNetChan::ProcessMessages"
// for its profiler; Install and UninstallMessageFilter, the one slot that
// pushes onto the filter vector at the offset ProcessMessages reads and the
// one that pulls from it.
#include "core/mem.h"
#include "game/protobuf.h"
#include "platform/event.h"
#include <cstddef>
#include <cstdint>

namespace gk::game::netmsg {

// The messages read, each by its id's name in the game's enum. (The client
// registers no message class for GE_PlayerAnimEvent: it never arrives.)
enum class Known : uint8_t {
    FireBullets,            // GE_FireBullets: every bullet fired, guns and abilities
    RemoveBullet,           // GE_RemoveBullet: one ended early
    MeleeHit,               // k_EUserMsg_MeleeHit
    AbilityNotify,          // k_EUserMsg_AbilityNotify
    ImportantAbilityUsed,   // k_EUserMsg_ImportantAbilityUsed
    AbilityInterrupted,     // k_EUserMsg_AbilityInterrupted
    Damage,                 // k_EUserMsg_Damage: a hit, before and after the target's mitigation
    SoundStart,             // GE_SosStartSoundEvent: a sound event started, and the entity it plays from
    ParticleManager,        // UM_ParticleManager: a particle created, moved, attached or ended
    MapLine,                // k_EUserMsg_MapLine: a point a teammate (or you) drew on the map
    Count
};
const char* name(Known k);         // the enum value's name ("GE_FireBullets")
const char* message_of(Known k);   // its protobuf message's ("CMsgFireBullets")
const char* file_of(Known k);      // the .proto file both are in

struct Message {
    Known known;
    int id;
    const uint8_t* data;   // its protobuf bytes, valid during the event
    uint32_t size;
    double received = 0;   // core clock before copying and decoding this event
};
// The game's main thread, inside the channel's processing, once a message
// in Known is read. Subscribers copy what they keep.
inline Event<const Message&> on_message{"net message"};

// ---- found in networksystem.dll ----

struct Shapes {
    uintptr_t process = 0;    // CNetChan::ProcessMessages
    int install = -1;         // vtable slot of InstallMessageFilter
    int uninstall = -1;       // and of UninstallMessageFilter
    int32_t filters = 0;      // the filter vector's offset in CNetChan (its count; the items' pointer at +8)
    char why[160] = "";
    bool ok() const { return process && install >= 0 && uninstall >= 0 && filters > 0; }
};
// Over any image (the tests run it on the installed networksystem.dll
// mapped as data).
Shapes locate(mem::Module networksystem);

// Ids of the Known messages from client.dll's descriptors; -1 for one that
// isn't there.
struct Ids {
    int id[(int)Known::Count];
    bool any() const;
};
Ids ids(mem::Module client);

// ---- one message (pure over its code bytes; the tests feed them) ----

// A CNetMessage vtable's id and protobuf offset, from the code of its
// slots 5 and 1. False when they aren't the shapes above.
bool message_shape(const uint8_t* slot5, size_t n5, const uint8_t* slot1, size_t n1, int& id, int& proto_offset);
// A protobuf vtable's cached-size field, from the code of its slots 8 and
// 14; -1 when they aren't GetCachedSize and SetCachedSize of one field.
int cached_size_field(const uint8_t* slot8, size_t n8, const uint8_t* slot14, size_t n14);

// ---- runtime ----

// Worker, once client.dll is in: networksystem.dll's shapes and the ids.
void find(mem::Module client);
bool searched();
bool usable();
const char* status();
const Shapes& shapes();
// The client's .proto file `name`, once found (empty before).
pb::File proto(const char* name);

// The filter object to install (its vtable's slot 0 is the filter).
void* filter();
// The game's main thread: a message offered to the filter. Never takes it.
void offer(void* message);

struct Counts {
    long offered, read, refused;         // messages seen, Known ones written out, ones that failed
    long by_known[(int)Known::Count];
    char last_refusal[96];
};
Counts counts();

// Every message id offered so far and how many of each, in the order first
// seen (at most 128 ids).
struct Seen { int id; long count; };
int seen(Seen* out, int max);

} // namespace gk::game::netmsg
