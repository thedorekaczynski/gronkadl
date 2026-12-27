#pragma once
// game/screen_fx - what two enemy effects draw over your own view, and how
// each part is left out.
//
// Drifter's Eternal Night (drifter_darkness) puts
// modifier_drifter_darkness_target on you. The client's
// CModifier_Drifter_Darkness_Target, created on your own hero (it returns
// early on anyone else), does three things in client.dll:
//   - starts PostProcState_Blinded in the post-process controller
//     (CCitadelPostProcessingController) with the ability's
//     PostProcessFadeInTime, its duration and PostProcessFadeOutTime: a
//     colour table that darkens the screen (postprocessing/gamestate/
//     blinded.vpost);
//   - creates the particle its VData names in m_VictimParticleEffect, with
//     SmallVisionDistance in a control point: the dark sphere around you;
//   - runs r_fog_occlusion 0, and 1 again when it ends.
// Which enemies the server sends you beyond that distance is the server's;
// nothing here changes it.
//
// The Snowblind item (upgrade_snowblind) puts modifier_snowblind_whiteout
// on you, which holds MODIFIER_STATE_SCREEN_WHITEOUT. The HUD's whiteout
// panel (CCitadel_Hud_ScreenEffect_Whiteout) shows while your hero has that
// state, its strength 1 - MODIFIER_VALUE_SCREEN_WHITEOUT_REDUCTION_PERCENT
// / 100. The modifier's VData names two particles drawn on your screen:
// m_strScreenParticleEffect and m_CenterScreenParticle. A snowball (the
// seasonal cosmetic_ability_snowball, Christmas Truce's hit) leaves
// snowball_tgt_screen.vpcf on your screen the same way.
//
// How each part is left out:
//   - The particles: their names are blanked in the modifiers' VData, so
//     the client creates nothing (an empty name is the VData default). The
//     VData is the game's own lookup by ability id (game/properties'
//     vdata_by_id); a modifier's VData sits behind the ability's
//     CEmbeddedSubclass field, its pointer 8 bytes in, checked by its RTTI
//     class; the name is blanked only when it reads as the path
//     game/particles' generated table gives that field. Each blanked byte is
//     put back when the option goes off and at unload.
//   - The colour table: the app detours the controller's per-frame update
//     (the game's main thread). Before it runs, each Blinded entry that names
//     your hero ends now while Eternal Night holds you; the update itself then
//     drops the entry and sets the colour table's weight to 0.
//   - The whiteout panel: the app detours its update (the game's main
//     thread). SCREEN_WHITEOUT is cleared on your hero for that one call and
//     set back right after, so nothing else ever sees it changed.
#include "core/mem.h"
#include <cstdint>

namespace gk::game::screen_fx {

// ---- the whiteout panel's update ----
// The function CCitadel_Hud_ScreenEffect_Whiteout's constructor registers
// (lea rdx,[rip+fn] with a call close behind, the constructor being the
// code that loads its vtable) that names "whiteout_strength". Exactly one.
struct Panel {
    uintptr_t update = 0;
    char why[192]{};
    explicit operator bool() const { return update != 0; }
};
Panel locate_whiteout(mem::Module client);

// ---- the post-process controller's update ----
// A slot of CCitadelPostProcessingController's vtable whose function walks
// its states' records as below. Every number is read from that code.
struct Controller {
    uintptr_t update = 0;
    int slot = -1;
    int table = 0;    // the first state's record, from the controller (add rbx,table)
    int states = 0;   // how many records (mov r13d,states)
    int record = 0;   // one record's size (add rbx,record)
    int data = 0;     // in a record: the entries' array (count, an int, at +0)
    int entry = 0;    // one entry's size
    int end = 0;      // in an entry: the time it ends (an entry stays while that is later than now)
    int owner = 0;    // in an entry: the pawn it is for, a handle
    char why[192]{};
    explicit operator bool() const { return update != 0; }
};
Controller locate_post_process(mem::Module client);

// ---- what is asked for (any thread) ----
void want(bool darkness, bool whiteout);
bool wants_darkness();
bool wants_whiteout();
// Your hero's handle, published by the worker for the game's main thread.
void set_local(uint32_t pawn_handle);

// ---- the game's main thread ----
// Before the controller's update: while Eternal Night holds your hero, every
// Blinded entry naming it ends now. How many entries were ended.
int before_post_process(uintptr_t controller, const Controller& c);

// Around the whiteout panel's update: SCREEN_WHITEOUT off on your hero for
// the call, back right after. hide() is a no-op returning an inactive Masked
// when it isn't wanted or isn't on.
struct Masked {
    uintptr_t prop = 0;
    int word = -1;
    uint32_t bit = 0;
    bool enabled = false, predicted = false;
    bool active() const { return word >= 0; }
};
Masked hide_whiteout();
void restore(const Masked& m);

// ---- the particles' names (the game thread: vdata_by_id is) ----
struct Names {
    int blanked = 0;   // names blanked now (by us)
    int absent = 0;    // abilities or fields this build doesn't have
    int other = 0;     // a name that isn't the expected path: left alone
};
// Blanks the names of the effects asked for and puts back the others. At
// most once a second unless `force`.
Names particles(double now, bool force = false);
// Puts every blanked name back (unload, or nothing wanted).
int put_back();
// The text of a CResourceName field as the client reads it before it
// creates a particle: flags at +4; the text at +8, inside the field when
// bit 30 is set, else behind a pointer there; none when the capacity bits
// are 0. 0 when there is none.
uintptr_t name_text(uintptr_t field);
// How many of the names left out have no row in game/particles' generated
// table, the path each must read as before it is blanked. `why` names the
// first.
int unlisted(char (&why)[192]);

// For the feature's health and the Developer page.
struct Counts {
    long panel_calls = 0, panel_hidden = 0;
    long pp_calls = 0, pp_ended = 0;
    bool looked = false;   // the app has looked for both updates
    bool panel_hooked = false, pp_hooked = false;
    Names names;   // the game thread's last particles()
};
Counts counts();
void count_panel(bool hidden);
void count_post_process(int ended);
void set_hooked(bool panel, bool post_process);

} // namespace gk::game::screen_fx
