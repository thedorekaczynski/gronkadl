// Interface / Scoreboard: everyone in the match (game/players.h), a card per
// team, yours first, then whoever is only watching. Each player: their Steam
// avatar and name, the hero they play, K/D/A, souls, damage, objective damage
// and healing, and a button to their Steam profile. Bots have no account, so
// no avatar (their hero's portrait) and no profile. The relay is left out.
#include "game/kit.h"
#include "game/players.h"
#include "gfx/renderer.h"
#include "platform/steam.h"
#include "ui/art.h"
#include "ui/ui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace gk::scoreboard {
namespace {
using game::players::Player;
namespace pl = game::players;

constexpr float kHeadH = 22, kRowH = 42, kAvatar = 30, kPad = 10;

// ---- avatars: one image per player, per renderer ---------------------------

struct Uploaded {
    steam::Id id;
    gfx::ImageId image;
};
std::vector<Uploaded> g_uploaded;
const gfx::Renderer* g_uploaded_for = nullptr;

// The avatar's image on `r`, once Steam has it; 0 until then, or never.
gfx::ImageId avatar_image(gfx::Renderer& r, steam::Id id) {
    if (!id) return 0;
    if (g_uploaded_for != &r) { g_uploaded.clear(); g_uploaded_for = &r; }
    for (const Uploaded& u : g_uploaded)
        if (u.id == id) return u.image;
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    if (steam::avatar(id, rgba, w, h) != steam::Avatar::Ready) return 0;
    const gfx::ImageId image = r.add_image(rgba.data(), w, h);
    g_uploaded.push_back({id, image});
    return image;
}

// ---- numbers -------------------------------------------------------------------

void count(char* out, size_t n, int v) {
    if (v < 10000) snprintf(out, n, "%d", v);
    else if (v < 100000) snprintf(out, n, "%.1fk", v / 1000.0);
    else snprintf(out, n, "%.0fk", v / 1000.0);
}

// ---- the table -------------------------------------------------------------------

struct Column {
    const char* title;
    float w;
    int (*value)(const Player&);
};
const Column kColumns[] = {
    {"Souls", 58, [](const Player& p) { return p.souls; }},
    {"Damage", 62, [](const Player& p) { return p.hero_damage; }},
    {"Healing", 62, [](const Player& p) { return p.healing; }},
    {"Objective", 72, [](const Player& p) { return p.objective_damage; }},
};
constexpr float kKdaW = 78, kProfileW = 30;

// The columns that fit beside a name at least this wide; the last ones go
// first when the menu is narrow (widen the menu to see them).
int columns_fitting(float width) {
    float used = kPad + kAvatar + 12 + 96 + kKdaW + 10 + kProfileW + kPad;
    int n = 0;
    for (const Column& c : kColumns) {
        if (used + c.w > width) break;
        used += c.w;
        ++n;
    }
    return n;
}

void avatar(gfx::Renderer& r, Rect at, const Player& p) {
    const ui::Palette& c = ui::colors();
    const float rad = at.w * .5f;
    if (const gfx::ImageId img = avatar_image(r, p.steam_id)) {
        r.image(at, img, {1, 1, 1, 1}, rad);
    } else if (p.hero) {
        // A bot, or a player whose avatar hasn't come yet: their hero.
        r.rect(at, c.field, rad);
        const ui::Icon pic = ui::art::icon(p.hero->icon.x, p.hero->icon.y, p.hero->icon.w, p.hero->icon.h,
                                           ui::art::Look::Picture);
        ui::art::draw(r, at, pic, {1, 1, 1, .9f}, rad);
    } else {
        r.rect(at, c.field, rad);
        char initial[2] = {p.name[0] ? p.name[0] : '?', 0};
        r.text_centered(at, initial, c.muted, ui::F_Label);
    }
    r.rect(at, alpha(rgb(0xffffff), .08f), rad, 1);
}

// The profile button; true when pressed.
bool profile_button(const ui::Area& a, Rect b, const Player& p) {
    gfx::Renderer& r = *a.r;
    const ui::Palette& c = ui::colors();
    const bool over = a.hovered && b.contains(a.mouse);
    r.rect(b, over ? c.field_hover : c.field, 6);
    if (over) r.rect(b, alpha(c.accent, .5f), 6, 1);
    r.icon(b.center(), (uint32_t)ui::Icon::arrow_up_right, over ? c.text : c.label, ui::F_Icon);
    if (over) ui::area_tooltip(b, "Open %s's Steam profile", p.name[0] ? p.name : "their");
    return over && a.pressed;
}

// One card's table: `rows` are the players, in order. `stats`: the stat
// columns (false for watchers, who have none).
void table(const char* id, const Player* const* rows, int n, bool stats) {
    const ui::Area a = ui::area(id, kHeadH + n * kRowH + 4);
    if (!a.r) return;
    gfx::Renderer& r = *a.r;
    const ui::Palette& c = ui::colors();
    const Rect t = a.rect;
    const int ncol = stats ? columns_fitting(t.w) : 0;

    // Right to left: profile, the stat columns, K/D/A; the name gets the rest.
    const float profile_x = t.r() - kPad - kProfileW;
    float col_x[std::size(kColumns)];
    float x = profile_x - 10;
    for (int i = ncol - 1; i >= 0; --i) { x -= kColumns[i].w; col_x[i] = x; }
    const float kda_x = stats ? x - kKdaW : x;
    const float name_x = t.x + kPad + kAvatar + 12;
    const float name_w = kda_x - 12 - name_x;

    // Headings.
    const float hy = t.y + std::round((kHeadH - r.font_height(ui::F_Caption)) * .5f);
    r.text({name_x, hy}, "Player", c.faint, ui::F_Caption);
    auto right = [&](float x1, const char* s, Color col, int f, float y) {
        r.text({x1 - r.text_width(s, f), y}, s, col, f);
    };
    if (stats) {
        right(kda_x + kKdaW, "K / D / A", c.faint, ui::F_Caption, hy);
        for (int i = 0; i < ncol; ++i) right(col_x[i] + kColumns[i].w, kColumns[i].title, c.faint, ui::F_Caption, hy);
    }
    r.rect({t.x + kPad, t.y + kHeadH - 1, t.w - 2 * kPad, 1}, c.divider);

    for (int k = 0; k < n; ++k) {
        const Player& p = *rows[k];
        const Rect row{t.x, t.y + kHeadH + k * kRowH, t.w, kRowH};
        if (a.hovered && row.contains(a.mouse)) r.rect({row.x + 2, row.y + 1, row.w - 4, row.h - 2}, alpha(c.text, .035f), 6);
        // The dead and the disconnected are dimmed.
        const bool dim = (stats && p.playing && !p.alive) || !p.connected;
        const Color strong = dim ? c.muted : c.text, soft = dim ? c.faint : c.muted;

        avatar(r, {t.x + kPad, std::round(row.center().y - kAvatar * .5f), kAvatar, kAvatar}, p);

        // The name ("you" beside your own), over the hero and how they are.
        const float ny = row.y + 6;
        const char* name = p.name[0] ? p.name : "(no name)";
        const float you_w = p.local ? r.text_width("you", ui::F_Caption) + 8 : 0;
        r.text_fit({name_x, ny}, name, strong, ui::F_Label, std::max(20.f, name_w - you_w));
        if (p.local) {
            const float nw = std::min(r.text_width(name, ui::F_Label), std::max(20.f, name_w - you_w));
            r.text({name_x + nw + 8, ny + 1}, "you", c.accent, ui::F_Caption);
        }
        const float hy2 = row.y + kRowH - 6 - r.font_height(ui::F_Caption);
        char under[96];
        size_t u = 0;
        auto add = [&](const char* s) {
            u += snprintf(under + u, sizeof under - std::min(u, sizeof under), "%s%s", u ? " · " : "", s);
            u = std::min(u, sizeof under - 1);
        };
        under[0] = 0;
        if (p.hero) add(p.hero->name);
        else add(p.playing ? "picking" : p.watching_you ? "watching you" : "watching");
        if (!p.steam_id) add("bot");
        if (!p.connected) add("disconnected");
        else if (stats && p.playing && !p.alive) add("dead");
        r.text_fit({name_x, hy2}, under, p.watching_you && !p.playing ? c.accent : soft, ui::F_Caption, name_w);

        // Numbers.
        if (stats) {
            const float vy = std::round(row.center().y - r.font_height(ui::F_Value) * .5f);
            char kda[40];
            snprintf(kda, sizeof kda, "%d / %d / %d", p.kills, p.deaths, p.assists);
            right(kda_x + kKdaW, kda, strong, ui::F_Value, vy);
            for (int i = 0; i < ncol; ++i) {
                char v[16];
                count(v, sizeof v, kColumns[i].value(p));
                right(col_x[i] + kColumns[i].w, v, i == 0 ? c.warn : strong, ui::F_Value, vy);
            }
        }

        // Their profile.
        const Rect b{profile_x, std::round(row.center().y - 13), kProfileW, 26};
        if (p.steam_id && profile_button(a, b, p)) steam::open_profile(p.steam_id);
    }
    ui::end_area();
}

// ---- the page ----------------------------------------------------------------------

void page() {
    const pl::Snapshot& s = pl::acquire();
    const Player* local = nullptr;
    for (int i = 0; i < s.count; ++i)
        if (s.player[i].local) local = &s.player[i];

    // The teams that have players, yours first.
    int teams[4];
    int nteams = 0;
    if (local && local->playing) teams[nteams++] = local->team;
    for (int i = 0; i < s.count && nteams < 4; ++i) {
        const Player& p = s.player[i];
        if (!p.playing || p.relay) continue;
        if (std::find(teams, teams + nteams, p.team) == teams + nteams) teams[nteams++] = p.team;
    }

    const Player* rows[pl::kMax];
    for (int t = 0; t < nteams; ++t) {
        int n = 0, souls = 0;
        for (int i = 0; i < s.count; ++i) {
            const Player& p = s.player[i];
            if (p.playing && !p.relay && p.team == teams[t]) { rows[n++] = &p; souls += p.souls; }
        }
        std::stable_sort(rows, rows + n, [](const Player* a, const Player* b) { return a->souls > b->souls; });
        char tag[48], total[16];
        count(total, sizeof total, souls);
        snprintf(tag, sizeof tag, "%d %s · %s souls", n, n == 1 ? "player" : "players", total);
        const bool yours = local && local->playing && teams[t] == local->team;
        char title[32];
        if (yours) snprintf(title, sizeof title, "Your team");
        else if (local && local->playing) snprintf(title, sizeof title, nteams > 2 ? "Enemies (team %d)" : "Enemies", teams[t]);
        else snprintf(title, sizeof title, "Team %d", teams[t]);
        ui::card(title, tag);
        ui::push_id(teams[t]);
        table("scoreboard-team", rows, n, true);
        ui::pop_id();
    }

    // Whoever is in the match without playing: spectators, casters.
    int n = 0;
    for (int i = 0; i < s.count; ++i)
        if (!s.player[i].playing && !s.player[i].relay) rows[n++] = &s.player[i];
    if (n) {
        char tag[16];
        snprintf(tag, sizeof tag, "%d", n);
        ui::card("Watching", tag);
        table("scoreboard-watching", rows, n, false);
    }

    if (!nteams && !n) {
        ui::card("Scoreboard");
        ui::note("Nobody to show: the scoreboard fills in once you are in a match.");
    }
}
ui::Page p{"Interface", "Scoreboard", "Match", page, ui::Icon::table, ui::Wide, 10};

} // namespace
} // namespace gk::scoreboard
