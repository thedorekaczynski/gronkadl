// game/layout.h - the engine layout the schema does not publish.
//
// Everything with a schema name lives in game/fields.h and is resolved by
// name at runtime. What is here has no name to resolve: container ABI,
// private engine structs and signatures. Each value says what it is and how
// it was found, so it can be found again when an update moves it. gk_tests
// checks every signature, shape and body against the installed client.
#pragma once
#include <cstddef>
#include <cstdint>

namespace gk::game::layout {

// ---- signatures (client.dll) ----
// mov rbx,[rip+CGameEntitySystem*]; mov [rip+..],rbx; movsxd r14,[rbx+..]
// RIP displacement at +3, instruction length 7.
inline constexpr const char* kEntitySystemSig = "48 8B 1D ? ? ? ? 48 89 1D ? ? ? ? 4C 63 B3";
// mov [rip+CViewRender*],rax; mov rcx,rax; test rax,rax - the constructor's
// store of the CViewRender global. Displacement at +3, length 7.
inline constexpr const char* kViewRenderSig = "48 89 05 ? ? ? ? 48 8B C8 48 85 C0";
// CCitadelInput::CreateMove(this, uint32 split, char): test edx,edx; jne far;
// mov rax,rsp; mov [rax+18h],r8b. Unique in client.dll.
inline constexpr const char* kCreateMoveSig = "85 D2 0F 85 ? ? ? ? 48 8B C4 44 88 40 18";

// ---- the command seam: CreateMove's own calls (game/command.h) ----
// Each is found from CreateMove's body and accepted by what it does, not where
// it is. gk_tests maps the installed client and runs the resolver on it.
//
// split index -> input context: xor eax,eax; cmp ecx,-1; cmove ecx,eax;
// movsxd rax,ecx; lea rcx,[rip+table]; mov rax,[rcx+rax*8]; ret. A plain
// table read, so the context is read from the table rather than called for.
inline constexpr const char* kSplitContextShape = "33 C0 83 F9 FF 0F 44 C8 48 63 C1 48 8D 0D ? ? ? ? 48 8B 04 C1 C3";
inline constexpr int kSplitTableLea = 11;   // lea rcx,[rip+disp32]: disp at +3, length 7
// GetUserCmd(context, number): its body holds the /150 reciprocal, the *150
// for the modulus and the entry stride, and opens with a call to the ring
// base accessor at +8.
inline constexpr const char* kGetUserCmdReciprocal = "B8 B5 81 4E 1B";        // mov eax,1B4E81B5h
inline constexpr const char* kGetUserCmdModulus = "69 C2 96 00 00 00";        // imul eax,edx,96h
inline constexpr const char* kGetUserCmdStride = "48 69 C0 A8 00 00 00";      // imul rax,rax,0A8h
inline constexpr int kGetUserCmdRingCall = 8;
// The ring base accessor (rcx = input context): push r14; push r15;
// sub rsp,48h; lea rdx,[rsp+68h]; call <local split slot>. Returns the ring,
// allocating it if absent; after CreateMove has built a command it is there.
inline constexpr const char* kRingBaseShape = "41 56 41 57 48 83 EC 48 48 8D 54 24 68 E8";

// ---- the command ring ----
// CUserCmd and the protobuf messages it carries (CCitadelUserCmdPB,
// CBaseUserCmdPB), from the serializers and the classes' generated layouts.
// Count and stride are also GetUserCmd's constants above, so the shape check
// covers them.
inline constexpr int kCommandRing = 150;
inline constexpr int kCommandStride = 0xA8;
inline constexpr int kCommandNumber = 0x08;    // CUserCmd: uint32, what GetUserCmd compares
inline constexpr int kCommandMessage = 0x10;   // CUserCmd: CCitadelUserCmdPB, inline
inline constexpr int kMessageBase = 0x38;      // CCitadelUserCmdPB: CBaseUserCmdPB*
inline constexpr int kMessageCamera = 0x40;    // CCitadelUserCmdPB: CMsgVector* camera_pos, the shot's origin
inline constexpr int kVectorX = 0x18;          // CMsgVector: x, y, z floats
inline constexpr int kBaseButtons = 0x38;      // CBaseUserCmdPB: CInButtonStatePB*
inline constexpr int kBaseViewAngles = 0x40;   // CBaseUserCmdPB: CMsgQAngle*
inline constexpr int kBaseClientTick = 0x54;   // CBaseUserCmdPB: int32
inline constexpr int kBasePawn = 0x84;         // CBaseUserCmdPB: uint32 pawn handle
inline constexpr int kAnglePitch = 0x18;       // CMsgQAngle: pitch, yaw, roll floats
inline constexpr int kButtonWords = 0x18;      // CInButtonStatePB: three uint64 bitplanes

// Movement, written live by the Stone Form steer (features/abilities/stone.cpp);
// the has-bits are the ones the message's serializer tests.
inline constexpr int kMessageHasBits = 0x10;   // CCitadelUserCmdPB: uint32
inline constexpr uint32_t kMessageHasBase = 0x1;
inline constexpr int kBaseHasBits = 0x10;      // CBaseUserCmdPB: uint32
inline constexpr uint32_t kBaseHasForward = 0x40, kBaseHasLeft = 0x80;
inline constexpr int kBaseSubticks = 0x18;     // CBaseUserCmdPB: repeated CSubtickMoveStep (count +8, elements +0x10)
inline constexpr int kRepeatedCount = 0x08, kRepeatedElements = 0x10;   // elements[0] is the capacity; entries from [1]
inline constexpr int kSubtickButton = 0x18;    // CSubtickMoveStep: uint64 button
inline constexpr int kSubtickAnalog = 0x28;    // CSubtickMoveStep: analog forward, left deltas (floats)
inline constexpr int kBaseForward = 0x58;      // CBaseUserCmdPB: forwardmove, leftmove floats in [-1, 1]
inline constexpr int kCommandNativeButtons = 0x78;   // CUserCmd: CInButtonState (+0x70) bitplanes at +8
// An ability press, as a key press records it: the slot's
// button held and pressed (planes 0 and 1, EInButtonState UP_DOWN) in both
// records, its bit in execute_ability_indices, and the has-bits for both.
inline constexpr int kMessageExecute = 0x50;            // CCitadelUserCmdPB: int32 execute_ability_indices
inline constexpr uint32_t kMessageHasExecute = 0x8;
inline constexpr uint32_t kBaseHasButtons = 0x2;
inline constexpr int kButtonHasBits = 0x10;             // CInButtonStatePB: uint32
inline constexpr uint32_t kButtonHasHeldPressed = 0x3;  // planes 0 and 1
inline constexpr uint64_t kAbilityKey[4] = {1ull << 33, 1ull << 34, 1ull << 35, 1ull << 36};   // IN_ABILITY1..4
// IN_FORWARD, IN_BACK, IN_MOVELEFT, IN_MOVERIGHT: the keys a written move replaces.
inline constexpr uint64_t kForwardKey = 8, kBackKey = 16, kLeftKey = 512, kRightKey = 1024;
inline constexpr uint64_t kPlanarKeys = kForwardKey | kBackKey | kLeftKey | kRightKey;

// ---- CGameEntitySystem ----
// The constructor fills a 64-pointer chunk table at +0x10; each chunk holds
// 512 CEntityIdentity records (their size comes from the schema). A handle's
// low 15 bits are the index: chunk = index >> 9, slot = index & 511.
inline constexpr int kChunkTable = 0x10;
inline constexpr int kChunks = 64;
inline constexpr int kChunkSlots = 512;
// The resolver compares the handle with the uint32 just before
// m_nameStringTableIndex: identity + (nameStringableIndex - 4).
inline constexpr int kIdentityHandleBeforeName = 4;

// ---- CModelState / CModel (bones) ----
// CModelState's runtime CTransform array: a pointer at m_modelState + 0x80,
// stride 0x20, position first. Disassembly and live layout; guarded by the
// rig checks (game/rig.h) rather than trusted.
inline constexpr int kBoneArrayInModelState = 0x80;
inline constexpr int kBoneStride = 0x20;
// CModel, through m_hModel's ResourceBinding_t: bone-name pointers and their
// count, int16 parents and their count. The two counts must agree.
inline constexpr int kModelBoneNames = 0x168;
inline constexpr int kModelBoneNameCount = 0x170;
inline constexpr int kModelBoneParents = 0x180;
inline constexpr int kModelBoneParentCount = 0x188;

// ---- CViewRender ----
// Vfunc 7 returns object + 0x10 for the active slot; the screen
// view-projection matrix is +0x288 into that view setup. Tried first, then
// checked against the pawn's eye angles (game/view.cpp).
inline constexpr int kActiveView = 0x10;
inline constexpr int kScreenMatrix = 0x288;
inline constexpr int kViewSweepBytes = 0x2000;

// ---- the engine's point trace (game/trace.h) ----
// The chain is found from ONE native caller that sets up a trace; everything
// else is a call at a fixed instruction offset from there, and each function
// is accepted only if its whole body hashes as below (TraceBody). Any byte
// changed in one of them turns traces off with the reason in the log, rather
// than calling a function whose contract may have moved. gk_tests checks the
// installed build.
//
// lea rcx,[rbp-10h]; call <ray>; mov rcx,[rip+<manager>]; ...
// mov qword [rsp+28h],3001h (its own mask); ...; call <entity trace>
inline constexpr const char* kTraceSite =
    "48 8D 4D F0 E8 ? ? ? ? 48 8B 0D ? ? ? ? 48 8D 45 40 48 89 44 24 30 48 8D 55 F0 "
    "48 C7 44 24 28 01 30 00 00 4C 8B CF 4C 8B C3 4C 89 64 24 20 E8 ? ? ? ?";
inline constexpr int kTraceRayCall = 0x4;      // in the site: call <ray constructor>
inline constexpr int kTraceManagerLoad = 0x9;  // in the site: mov rcx,[rip+disp32], length 7
inline constexpr int kTraceEntityCall = 0x31;  // in the site: call <entity trace>
inline constexpr int kTraceFilterCall = 0x87;  // in the entity trace: call <skip filter init>
inline constexpr int kTraceRunCall = 0xAF;     // in the entity trace: call <orchestration>
inline constexpr int kTraceShapeCall = 0x13D;  // in the orchestration: call <TraceShape>
inline constexpr int kTraceResultCall = 0x1FB; // in TraceShape: call <result conversion>
inline constexpr int kTraceInitCall = 0xC1;    // in TraceShape: call <result initializer>

// Each function's whole body: its size (its unwind entry's) and FNV-1a 64.
struct TraceBody { const char* name; size_t size; uint64_t hash; };
inline constexpr TraceBody kTraceRay{"ray constructor", 0x1F, 0x7AC6EBF4C073D8ACull};
inline constexpr TraceBody kTraceEntity{"entity trace", 0xCD, 0x19CA7747BDF3681Cull};
inline constexpr TraceBody kTraceFilter{"skip filter", 0xE7, 0xB3820165D0E9F401ull};
inline constexpr TraceBody kTraceRun{"orchestration", 0x484, 0x2DA6D6DAE472BC97ull};
inline constexpr TraceBody kTraceShape{"TraceShape", 0x4CE, 0xC391ED1B2A232969ull};
inline constexpr TraceBody kTraceResult{"result conversion", 0x2CB, 0xFBBB61BB0ECFE161ull};
inline constexpr TraceBody kTraceInit{"result initializer", 0x258, 0x9A0D04AFD67E2FC4ull};

// The call: entity_trace(world, Ray*, const V3* from, const V3* to,
// skip entity, uint64 mask, out). The Ray is built by the constructor from a
// FOUR-float seed (xyz plus a radius at +0xC; zero = a point trace).
inline constexpr int kTraceRaySize = 0x40;
inline constexpr int kTraceOutSize = 0x600;
inline constexpr int kTraceHitEntity = 0x8;    // CEntityInstance*, 0 for none
inline constexpr int kTraceEnd = 0x84;         // V3
inline constexpr int kTraceFraction = 0xAC;    // float, 1 = reached the end
inline constexpr int kTraceStartSolid = 0xBB;  // uint8: the ray began inside something
// The mask: solid, hitbox, window, pass-bullets, player, NPC, debris. The
// native caller uses 0x3001 (no players or NPCs), which can't say "the
// ray reached the target" by hitting it.
inline constexpr uint64_t kTraceMask = 0x1C3003;

} // namespace gk::game::layout
