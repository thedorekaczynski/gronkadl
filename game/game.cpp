#include "game/game.h"
#include "game/bullet_speed.h"
#include "game/camera.h"
#include "game/engine.h"
#include "game/entities.h"
#include "game/enums.h"
#include "game/local.h"
#include "game/minimap.h"
#include "game/modifier_values.h"
#include "game/netmsg.h"
#include "game/netsend.h"
#include "game/mapline.h"
#include "game/players.h"
#include "game/properties.h"
#include "game/roster.h"
#include "game/schema.h"
#include "game/screen_fx.h"
#include "game/server.h"
#include "game/skeleton.h"
#include "game/orders.h"
#include "game/spread.h"
#include "game/chat.h"
#include "game/console.h"
#include "game/view.h"
#include "game/world.h"
#include "core/clock.h"
#include "core/log.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <atomic>

namespace gk::game {
namespace {
std::atomic<bool> g_in_match{false};
std::atomic<const char*> g_status{"waiting for client.dll"};
double g_next_schema = 0;
Probe p_game{"Game", "Layer"};

void say(const char* s) {
    if (g_status.exchange(s) != s) p_game.set("%s", s);
}

// Everything the layer knew of the last world, then the event.
void new_session(const char* why) {
    local::forget();
    roster::forget();
    minimap::forget();
    view::reset();
    g_in_match.store(false);
    GK_INFO("[game] new session: %s", why);
    ev::session_reset.emit(why);
}
} // namespace

void tick() {
    const double t = now();
    if (!engine::client()) { say("waiting for client.dll"); return; }

    // Offsets first: nothing below reads the game before they have a verdict.
    schema::Status s = schema::summary().status;
    if (s == schema::Status::NotYet && t >= g_next_schema) {
        g_next_schema = t + 1;
        s = schema::resolve();
    }
    if (s == schema::Status::NotYet) { say("waiting for the schema system"); return; }
    // Enum values come from the image itself: one read, as soon as it's there.
    if (enums::summary().status == enums::Status::NotYet) enums::resolve();
    // The bullet speed resolver: one scan, its record fields from the schema.
    if (!bullet_speed::searched()) bullet_speed::find(engine::client());
    // The spread of the next shot, for the crosshair: the same, from the
    // weapon's spread fields.
    if (!spread::searched()) spread::find(engine::client());
    // The game's own check of whether an ability can be cast now: from the
    // ability's fields and the order reasons, so after the enums.
    if (!orders::searched() && enums::summary().status != enums::Status::NotYet) orders::find(engine::client());
    // Two modifier values a hit depends on, summed by the game's own code:
    // their numbers from the enums.
    if (!modifier_values::searched() && enums::summary().status != enums::Status::NotYet)
        modifier_values::find(engine::client());
    // The engine's console command queue, for the live console.
    if (!console::searched()) console::find();
    // The chat box's send, for scripts' chat lines.
    if (!chat::searched()) chat::find();
    // The game's way of sending a client message, for map lines and scripts.
    if (!netsend::searched()) netsend::find();
    mapline::find();   // once, after the sender
    // Ability values: the game's own evaluator and its property views.
    if (!properties::searched()) properties::find(engine::client());
    // The view the camera renders from, for Steer camera.
    if (!camera::searched()) camera::find(engine::client());
    // The network channel's message processing and the message ids, for
    // the messages the client receives (the app hooks it once found).
    if (!netmsg::searched()) netmsg::find(engine::client());

    if (ents::refresh()) {
        skeleton::forget();   // models reload with a map
        new_session(ents::system() ? "the entity system changed" : "the entity system went away");
    }
    if (!ents::system()) {
        say(ents::located() ? "no world (main menu or loading)" : "no entity system signature");
        world::clear(t);
        players::clear(t);
        return;
    }

    if (local::tick() && local::get().pawn) GK_INFO("[game] local pawn %p", (void*)local::get().pawn);
    const local::State& me = local::get();
    // The match's server, when this process hosts it (a bot match).
    server::refresh(me.pawn ? ents::handle_of(me.pawn) : 0);
    view::tick(me.pawn);
    roster::tick(me.pawn);
    // Whether or not you have a pawn: the scoreboard holds while you're dead.
    players::tick(t, me.pawn);
    const bool in_match = me.stable;
    if (in_match != g_in_match.exchange(in_match) && !in_match) new_session("the local pawn went away");
    say(in_match ? "in a match" : me.pawn ? "local pawn settling" : "no local pawn (lobby, dead or loading)");
    world::build(t, in_match);
}

bool in_match() { return g_in_match.load(); }

void shutdown() {
    // The layer holds no hooks. What it writes is put back: the particle
    // names game/screen_fx blanked. Everything else is forgetting.
    screen_fx::want(false, false);
    screen_fx::put_back();
    local::forget();
    roster::forget();
    skeleton::forget();
    view::reset();
    world::clear(now());
    players::clear(now());
}

const char* status() { return g_status.load(); }

} // namespace gk::game
