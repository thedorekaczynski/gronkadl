// The text field: caret, selection, mouse and keyboard editing, clipboard,
// one level of undo, horizontal scrolling. One field has focus at a time.
#include "ui/internal.h"
#include <cmath>
#include <cstring>

namespace gk::ui::detail {

namespace {
bool is_cont(char c) { return ((unsigned char)c & 0xC0) == 0x80; }
int prev_cp(const char* s, int i) { if (i <= 0) return 0; --i; while (i > 0 && is_cont(s[i])) --i; return i; }
int next_cp(const char* s, int i) { const int n = (int)strlen(s); if (i >= n) return n; ++i; while (i < n && is_cont(s[i])) ++i; return i; }
bool word_char(char c) { return isalnum((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80; }
int prev_word(const char* s, int i) {
    while (i > 0 && !word_char(s[i - 1])) --i;
    while (i > 0 && word_char(s[i - 1])) --i;
    return i;
}
int next_word(const char* s, int i) {
    const int n = (int)strlen(s);
    while (i < n && word_char(s[i])) ++i;
    while (i < n && !word_char(s[i])) ++i;
    return i;
}

Edit& E() { return g.edit; }
int sel_lo() { return std::min(E().caret, E().anchor); }
int sel_hi() { return std::max(E().caret, E().anchor); }
bool has_sel() { return E().caret != E().anchor; }

void snapshot() {
    // Typing within 0.7 s of the last edit belongs to the same undo step.
    if (g.time - E().last_edit > .7) { memcpy(E().undo, E().buf, sizeof E().buf); E().undo_caret = E().caret; }
    E().last_edit = g.time;
}
void erase(int a, int b) {
    char* s = E().buf;
    const int n = (int)strlen(s);
    a = std::clamp(a, 0, n); b = std::clamp(b, a, n);
    memmove(s + a, s + b, (size_t)(n - b + 1));
    E().caret = E().anchor = a;
}
void insert(const char* t, size_t cap) {
    snapshot();
    if (has_sel()) erase(sel_lo(), sel_hi());
    char* s = E().buf;
    const size_t n = strlen(s), add = strlen(t);
    const size_t limit = std::min(cap, sizeof E().buf) - 1;
    size_t k = std::min(add, limit > n ? limit - n : 0);
    while (k > 0 && k < add && is_cont(t[k])) --k;   // never split a character
    if (!k) return;
    memmove(s + E().caret + k, s + E().caret, n - E().caret + 1);
    memcpy(s + E().caret, t, k);
    E().caret += (int)k; E().anchor = E().caret;
}
void utf8(uint32_t cp, char* out) {
    if (cp < 0x80) { out[0] = (char)cp; out[1] = 0; }
    else if (cp < 0x800) { out[0] = (char)(0xC0 | cp >> 6); out[1] = (char)(0x80 | (cp & 63)); out[2] = 0; }
    else { out[0] = (char)(0xE0 | cp >> 12); out[1] = (char)(0x80 | (cp >> 6 & 63)); out[2] = (char)(0x80 | (cp & 63)); out[3] = 0; }
}
int hit(const char* s, int font, float x) {
    if (x <= 0) return 0;
    return (int)g.r->text_fit_count(s, font, x);
}
} // namespace

void focus_field(uint64_t id, const char* text) {
    g.focus = id; g.focus_seen = true; g.pending_focus = 0;
    Edit& e = E();
    e.id = id;
    snprintf(e.buf, sizeof e.buf, "%s", text);
    memcpy(e.restore, e.buf, sizeof e.buf);
    memcpy(e.undo, e.buf, sizeof e.buf);
    e.anchor = 0; e.caret = (int)strlen(e.buf);
    e.scroll = 0; e.blink = g.time; e.selecting = false; e.last_edit = -1;
}

FieldResult field(uint64_t id, Rect box, char* buf, size_t cap, int font, const char* placeholder, bool numeric, float pad_left) {
    FieldResult res;
    const Palette& c = C();
    const Metrics& m = M();
    const Press p = behave(id, box);
    if (p.hovered) g.cursor = 1;
    Edit& e = E();
    const float padx = 8;
    const Rect inner{box.x + pad_left, box.y, box.w - pad_left - padx, box.h};

    if (p.pressed && g.focus != id) g.pending_focus = id;
    bool focused = g.focus == id;
    if (focused && e.id != id) {
        // First frame with focus: take the text, put the caret where the press was.
        e.id = id;
        snprintf(e.buf, sizeof e.buf, "%s", buf);
        memcpy(e.restore, e.buf, sizeof e.buf);
        memcpy(e.undo, e.buf, sizeof e.buf);
        e.scroll = 0; e.last_edit = -1;
        const int at = In().down ? hit(e.buf, font, In().press_at.x - inner.x) : (int)strlen(e.buf);
        e.caret = e.anchor = at;
        e.selecting = In().down;
        e.blink = g.time;
        res.focused = true;
    }
    if (focused) {
        g.focus_seen = true;
        const int before_caret = e.caret, before_anchor = e.anchor;
        char before[256]; memcpy(before, e.buf, sizeof before);
        // ---- mouse ----
        if (In().pressed && !p.hovered) {
            // A press anywhere else ends the edit and keeps it.
            g.focus = 0; focused = false; res.committed = true;
        } else {
            const float mx = In().mouse.x - inner.x + e.scroll;
            if (p.pressed) {
                const int at = hit(e.buf, font, mx);
                if (p.double_click) { e.anchor = prev_word(e.buf, next_cp(e.buf, at)); e.caret = next_word(e.buf, at); while (e.caret > e.anchor && e.buf[e.caret - 1] == ' ') --e.caret; e.selecting = false; }
                else { e.caret = at; if (!In().shift) e.anchor = at; e.selecting = true; }
            }
            if (e.selecting && In().down) e.caret = hit(e.buf, font, mx);
            if (!In().down) e.selecting = false;
        }
        // ---- keys ----
        for (int i = 0; focused && i < In().nkeys; ++i) {
            const int k = In().keys[i];
            const bool ctrl = In().ctrl, shift = In().shift;
            bool used = true;
            switch (k) {
            case VK_LEFT:
                if (has_sel() && !shift) e.caret = sel_lo();
                else e.caret = ctrl ? prev_word(e.buf, e.caret) : prev_cp(e.buf, e.caret);
                if (!shift) e.anchor = e.caret;
                break;
            case VK_RIGHT:
                if (has_sel() && !shift) e.caret = sel_hi();
                else e.caret = ctrl ? next_word(e.buf, e.caret) : next_cp(e.buf, e.caret);
                if (!shift) e.anchor = e.caret;
                break;
            case VK_HOME: e.caret = 0; if (!shift) e.anchor = 0; break;
            case VK_END: e.caret = (int)strlen(e.buf); if (!shift) e.anchor = e.caret; break;
            case VK_BACK:
                snapshot();
                if (has_sel()) erase(sel_lo(), sel_hi());
                else erase(ctrl ? prev_word(e.buf, e.caret) : prev_cp(e.buf, e.caret), e.caret);
                break;
            case VK_DELETE:
                snapshot();
                if (has_sel()) erase(sel_lo(), sel_hi());
                else erase(e.caret, ctrl ? next_word(e.buf, e.caret) : next_cp(e.buf, e.caret));
                break;
            case VK_RETURN: case VK_TAB: g.focus = 0; focused = false; res.committed = true; break;
            case VK_ESCAPE:
                memcpy(e.buf, e.restore, sizeof e.buf);
                g.focus = 0; focused = false; res.cancelled = true;
                break;
            case 'A': if (ctrl) { e.anchor = 0; e.caret = (int)strlen(e.buf); } else used = false; break;
            case 'C': case 'X':
                if (!ctrl) { used = false; break; }
                if (has_sel()) {
                    char t[256]; const int n = sel_hi() - sel_lo();
                    memcpy(t, e.buf + sel_lo(), (size_t)n); t[n] = 0;
                    gfx::clipboard_set(t);
                    if (k == 'X') { snapshot(); erase(sel_lo(), sel_hi()); }
                }
                break;
            case 'V':
                if (!ctrl) { used = false; break; }
                {
                    std::string t = gfx::clipboard_get();
                    for (char& ch : t) if (ch == '\r' || ch == '\n' || ch == '\t') ch = ' ';
                    if (numeric) { std::string f; for (char ch : t) if (isdigit((unsigned char)ch) || ch == '.' || ch == '-') f += ch; t = f; }
                    insert(t.c_str(), cap);
                    e.last_edit = -1;
                }
                break;
            case 'Z': case 'Y':
                if (!ctrl) { used = false; break; }
                {
                    char t[256]; memcpy(t, e.buf, sizeof t);
                    memcpy(e.buf, e.undo, sizeof e.buf); memcpy(e.undo, t, sizeof t);
                    std::swap(e.caret, e.undo_caret);
                    e.caret = std::min(e.caret, (int)strlen(e.buf)); e.anchor = e.caret;
                    e.last_edit = -1;
                }
                break;
            default: used = false;
            }
            if (used) In().keys[i] = 0;
        }
        // ---- typed characters ----
        if (focused) {
            for (wchar_t ch : In().text) {
                if (In().ctrl && !In().alt) continue;   // Ctrl+letter arrives as a control character or not at all
                if (numeric && !(iswdigit(ch) || ch == '.' || ch == '-' || ch == ',')) continue;
                char u[5]; utf8(ch == ',' && numeric ? (uint32_t)'.' : (uint32_t)ch, u);
                insert(u, cap);
            }
            In().text.clear();
        }
        if (e.caret != before_caret || e.anchor != before_anchor || strcmp(before, e.buf)) e.blink = g.time;
        if (strcmp(before, e.buf)) {
            // Text fields change live; number fields only on commit.
            if (!numeric) { snprintf(buf, cap, "%s", e.buf); res.changed = true; }
        }
        if (res.cancelled && !numeric) { snprintf(buf, cap, "%s", e.restore); res.changed = strcmp(before, e.restore) != 0; }
        if (!focused) e.id = 0;
    }
    res.focused = res.focused || focused;

    // ---- draw ----
    const float hv = ease_bool(id ^ 0x48, p.hovered, motion().hover);
    const float fv = ease_bool(id ^ 0x46, focused, motion().state);
    R().rect(box, A(mix(mix(c.field, c.field_hover, hv), c.field_hover, fv)), m.radius);
    if (fv > .01f) R().rect(box, A(alpha(c.accent, .6f * fv)), m.radius, 1);
    const char* s = focused ? e.buf : buf;
    const float ty = box.y + std::round((box.h - font_h(font)) * .5f);
    if (!*s && placeholder) {
        text({inner.x, ty}, placeholder, c.faint, font);
    }
    if (*s || focused) {
        const float full = g.r->text_width(s, font);
        float scroll = 0;
        if (focused) {
            const float cx = g.r->text_x(s, (size_t)e.caret, font);
            if (cx - e.scroll > inner.w - 2) e.scroll = cx - inner.w + 2;
            if (cx - e.scroll < 0) e.scroll = cx;
            e.scroll = std::clamp(e.scroll, 0.f, std::max(0.f, full - inner.w + 2));
            scroll = e.scroll;
        }
        // Number fields read right-aligned, like the value they replace.
        const float x0 = numeric && full < inner.w ? inner.r() - full : inner.x - scroll;
        R().push_clip({inner.x - 1, box.y, inner.w + 2, box.h});
        if (focused && has_sel()) {
            const float a = g.r->text_x(s, (size_t)sel_lo(), font), b = g.r->text_x(s, (size_t)sel_hi(), font);
            R().rect({x0 + a, ty - 2, b - a, font_h(font) + 4}, A(alpha(c.accent, .32f)), 2);
        }
        R().text({x0, ty}, s, A(c.text), font);
        if (focused) {
            // Solid while typing, then a soft blink.
            const double since = g.time - e.blink;
            const float on = since < .5 ? 1.f : .5f + .5f * std::cos((float)(since - .5) * 5.2f);
            const float cx = x0 + g.r->text_x(s, (size_t)e.caret, font);
            R().rect({std::round(cx * g.r->scale()) / g.r->scale(), ty - 1, 1.5f, font_h(font) + 2}, A(alpha(c.accent, clamp01(on * 1.4f))));
        }
        R().pop_clip();
    }
    return res;
}

} // namespace gk::ui::detail
