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
inline constexpr uint32_t kBaseHasViewAngles = 0x4;
inline constexpr int kAngleHasBits = 0x10;     // CMsgQAngle: uint32; the game clears a zero component's bit
inline constexpr uint32_t kAngleHasPitchYaw = 0x3;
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
inline constexpr uint32_t kButtonHasHeld = 0x1;         // held plane alone
inline constexpr uint32_t kButtonHasHeldPressed = 0x3;  // planes 0 and 1
inline constexpr uint64_t kAbilityKey[4] = {1ull << 33, 1ull << 34, 1ull << 35, 1ull << 36};   // IN_ABILITY1..4
inline constexpr uint64_t kAttackKey = 1;   // IN_ATTACK (Command::attack reads the same bit)
inline constexpr uint64_t kReloadKey = 1ull << 13;   // IN_RELOAD
// gk_tests checks every key here against the client's IN_ enumerators.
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
// A handle as the server sends it: and ecx,7FFFh; shr eax,15; and eax,<serial
// mask>; shl eax,<index bits>; or eax,ecx. The client keeps the same serial
// bits above its own 15-bit index, so a server handle matches a client one
// on its index and its serial cut to the mask (game/server).
inline constexpr const char* kNetHandleEncoderSig = "81 E1 FF 7F 00 00 C1 E8 0F 25 ? ? 00 00 C1 E0 ?";
inline constexpr int kNetHandleSerialMask = 10;   // the and's imm32
inline constexpr int kNetHandleIndexBits = 16;    // the shl's imm8

// The server's rewind target for a player's command (CLagCompensationManager,
// the target-time virtual): the command's client_tick when it lies within a
// window of the server's tick less the player's latency, else that tick less
// latency. The window test: andps xmm6,[abs mask]; mulss xmm6,[1000.0];
// cvttss2si eax,xmm6; cmp eax,<ms>; cmovle rbx,rcx (game/server).
inline constexpr const char* kRewindWindowSig = "0F 54 35 ? ? ? ? F3 0F 59 35 ? ? ? ? F3 0F 2C C6 3D ? ? ? ? 48 0F 4E D9";
inline constexpr int kRewindWindowScale = 11;   // the mulss's rip disp32: the float that makes milliseconds
inline constexpr int kRewindWindowMs = 20;      // the cmp's imm32

// ---- CModelState / CModel (bones) ----
// CModelState's runtime bone array: a pointer at m_modelState + 0x80, stride
// 0x20: position, scale, rotation (x y z w; game/hitboxes.h has the code that
// shows it). Disassembly and live layout; guarded by the rig checks
// (game/rig.h) rather than trusted.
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
// is accepted only if its whole body hashes as below (TraceBody), or hashes
// the same with the addresses a relink moves masked out. Any other byte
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

// Each function's whole body: its size (its unwind entry's), FNV-1a 64 of
// its bytes, and the same with every rip-relative displacement and 32-bit
// branch target counted as zero (trace::masked_hash): what a relink leaves
// alone. A body that differs only in those is accepted as relinked.
struct TraceBody { const char* name; size_t size; uint64_t hash; uint64_t masked; };
// The ray constructor moves no address, so its two hashes are one.
inline constexpr TraceBody kTraceRay{"ray constructor", 0x1F, 0x7AC6EBF4C073D8ACull, 0x7AC6EBF4C073D8ACull};
inline constexpr TraceBody kTraceEntity{"entity trace", 0xCD, 0x19CA7747BDF3681Cull, 0x834A4228AC6F840Cull};
inline constexpr TraceBody kTraceFilter{"skip filter", 0xE7, 0xB3820165D0E9F401ull, 0x50B6743271AC352Eull};
inline constexpr TraceBody kTraceRun{"orchestration", 0x484, 0x2DA6D6DAE472BC97ull, 0x1E450DAA2EB3CAE9ull};
inline constexpr TraceBody kTraceShape{"TraceShape", 0x4CE, 0xC391ED1B2A232969ull, 0x64B93E2F84B5CDDEull};
inline constexpr TraceBody kTraceResult{"result conversion", 0x2CB, 0xFBBB61BB0ECFE161ull, 0x29E06A007FB39769ull};
inline constexpr TraceBody kTraceInit{"result initializer", 0x258, 0x9A0D04AFD67E2FC4ull, 0x2D1933126FB73801ull};

// The call: entity_trace(world, Ray*, const V3* from, const V3* to,
// skip entity, uint64 mask, out). The Ray is built by the constructor from a
// FOUR-float seed (xyz plus a radius at +0xC; zero = a point trace).
inline constexpr int kTraceRaySize = 0x40;
inline constexpr int kTraceOutSize = 0x600;
inline constexpr int kTraceHitEntity = 0x8;    // CEntityInstance*, 0 for none
inline constexpr int kTraceEnd = 0x84;         // V3
inline constexpr int kTraceFraction = 0xAC;    // float, 1 = reached the end
inline constexpr int kTraceStartSolid = 0xBB;  // uint8: the ray began inside something
// The mask: solid, hitbox, window, pass-bullets, player, NPC, debris (layers
// 0, 1, 12, 13, 18, 19, 20 in vphysics2's own numbering). The native caller
// uses 0x3001 (no players or NPCs), which can't say "the ray reached the
// target" by hitting it. The game's own sight check (server 0xD47630)
// traces solid, blocklos, window, pass-bullets, player, NPC and its veils'
// layer, so a window and a grating hide what's behind them as the game's
// sight does. Its gratings that bullets pass through (they exclude
// Citadel_Bullet) block sight here as they do there.
inline constexpr uint64_t kTraceMask = 0x1C3003;
// The world alone: the native caller's mask.
inline constexpr uint64_t kWorldMask = 0x3001;
// Cosmic Veils alone: what their collision interacts as (Citadel_Obscured,
// layer 48; the map's static collision quads, each also blocklos). The
// game's own sight check (server 0xD47630, the client's twin) traces with
// it; bullets, abilities and projectiles pass them. Neither mask above has
// it, so only sight asks for it.
inline constexpr uint64_t kVeilMask = 1ull << 48;

// ---- an ability's property views (game/properties.h) ----
// Each ability class keeps a view per property its code reads: built in its
// constructor by one initializer, listed in a global CUtlVector of view
// pointers (count at +0, data at +8, allocation count at +0x10), and taken
// out of it again when the view is destroyed. The value is the evaluator's
// to give: it rereads the owner's stats when its cache is stale.
//
// The initializer: owner handle cleared (mov dword [rcx+10h],-1), then the
// rest of the view zeroed; it interns the name into +0x30 (lea rdx,[rcx+30h])
// and stores the owner's handle (mov [rsi+10h],ecx).
inline constexpr const char* kViewInitSig = "C7 41 10 FF FF FF FF 4C 89 31 48 8B FA 4C 89 71 08";
inline constexpr const char* kViewInitName = "48 8D 51 30";            // lea rdx,[rcx+30h]
inline constexpr const char* kViewInitOwner = "89 4E 10";              // mov [rsi+10h],ecx
// The append: movsxd rax,[rip+count]; mov ecx,[rip+allocation count].
inline constexpr const char* kViewInitAppend = "48 63 05 ? ? ? ? 8B 0D";
inline constexpr int kViewArrayData = 0x8, kViewArrayAlloc = 0x10;
// The remover: a linear search of the array for the view, then the rest
// moved down one. mov ecx,[rip+count] ... mov r9,[rip+data]; cmp [rax],rdi.
inline constexpr const char* kViewRemoveSig =
    "8B 0D ? ? ? ? 85 C9 7E ? 4C 8B 0D ? ? ? ? 49 8B C1 48 39 38 74 ? FF C3 48 83 C0 08 3B D9 7C";
inline constexpr int kViewRemoveData = 0xA;    // in the remover match: mov r9,[rip+disp32], length 7
// The evaluator: float (view, context 0). Refreshes the view (dl = 1), then
// recomputes into +0x38 unless its cache byte at +0xAC still holds.
inline constexpr const char* kViewEvaluateSig =
    "48 89 5C 24 20 56 57 41 56 48 83 EC 70 4C 8B F2 48 8B D9 B2 01 E8 ? ? ? ? 80 BB AC 00 00 00 00";
inline constexpr const char* kViewEvaluateStore = "F3 0F 11 43 38 C6 83 AC 00 00 00 00";   // movss [rbx+38h]; cache byte off
inline constexpr const char* kViewEvaluateOwner = "48 8D 4B 10 E8";        // lea rcx,[rbx+10h]; call <handle to entity>
inline constexpr int kViewOwner = 0x10;        // uint32 entity handle of the ability that owns it
inline constexpr int kViewName = 0x30;         // const char*, the property's name in the game's string pool
inline constexpr int kViewsMax = 1 << 16;      // more views than this is not the array

// ---- a value with no ability entity (game/properties.h, "formula") ----
// The evaluator computes with CAbilityPropertyView::GetValueWithUpgrades
// (view, upgrade info, apply stats, stat context): the property's own number
// with the upgrade bonuses its bits allow, then the scale function over the
// stats the game's stat calculator gives for the context's entity. Our own
// view for another hero's ability: its VData property, the refresh marked
// done, and a context the game builds for their pawn and the ability's id.
//
// In the evaluator: mov r8b,1; mov rcx,rbx; mov rdx,[rax]; call <it>;
// movss [rbx+38h],xmm0.
inline constexpr const char* kWithUpgradesCall = "41 B0 01 48 8B CB 48 8B 10 E8 ? ? ? ? F3 0F 11 43 38";
inline constexpr int kWithUpgradesCallAt = 9;  // the E8 in that match
// Its own reads: cmp byte [rcx+3Dh],0 (a frozen value) and
// cmp qword [rsi+28h],0 (no property: 0); the required bits:
// movzx eax,word [r14+disp8]; and ax,bx; cmp ax,word [r14+disp8].
inline constexpr const char* kWithUpgradesFrozen = "80 79 3D 00";
inline constexpr const char* kWithUpgradesProperty = "48 83 7E 28 00";
inline constexpr const char* kWithUpgradesBits = "41 0F B7 46 ? 66 23 C3 66 41 3B 46";
inline constexpr int kWithUpgradesBitsDisp = 4;   // the disp8 in that match: m_nRequiredUpgradeBits
// The evaluator's refresh: mov dl,1; call <it>. It skips a view whose +0x3C
// is set (cmp byte [rcx+3Ch],0 at its start) and sets it once done
// (mov byte [rdi+3Ch],1), after copying the context it built to +0x40
// (movsd [rdi+40h],xmm0).
inline constexpr const char* kRefreshCall = "B2 01 E8";
inline constexpr const char* kRefreshSkip = "80 79 3C 00";
inline constexpr const char* kRefreshDone = "C6 47 3C 01";
inline constexpr const char* kRefreshContext = "F2 0F 11 47 40";
// In the refresh, the VData by id: mov ecx,<category>; mov rdx,[rdi+8];
// mov edx,[rdx+5Ch]; call <lookup (category, id)>.
inline constexpr const char* kByIdCall = "B9 ? 00 00 00 48 8B 57 08 8B 52 ? E8";
inline constexpr int kByIdCategory = 1, kByIdCallAt = 12;
// The lookup checks the VData's category: cmp [rcx+8],ebx.
inline constexpr const char* kByIdCheck = "39 59 08";
// In the refresh, the context with no ability entity: mov r8d,[rbx+0Ch]
// (the VData's id); lea rcx,[rsp+20h]; mov rdx,rax; call <build (out, pawn, id)>.
inline constexpr const char* kContextCall = "44 8B 43 0C 48 8D 4C 24 20 48 8B D0 E8";
inline constexpr int kContextCallAt = 12;
// The builder reads the entity's modifier property: cmp qword [rdx+disp32],0.
inline constexpr const char* kContextModifiers = "48 83 BA ? ? ? ? 00";
inline constexpr int kContextModifiersDisp = 3;
// Our view: 0xB0 bytes like the game's.
inline constexpr int kViewSize = 0xB0;
inline constexpr int kViewProperty = 0x28;     // CitadelAbilityProperty_t*
inline constexpr int kViewResolved = 0x3C;     // the refresh has run
inline constexpr int kViewFrozen = 0x3D;       // a fixed value at +0x38
inline constexpr int kViewContext = 0x40;      // the stat context
inline constexpr int kContextSize = 0x48;
// The builder's last stores end at kContextSize, on both its paths:
// movups [rdi+30h],xmm1; movsd [rdi+40h],xmm0 with a modifier property,
// movups [rcx+30h],xmm1; movsd [rcx+40h],xmm0 (constants) without.
inline constexpr const char* kContextEnd = "0F 11 4F ? F2 0F 11 47 ?";
inline constexpr const char* kContextEndNone = "0F 11 49 ? F2 0F 11 41 ?";
inline constexpr int kContextEndWide = 3, kContextEndLast = 8;   // disp8s: the 16-byte store, the 8-byte one

// ---- a hero's stat (game/properties.h, stat) ----
// GetValueWithUpgrades asks the stat calculator for each stat its scale
// function needs: mov ecx,r15d (the stat); call <stat (id, context)>;
// inc r12d. The calculator resolves the context's entity handle and works on
// that entity's modifier property: mov rdx,[rcx+disp32]; test rdx,rdx.
// The movement code asks it the same way, with a context built for the pawn
// and ability id 0.
inline constexpr const char* kStatCall = "41 8B CF E8 ? ? ? ? 41 FF C4";
inline constexpr int kStatCallAt = 3;
inline constexpr const char* kStatModifiers = "48 8B 91 ? ? ? ? 48 85 D2";
inline constexpr int kStatModifiersDisp = 3;

// ---- two modifier values a hit depends on (game/modifier_values) ----
// The client's GetAllDamageMultiplier, in its form that takes a stat context
// (the builder's kContextSize bytes): float (modifier property, context).
// From its third instruction: mov rdi,rdx; mov rbx,rcx; test rcx,rcx; jne;
// movss xmm0,[rip+none]; ... ret (no modifier property: that constant);
// the guard of its default's lazy start; movss xmm0,[rip+divisor];
// lea r9,[rdi+params] (the modifier part of the context); mov r8d,<the
// value>; movss [rsp+20h],xmm0; lea rdx,[rsp+out]; mov rcx,rbx; call <the
// sum>; cmp dword [rsp+type],0; je <default>; movss xmm0,[rsp+value]. Its
// default, at the je's target (movss xmm0,[rip+default]), is set lazily:
// mov dword [rip+default],3F800000h (1.0). The value's number is left open:
// the match kept is the one whose number is
// MODIFIER_VALUE_ALL_DAMAGE_MULTIPLIER in the client's enum.
inline constexpr const char* kDamageMultiplierSig =
    "48 8B FA 48 8B D9 48 85 C9 75 ? F3 0F 10 05 ? ? ? ? 48 8B 5C 24 ? 48 83 C4 ? 5F C3 8B 0D ? ? ? ? "
    "65 48 8B 04 25 58 00 00 00 BA ? ? ? ? 48 8B 04 C8 8B 04 02 39 05 ? ? ? ? 7F ? F3 0F 10 05 ? ? ? ? "
    "4C 8D 4F ? 41 B8 ? ? ? ? F3 0F 11 44 24 20 48 8D 54 24 ? 48 8B CB E8 ? ? ? ? 83 7C 24 ? 00 74 ? "
    "F3 0F 10 44 24 ?";
inline constexpr int kMultiplierAt = 0xA;      // the match, from the function's start
inline constexpr int kMultiplierNone = 15, kMultiplierNoneEnd = 19;   // rip disp32: the answer with no modifiers
inline constexpr int kMultiplierDivisor = 69, kMultiplierDivisorEnd = 73;
inline constexpr int kMultiplierParams = 76;   // disp8: the context's modifier part
inline constexpr int kMultiplierBucket = 79;   // imm32
inline constexpr int kMultiplierOut = 93;      // disp8: the sum's answer
inline constexpr int kMultiplierCall = 97;     // the E8
inline constexpr int kMultiplierType = 105;    // disp8: the answer's type
inline constexpr int kMultiplierSkip = 108, kMultiplierSkipEnd = 109;   // rel8: no answer, to the default
inline constexpr int kMultiplierValue = 114;   // disp8: the answer's float
// The default's read at the je's target: movss xmm0,[rip+disp32].
inline constexpr const char* kMultiplierDefault = "F3 0F 10 05";
// A default set lazily to 1.0: mov dword [rip+disp32],3F800000h.
inline constexpr const char* kLazyOne = "C7 05 ? ? ? ? 00 00 80 3F";
// The one place the client reads MODIFIER_VALUE_ALL_DAMAGE_TAKEN_REDUCTION:
// movss xmm13,[rip+divisor]; lea r9,[rsp+context]; mov r8d,<the value>;
// movss [rsp+20h],xmm13; lea rdx,[rsp+out]; mov rcx,rbx; call <the sum>;
// cmp [rsp+type],r13d (0); je <default>; movss xmm1,[rsp+value]; jmp;
// movss xmm1,[rip+default]; movss xmm0,[rip+two]; lea rdx,[rbp+x];
// subss xmm0,xmm1: what is left of a hit is 2 - the sum, 1 with none (the
// default is set lazily to 1.0 in the same function). The value's number is
// left open, as above.
inline constexpr const char* kTakenReductionSig =
    "F3 44 0F 10 2D ? ? ? ? 4C 8D 4C 24 ? 41 B8 ? ? ? ? F3 44 0F 11 6C 24 20 48 8D 54 24 ? 48 8B CB "
    "E8 ? ? ? ? 44 39 6C 24 ? 74 ? F3 0F 10 4C 24 ? EB ? F3 0F 10 0D ? ? ? ? F3 0F 10 05 ? ? ? ? 48 8D 55 ? "
    "F3 0F 5C C1";
inline constexpr int kTakenDivisor = 5, kTakenDivisorEnd = 9;
inline constexpr int kTakenBucket = 16;        // imm32
inline constexpr int kTakenOut = 31;           // disp8
inline constexpr int kTakenCall = 35;          // the E8
inline constexpr int kTakenType = 44;          // disp8
inline constexpr int kTakenSkip = 46, kTakenSkipEnd = 47;   // rel8: no answer, to the default
inline constexpr int kTakenValue = 52;         // disp8
inline constexpr int kTakenJoin = 54, kTakenJoinEnd = 55;   // rel8: past the default, to the 2.0
inline constexpr int kTakenDefault = 55, kTakenDefaultDisp = 59, kTakenDefaultEnd = 63;
inline constexpr int kTakenTwo = 63, kTakenTwoDisp = 67, kTakenTwoEnd = 71;
// Both sums check their cache against one key: cmp ebx,63392DE3h.
inline constexpr const char* kSumCacheKey = "81 FB E3 2D 39 63";
// Both sums, for a predicted owner (cmp byte [r+m_bPredictedOwner],al just
// before the match: the disp32 ends at the match), count a modifier only
// when its virtual at [vtable+slot] agrees, for the value numbers whose bit
// is set in a table filled at runtime: je <count it>; mov rax,[rip+global];
// mov rdx,r15; mov rcx,[rsi]; mov r8,r15; shr rdx,5; and r8d,1Fh;
// mov edx,[rax+rdx*4+table]; bt edx,r8d; jae <count it>; mov rax,[rcx];
// call [rax+slot].
inline constexpr const char* kPredictedFilter =
    "74 ? 48 8B 05 ? ? ? ? 49 8B D7 48 8B 0E 4D 8B C7 48 C1 EA 05 41 83 E0 1F 8B 94 90 ? ? ? ? "
    "44 0F A3 C2 73 ? 48 8B 01 FF 50 ?";
inline constexpr int kFilterOwnerDisp = -4;                  // the cmp's disp32, before the match
inline constexpr int kFilterGlobal = 5, kFilterGlobalEnd = 9;   // rip disp32: the table's holder
inline constexpr int kFilterTable = 29;                       // disp32: the bits, from the holder
inline constexpr int kFilterSkip = 1, kFilterSkipEnd = 2;     // rel8: not a predicted owner
inline constexpr int kFilterBitSkip = 38, kFilterBitSkipEnd = 39;   // rel8: the value's bit clear
// The sum's answer: its type (0: none; 2: a float) at +0, the float at +0x10.
inline constexpr int kSumType = 0, kSumValue = 0x10, kSumSize = 0x20;
inline constexpr int kSumFloat = 2;
// Its size, two ways. The reduction's read keeps the answer right below the
// modifier part it passes (lea r9,[rsp+params] in kTakenReductionSig), so the
// game gives the answer no more than the room between them: kSumSize. The
// sum keeps the answer's pointer in r12 (mov r12,rdx, once in its body) and
// writes it as two aligned 16-byte stores: movaps [r12],xmm0;
// movaps [r12+10h],xmm1.
inline constexpr int kTakenParams = 13;        // disp8 in kTakenReductionSig: the modifier part
inline constexpr const char* kSumAnswerKept = "4C 8B E2";
inline constexpr const char* kSumAnswerStores = "41 0F 29 04 24 41 0F 29 4C 24 10";
// The modifier part, as the game fills it from a hit's CTakeDamageInfo:
// just before that read, lea r8,[rsp+params]; mov rdx,rbx (the damage info);
// mov rcx,rax (the unit hit); call <fill (unit, info, part)>, on the same
// part the sum then gets. The server's damage code fills its own the same
// way. In the filler, each once: its start keeps the part in rbx, the info in
// rsi and the unit in rbp, and reads the info's attacker (mov rbx,r8;
// xor r14d,r14d; mov r8d,[rdx+m_hAttacker]; mov rsi,rdx; mov rbp,rcx);
// its handle goes to +0 (mov [rbx],r8d; mov rcx,rbx; call); the info's
// ability (mov ecx,[rsi+m_hAbility]; cmp ecx,-1), its handle to a slot
// (mov rcx,rbx; mov [rbx+slot],r8d; call); the unit's identity
// (test rbp,rbp; je; mov rax,[rbp+m_pEntity]), its handle to a slot
// (mov rcx,rbx; mov [rbx+slot],edx; call); the info's damage to a slot
// (mov eax,[rsi+m_flDamage]; mov rdx,rsi; mov rcx,rbx; mov [rbx+slot],eax).
inline constexpr const char* kFillCall = "4C 8D 44 24 ? 48 8B D3 48 8B C8 E8";
inline constexpr int kFillCallParams = 4, kFillCallAt = 11;
inline constexpr int kFillWindow = 0x80;       // how far before the read the call may be
inline constexpr const char* kFillStart = "49 8B D8 45 33 F6 44 8B 42 ? 48 8B F2 48 8B E9";
inline constexpr int kFillStartAttacker = 9;   // disp8: m_hAttacker
inline constexpr const char* kFillAttacker = "44 89 03 48 8B CB E8";
inline constexpr const char* kFillAbilityRead = "8B 4E ? 83 F9 FF";
inline constexpr int kFillAbilityReadDisp = 2; // disp8: m_hAbility
inline constexpr const char* kFillAbility = "48 8B CB 44 89 43 ? E8";
inline constexpr int kFillAbilitySlot = 6;     // disp8: the ability's handle in the part
inline constexpr const char* kFillUnitRead = "48 85 ED 74 ? 48 8B 45 ?";
inline constexpr int kFillUnitReadDisp = 8;    // disp8: m_pEntity
inline constexpr const char* kFillUnit = "48 8B CB 89 53 ? E8";
inline constexpr int kFillUnitSlot = 5;        // disp8: the unit's handle in the part
inline constexpr const char* kFillDamage = "8B 46 ? 48 8B D6 48 8B CB 89 43 ?";
inline constexpr int kFillDamageRead = 2, kFillDamageSlot = 11;   // disp8s: m_flDamage, its slot

// ---- the view the camera renders from (game/camera) ----
// CCitadelInput::SetViewAngles(this, slot, const QAngle*): for slot 0, the
// newest pending mouse sample's angles when any is pending (count at
// [this+count], records of 0x60 from [this+records], angles at +0x50 in
// one), else the input's own angles at [this+angles]. Leaf code, no unwind
// entry; the displacements are read from it.
inline constexpr const char* kSetViewAngles =
    "85 D2 75 ? 48 63 81 ? ? ? ? F2 41 0F 10 00 85 C0 74 ? 48 8D 14 40 48 C1 E2 05 48 03 91 ? ? ? ? "
    "F2 0F 11 42 F0 41 8B 40 08 89 42 F8 C3 F2 0F 11 81 ? ? ? ? 41 8B 40 08 89 81 ? ? ? ? C3";
inline constexpr int kSetCount = 7, kSetRecords = 31, kSetAngles = 52, kSetAnglesZ = 62;
// CCitadelInput::GetViewAngles(this, slot): the same angles, read: a
// pointer to the newest pending sample's, or to the input's own.
inline constexpr const char* kGetViewAngles =
    "4C 8B C1 85 D2 74 ? 48 8D 05 ? ? ? ? C3 8B 81 ? ? ? ? 85 C0 74 ? FF C8 48 63 C8 49 8B 80 ? ? ? ? "
    "48 83 C0 50 48 8D 14 49 48 C1 E2 05 48 03 C2 C3 48 8D 81 ? ? ? ? C3";
inline constexpr int kGetCount = 17, kGetRecords = 33, kGetAngles = 56;

// ---- the minimap (game/minimap) ----
// C_NetworkUtlVectorBase: the count (int32) at +0, the elements at +8. The
// minimap update compares its row index with [team + m_vecFOWEntities].
inline constexpr int kNetVectorCount = 0x0, kNetVectorData = 0x8;
// The update: the function CHudMinimap's constructor registers with the UI
// scheduler. lea rdx,[rip+update] comes first, the call within this many
// bytes (between them: the binding's address into rcx, the panel's fields).
inline constexpr const char* kMinimapRegister = "48 8D 15";   // lea rdx,[rip+disp32]
inline constexpr int kMinimapRegisterCall = 32;
inline constexpr size_t kMinimapBodyMax = 0x4000;   // the update, the constructor: larger is something else
inline constexpr int kMinimapTeamsMax = 16;         // team records (five in a match), not players
inline constexpr int kMinimapRowsMax = 4096;        // more rows than this is not a row list

// game/spread: where the spread fields are read, and the function that calls
// the spread function for a shot (a short wrapper, not a fire routine).
inline constexpr int kSpreadReadsMax = 256;
inline constexpr int kSpreadCallersMax = 64;
inline constexpr size_t kSpreadWrapperMax = 0x400;
inline constexpr float kSpreadMaxDeg = 89;   // a spread at 90 degrees or more isn't a cone

// game/orders: where m_flPostCastDelayEndTime's displacement appears, the
// largest the cast check can be, and where m_nUpgradeInfo keeps the trained
// bits (the word the check tests bit 0 of).
inline constexpr int kOrdersReadsMax = 256;
inline constexpr size_t kOrdersBodyMax = 0x4000;
inline constexpr int kOrdersTrainedAt = 2;
inline constexpr int kOrdersSlotsMax = 1024;   // past any vtable C_CitadelBaseAbility has

// ---- the match's server, in this process (server.dll; game/server) ----
// A bot match is a listen server: server.dll runs beside the client. Its
// entity system is found by kEntitySystemSig as well (the same constructor
// code, one match), with the same chunk table.
//
// The ability clock, the one function the server's abilities read their
// time through:
//   mov rcx,[rip+CGameRules*]; test rcx,rcx; je; mov r8d,edx; lea rdx,[rsp+..];
//   call (the rules' time); movss xmm0,[rax]; mov rax,rbx; movss [rbx],xmm0;
//   add rsp,..; pop rbx; ret; mov rax,[rip+CGlobalVars*]; test edx,edx;
//   je <current time>; cmp byte [rax+..],0; je; movss xmm1,[rax+..]
// The rules pointer's displacement is at +3, the globals' at kClockGlobals+3
// (both 7-byte loads). The je at kClockNowJump lands on
// movss xmm1,[rax+disp8]: the current time's offset in CGlobalVars. The
// same function's mulss xmm1,[rax+disp8] is the tick interval's.
inline constexpr const char* kServerClockSig =
    "48 8B 0D ? ? ? ? 48 85 C9 74 ? 44 8B C2 48 8D 54 24 ? E8 ? ? ? ? F3 0F 10 00 48 8B C3 F3 0F 11 03 "
    "48 83 C4 ? 5B C3 48 8B 05 ? ? ? ? 85 D2 74 ? 80 78 ? 00 74 ? F3 0F 10 48 ?";
inline constexpr int kClockGlobals = 0x2A, kClockNowJump = 0x33;
inline constexpr const char* kClockNowLoad = "F3 0F 10 48 ?";    // movss xmm1,[rax+disp8]
inline constexpr const char* kClockInterval = "F3 0F 59 48 ?";   // mulss xmm1,[rax+disp8]
inline constexpr size_t kClockBody = 0x80;

// HoldMelee's timeout test: a dash's attack triggers once the ability's time
// less m_flStateStartTime is past a float in the attack's AttackData_t (the
// movement curve's domain end):
//   mov rax,[rdi]; mov rcx,rdi; mov [rsp+..],rbx; call [rax+current attack];
//   mov rdx,[rdi+identity]; lea rcx,[rsp+..]; mov rbx,rax; mov edx,[rdx+..];
//   call (the clock); lea rdx,[rdi+m_flStateStartTime]; lea rcx,[rsp+..];
//   call (elapsed); comiss xmm0,[rbx+timeout]
// m_flStateStartTime's displacement (kTimeoutState) is checked against the
// schema's; the comiss displacement (kTimeoutField) is the field.
inline constexpr const char* kMeleeTimeoutSig =
    "48 8B 07 48 8B CF 48 89 5C 24 ? FF 90 ? ? ? ? 48 8B 57 ? 48 8D 4C 24 ? 48 8B D8 8B 52 ? E8 ? ? ? ? "
    "48 8D 97 ? ? ? ? 48 8D 4C 24 ? E8 ? ? ? ? 0F 2F 83 ? ? ? ?";
inline constexpr int kTimeoutState = 40, kTimeoutField = 57;

// server.dll: the melee's forward vector for the melee weapon slot, from the
// pawn's view angles of the command it runs (roll left out), which aim the
// strike's sphere and cone:
//   push rbx; sub rsp,30h; movsd xmm0,[rcx+view]; mov rbx,rdx;
//   mov eax,[rcx+view+8]
// The movsd displacement (kMeleeViewField) is the pitch and yaw. The angles
// have no schema field and aren't sent to clients.
inline constexpr const char* kMeleeViewSig = "40 53 48 83 EC 30 F2 0F 10 81 ? ? ? ? 48 8B DA 8B 81 ? ? ? ?";
inline constexpr int kMeleeViewField = 10;

// server.dll: where an ability was cast at. Every ability keeps its cast's
// target info outside the schema, filled before the cast delay starts and
// left alone until the next cast. The base ability's cast-delay start calls
// the delay-start hook, then passes that info to the next call:
//   mov rax,[rdi]; mov rcx,rdi; call [rax+hook]; lea rcx,[rdi+info]; xor edx,edx; call
// The lea displacement (kCastInfoField) is the info's offset in the ability.
// The point inside it is read by an accessor that falls back to a default
// when the point isn't valid:
//   ...; call (valid); test al,al; jne; movsd xmm0,[rip+..]; mov eax,[rip+..];
//   jmp; movsd xmm0,[rdi+point]; mov eax,[rdi+point+8]
// Its two displacements must agree (kCastPointField and +8 at
// kCastPointField + 3). The angles' accessor has the same shape, so the
// pattern keeps the point's offsets as they are, and the check is that it
// still matches once. A point is valid unless all three coordinates are 0
// or all are the engine's unset value (FLT_MAX).
inline constexpr const char* kCastInfoSig = "48 8B 07 48 8B CF FF 90 ? ? ? ? 48 8D 8F ? ? ? ? 33 D2 E8";
inline constexpr int kCastInfoField = 15;
inline constexpr const char* kCastPointSig =
    "48 89 5C 24 08 57 48 83 EC 20 48 8B DA 48 8B F9 E8 ? ? ? ? 84 C0 75 ? F2 0F 10 05 ? ? ? ? 8B 05 ? ? ? ? "
    "EB ? F2 0F 10 47 38 8B 47 40";
inline constexpr int kCastPointField = 45;

// The hits a melee has chosen and not yet dealt: a vector on the ability
// (count int32 at +0, elements at +8), 0x40 bytes each. The function that
// adds one logs kMeleeLagcompText (when the victim's latency is clamped),
// then appends: lea rcx,[reg+vector]; call AddToTail, whose body grows the
// elements by mov r9d,40h. kMeleeLagcompText is the message's start (its
// format string goes on). Each record, as that function fills it:
//   +0x00 deadline (the ability clock), +0x04 the victim's handle,
//   +0x08 the attack's AttackData_t*.
inline constexpr const char* kMeleeLagcompText = "Melee lagcomp was clamped due to excess latency";
inline constexpr const char* kPendingAppend = "48 8D ? ? ? ? ? E8";   // lea rcx,[reg+disp32]; call
inline constexpr const char* kPendingStride = "41 B9 40 00 00 00";   // mov r9d,40h
inline constexpr size_t kPendingSearch = 0x200;
inline constexpr int kPendingSize = 0x40, kPendingDeadline = 0x00, kPendingVictim = 0x04, kPendingAttack = 0x08;
inline constexpr int kPendingMax = 64;

// ---- the chat box's send (game/chat) ----
// CCitadelChatController::SendChatTextMessage(this, const ChatChannelID_t&,
// const char*): test text, je; the frame; text[0] == 0, je; the channel's
// type dword. Its body must hold, within kChatSendBody bytes:
//   cmp ecx,1 / jne          the channel-type test (1: the party)
//   mov ecx,180h             the job it allocates for a party line
//   call [rax+4A0h]          the session's account id (the party's target)
inline constexpr const char* kChatSendSig =
    "4D 85 C0 0F 84 ? ? ? ? 48 8B C4 55 56 57 48 8D 68 A1 48 81 EC F0 00 00 00 41 80 38 00 49 8B F0 48 8B FA "
    "0F 84 ? ? ? ? 8B 0A";
inline constexpr const char* kChatSendMarks[] = {"83 F9 01 0F 85", "B9 80 01 00 00", "FF 90 A0 04 00 00"};
inline constexpr size_t kChatSendBody = 0x400;
// The channel's target check, for the team and everyone: mov rcx,[rip+gc];
// mov rax,[rcx]; call [rax+slot]; cmp [rdi+8],rax. disp32 at +3, the slot's
// offset at +12.
inline constexpr const char* kChatTargetCall = "48 8B 0D ? ? ? ? 48 8B 01 FF 90 ? ? ? ? 48 39 47 08";

// game/netsend. A client message class <message>_t (client.dll RTTI): its
// vtable's slot 2 returns the protobuf inside it, slot 3 the message's binding
// with the network system (registering it on first use with a factory: `lea
// r8,[rip+factory]` in that slot's body), slot 5 its id (`mov eax,id; ret`),
// slot 0 is the deleting destructor. The factory allocates first: `mov
// ecx,size` then the call.
inline constexpr int kNetMsgSlotDelete = 0, kNetMsgSlotProto = 2, kNetMsgSlotBinding = 3, kNetMsgSlotId = 5;
inline constexpr size_t kNetMsgBindingBody = 0x100;   // slot 3's body: the factory's lea is inside
inline constexpr const char* kNetMsgFactoryLea = "4C 8D 05";   // lea r8,[rip+disp32]
inline constexpr const char* kNetMsgFactoryAlloc = "B9 ? ? ? ? E8";   // mov ecx,size; call
inline constexpr size_t kNetMsgFactoryHead = 0x20;
inline constexpr uint32_t kNetMsgSizeMax = 0x1000;    // a message object bigger than this isn't one
// networksystem.dll: CNetworkMessages' unserialize names a failed parse
// "Protobuf parse failed"; the parse it calls, protobuf's ParseFromArray,
// starts by clearing the message: mov rax,[rcx] ... call [rax+18h] (Clear).
inline constexpr const char* kNetParseFailed = "Protobuf parse failed";
inline constexpr size_t kNetParseBefore = 0x80;       // the parse call is this close before the message
inline constexpr size_t kNetParseHead = 0x40;
inline constexpr const char* kNetParseClear[] = {"48 8B 01", "FF 50 18"};
inline constexpr int kNetMessagesSlots = 64;          // CNetworkMessages' vtable is shorter
// The game's own MapLine send (the one function storing
// CCitadelClientMsg_MapLine_t's vtable) posts through the event system:
// `mov r64,[rip+global]` then, within kNetPostReach bytes, `mov r64,
// [rax+slot*8]` (the slot read off the global's vtable).
inline constexpr size_t kNetPostBodyMax = 0x800;
inline constexpr size_t kNetPostReach = 0x40;
inline constexpr int kNetPostSlotMax = 128;

// An entity's VData: the pointer at the first 8-aligned slot after the
// 4-byte m_nSubclassID (client 0x388 -> 0x390, server 0x31C -> 0x320; both
// modules load it there).
constexpr int vdata_after_subclass(int subclass) { return (subclass + 4 + 7) & ~7; }

} // namespace gk::game::layout
