#include "game/enums.h"
#include "game/engine.h"
#include "core/clock.h"
#include "core/log.h"
#include "platform/probe.h"
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <unordered_map>

namespace gk::game::enums {
namespace {
constinit Value* g_first = nullptr;
constinit Value* g_last = nullptr;
Status g_status = Status::NotYet;
Summary g_summary{};
Probe p_enums{"Game", "Enums"};
// Every table resolve() read, kept for name(). Written before g_status says
// Done, read only after.
struct Kept { const char* prefix; Table table; };
std::vector<Kept> g_tables;

constexpr int kStride = 0x20, kValueAt = 0x08;
constexpr size_t kNameMax = 96;

struct Section { uintptr_t at; size_t size; };

// The image's initialised, readable, non-code sections: where the names and
// the records live. `preferred` gets the header's image base.
std::vector<Section> data_sections(mem::Module m, uint64_t& preferred) {
    std::vector<Section> out;
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if (!mem::read(m.base, &dos, sizeof dos) || dos.e_magic != IMAGE_DOS_SIGNATURE) return out;
    if (!mem::read(m.base + dos.e_lfanew, &nt, sizeof nt) || nt.Signature != IMAGE_NT_SIGNATURE) return out;
    preferred = nt.OptionalHeader.ImageBase;
    const uintptr_t table = m.base + dos.e_lfanew + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) +
                            nt.FileHeader.SizeOfOptionalHeader;
    for (int i = 0; i < nt.FileHeader.NumberOfSections; ++i) {
        IMAGE_SECTION_HEADER s{};
        if (!mem::read(table + i * sizeof s, &s, sizeof s)) break;
        const DWORD c = s.Characteristics;
        if (!(c & IMAGE_SCN_CNT_INITIALIZED_DATA) || !(c & IMAGE_SCN_MEM_READ) || (c & IMAGE_SCN_MEM_EXECUTE)) continue;
        if (s.VirtualAddress >= m.size) continue;
        const size_t size = std::min<size_t>(s.Misc.VirtualSize, m.size - s.VirtualAddress);
        if (size) out.push_back({m.base + s.VirtualAddress, size});
    }
    return out;
}

bool load(const Section& s, std::vector<uint8_t>& buf) {
    buf.resize(s.size);
    // Page by page: one unreadable page costs that page, not the section.
    bool any = false;
    for (size_t off = 0; off < s.size; off += 0x1000) {
        const size_t n = std::min<size_t>(0x1000, s.size - off);
        if (mem::read(s.at + off, buf.data() + off, n)) any = true;
        else memset(buf.data() + off, 0, n);
    }
    return any;
}

struct Name { uintptr_t at; char text[64]; };
struct Hit { uintptr_t at; int name; int64_t value; };

const char* name_of(const Value& v, char* buf, size_t n) {
    snprintf(buf, n, "%s%s", v.prefix(), v.name());
    return buf;
}

// The schema's record for one enum: its name at +0x00, the enumerator count
// (u16) at +0x14, the enumerators at +0x18 (the same 0x20 records).
constexpr int kEnumCountAt = 0x14, kEnumTableAt = 0x18;

// An enum named by itself ("PlayerConnectedState::"), for enumerators with no
// prefix of their own ("Connected"): its record is the one pointing at its
// name, and the record says where its enumerators are.
Table read_scoped(mem::Module m, const std::vector<Section>& sections, uint64_t preferred, const char* name,
                  size_t len) {
    Table t;
    // A pointer as the image holds it (its own base when running, the
    // preferred one when mapped as data) to an address we can read; 0 outside.
    const auto local = [&](uint64_t p) -> uintptr_t {
        if (p >= m.base && p < m.base + m.size) return (uintptr_t)p;
        if (p >= preferred && p < preferred + m.size) return (uintptr_t)(p - preferred + m.base);
        return 0;
    };
    std::vector<uint8_t> buf;
    std::vector<uint64_t> wanted;   // the name's address, under either base
    for (const Section& s : sections) {
        if (!load(s, buf)) continue;
        const uint8_t* p = buf.data();
        const uint8_t* end = p + buf.size();
        for (const uint8_t* at = p; (at = std::search(at, end, name, name + len)) != end; ++at)
            if (at > p && at[-1] == 0 && at + len < end && at[len] == 0) {
                const uintptr_t a = s.at + (at - p);
                wanted.push_back(a);
                wanted.push_back(preferred + (a - m.base));
            }
    }
    if (wanted.empty()) { t.why = "no enum of that name"; return t; }
    int found = 0;
    for (const Section& s : sections) {
        if (!load(s, buf)) continue;
        for (size_t off = (8 - s.at % 8) % 8; off + kEnumTableAt + 8 <= buf.size(); off += 8) {
            uint64_t q;
            memcpy(&q, buf.data() + off, 8);
            if (std::find(wanted.begin(), wanted.end(), q) == wanted.end()) continue;
            uint16_t count;
            uint64_t table;
            memcpy(&count, buf.data() + off + kEnumCountAt, 2);
            memcpy(&table, buf.data() + off + kEnumTableAt, 8);
            const uintptr_t at = local(table);
            if (!at || !count || count > 4096) continue;
            Table candidate;
            for (int i = 0; i < count; ++i) {
                uint64_t text_at = 0;
                Entry e{};
                if (!mem::read(at + i * kStride, &text_at, 8) || !mem::read(at + i * kStride + kValueAt, &e.value, 8))
                    break;
                const uintptr_t text = local(text_at);
                if (!text || !mem::read(text, e.name, sizeof e.name - 1)) break;
                if (!(isalpha((unsigned char)e.name[0]) || e.name[0] == '_')) break;
                candidate.entries.push_back(e);
            }
            if ((int)candidate.entries.size() != count) continue;
            if (found++ && (candidate.entries.size() != t.entries.size() ||
                            memcmp(candidate.entries.data(), t.entries.data(), count * sizeof(Entry)))) {
                t = {};
                t.why = "two records of that enum disagree";
                return t;
            }
            t = std::move(candidate);
        }
    }
    if (!found) { t.why = "no record for that enum"; return t; }
    for (size_t i = 0; i < t.entries.size(); ++i)
        for (size_t j = 0; j < i; ++j)
            if (!strcmp(t.entries[i].name, t.entries[j].name)) {
                t = {};
                t.why = "a name repeats in the records";
                return t;
            }
    t.ok = true;
    return t;
}
} // namespace

const Entry* Table::find(const char* name) const {
    for (const Entry& e : entries) if (!strcmp(e.name, name)) return &e;
    return nullptr;
}

Table read(mem::Module m, const char* prefix) {
    Table t;
    uint64_t preferred = 0;
    const std::vector<Section> sections = data_sections(m, preferred);
    if (sections.empty()) { t.why = "no readable data sections"; return t; }
    const size_t plen = strlen(prefix);
    if (!plen || plen >= kNameMax) { t.why = "bad prefix"; return t; }
    if (plen > 2 && !strcmp(prefix + plen - 2, "::")) return read_scoped(m, sections, preferred, prefix, plen - 2);

    // 1. Every string that starts with the prefix (a NUL before it, so a
    //    longer name that merely contains it doesn't count).
    std::vector<uint8_t> buf;
    std::vector<Name> names;
    for (const Section& s : sections) {
        if (!load(s, buf)) continue;
        const uint8_t* p = buf.data();
        const uint8_t* end = p + buf.size();
        for (const uint8_t* at = p; (at = std::search(at, end, prefix, prefix + plen)) != end; ++at) {
            if (at > p && at[-1] != 0) continue;
            const uint8_t* stop = (const uint8_t*)memchr(at, 0, std::min<size_t>(kNameMax, end - at));
            if (!stop || stop - at - (ptrdiff_t)plen >= (ptrdiff_t)sizeof(Name::text)) continue;
            Name n{s.at + (at - p), {}};
            memcpy(n.text, at + plen, stop - at - plen);
            names.push_back(n);
        }
    }
    if (names.empty()) { t.why = "no names with the prefix"; return t; }

    // 2. Every 8-byte-aligned pointer to one of them. A relocated image holds
    //    its own base in them; one mapped as data, the header's.
    std::unordered_map<uint64_t, int> wanted;
    uint64_t lo = ~0ull, hi = 0;
    for (int i = 0; i < (int)names.size(); ++i)
        for (uint64_t base : {(uint64_t)m.base, preferred}) {
            const uint64_t a = base + (names[i].at - m.base);
            wanted.emplace(a, i);
            lo = std::min(lo, a);
            hi = std::max(hi, a);
        }
    std::vector<Hit> hits;
    for (const Section& s : sections) {
        if (!load(s, buf)) continue;
        for (size_t off = (8 - s.at % 8) % 8; off + kValueAt + 8 <= buf.size(); off += 8) {
            uint64_t q;
            memcpy(&q, buf.data() + off, 8);
            if (q < lo || q > hi) continue;
            const auto it = wanted.find(q);
            if (it == wanted.end()) continue;
            int64_t value;
            memcpy(&value, buf.data() + off + kValueAt, 8);
            hits.push_back({s.at + off, it->second, value});
        }
    }
    if (hits.empty()) { t.why = "nothing points at the names"; return t; }

    // 3. The records: the longest run of hits one stride apart. Other
    //    pointers to the same names (a lookup table, a debug list) aren't in it.
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.at < b.at; });
    size_t best = 0, best_len = 0, second_len = 0;
    for (size_t i = 0; i < hits.size();) {
        size_t j = i + 1;
        while (j < hits.size() && hits[j].at - hits[j - 1].at == kStride) ++j;
        const size_t len = j - i;
        if (len > best_len) { second_len = best_len; best_len = len; best = i; }
        else if (len > second_len) second_len = len;
        i = j;
    }
    if (best_len < 4) { t.why = "no run of enumerator records"; return t; }
    if (second_len == best_len) { t.why = "two runs of records look alike"; return t; }
    for (size_t i = best; i < best + best_len; ++i) {
        Entry e{};
        memcpy(e.name, names[hits[i].name].text, sizeof e.name);
        e.value = hits[i].value;
        if (t.find(e.name)) { t.entries.clear(); t.why = "a name repeats in the records"; return t; }
        t.entries.push_back(e);
    }
    t.ok = true;
    return t;
}

// Writes verdicts into Values (a friend).
struct Resolver {
    static void set(Value& v, int64_t value, State s) { v.value_ = value; v.state_ = s; }
    static void reset(Value& v) { v.value_ = v.checked_; v.state_ = State::Dumped; }
};

Value::Value(const char* prefix, const char* name, int64_t checked)
    : prefix_(prefix), name_(name), checked_(checked), value_(checked) {
    if (g_last) g_last->next_ = this; else g_first = this;
    g_last = this;
}
Value* Value::first() { return g_first; }

void reset() {
    for (Value* v = g_first; v; v = v->next()) Resolver::reset(*v);
    g_status = Status::NotYet;
    g_tables.clear();
    g_summary = {};
    p_enums.clear();
}

Status resolve() {
    if (g_status != Status::NotYet) return g_status;
    const mem::Module m = engine::client();
    if (!m) return Status::NotYet;

    const double t0 = now();
    Summary s{};
    int tables = 0, found = 0;
    char buf[160];
    // One table per prefix, read once, in the order the Values name them.
    for (Value* v = g_first; v; v = v->next()) {
        bool seen = false;
        for (Value* u = g_first; u != v; u = u->next()) seen = seen || !strcmp(u->prefix(), v->prefix());
        if (seen) continue;
        ++tables;
        const Table table = read(m, v->prefix());
        if (!table.ok) {
            GK_ERROR("[enums] %s*: %s; the checked values stay", v->prefix(), table.why);
            continue;
        }
        ++found;
        g_tables.push_back({v->prefix(), table});
        for (Value* u = v; u; u = u->next()) {
            if (strcmp(u->prefix(), v->prefix())) continue;
            const Entry* e = table.find(u->name());
            // A value declared to fit an int must still fit one; a wide one
            // (a 64-bit button) takes any.
            const bool narrow = u->checked() >= INT32_MIN && u->checked() <= INT32_MAX;
            if (!e || (narrow && (e->value < INT32_MIN || e->value > INT32_MAX))) {
                Resolver::set(*u, u->checked(), State::Missing);
                GK_ERROR("[enums] %s is gone from the game; what needs it stays off", name_of(*u, buf, sizeof buf));
            } else if (e->value != u->checked()) {
                Resolver::set(*u, e->value, State::Moved);
                GK_INFO("[enums] %s moved: %lld -> %lld", name_of(*u, buf, sizeof buf), (long long)u->checked(),
                        (long long)e->value);
            } else {
                Resolver::set(*u, u->checked(), State::Resolved);
            }
        }
    }
    for (Value* v = g_first; v; v = v->next()) {
        ++s.total;
        if (v->state() == State::Resolved) ++s.resolved;
        else if (v->state() == State::Moved) ++s.moved;
        else if (v->state() == State::Missing) ++s.missing;
    }
    s.status = g_status = found ? Status::Done : Status::Unavailable;
    g_summary = s;
    GK_INFO("[enums] %d values from %d of %d tables in %.0f ms: %d as checked, %d moved, %d missing", s.total, found,
            tables, (now() - t0) * 1000, s.resolved, s.moved, s.missing);
    p_enums.set("%d values, %d moved, %d missing%s", s.total, s.moved, s.missing, found ? "" : " (no tables)");
    return g_status;
}

Summary summary() { return g_summary; }

const char* name(const char* prefix, int64_t value) {
    if (g_status != Status::Done) return nullptr;
    for (const Kept& k : g_tables) {
        if (strcmp(k.prefix, prefix)) continue;
        for (const Entry& e : k.table.entries) if (e.value == value) return e.name;
    }
    return nullptr;
}

} // namespace gk::game::enums
