// Walks the game's CSchemaSystem (schemasystem.dll):
//
//   SchemaSystem_001 vtable[13]  FindTypeScopeForModule(this, "client.dll", null)
//   TypeScope vtable[2]          FindDeclaredClass(this, &info, "C_BaseEntity")
//   CSchemaClassInfo   +0x08 name   +0x20 sizeof (i32)   +0x24 field count (i16)
//                      +0x29 base count (u8)   +0x30 fields   +0x38 bases
//   field (stride 0x20)  +0x00 name   +0x10 offset (i32)
//   base  (stride 0x10)  +0x00 offset of the base in the class   +0x08 its class info
//
// Every read is guarded and every class info is checked by its own name, so
// a changed layout reads as "can't walk", never as wrong offsets.
#include "game/schema.h"
#include "game/engine.h"
#include "core/log.h"
#include "core/mem.h"
#include "platform/probe.h"
#include <cstdio>
#include <cstring>

namespace gk::game::schema {
namespace {
constinit Offset* g_first = nullptr;
constinit Offset* g_last = nullptr;
Status g_status = Status::NotYet;
Summary g_summary{};
Probe p_schema{"Game", "Schema"};

// The module every part of the layer needs; the others (server.dll, loaded
// only while this process hosts the match) resolve on their own.
constexpr const char* kRequired = "client.dll";

// The verdicts of an optional module's offsets.
struct ModuleState {
    const char* module = nullptr;
    Status status = Status::NotYet;
    Summary summary{};
};
ModuleState g_modules[4];

constexpr int kFindScopeSlot = 13, kFindClassSlot = 2;
constexpr int kInfoName = 0x08, kInfoSize = 0x20, kInfoFieldCount = 0x24, kInfoBaseCount = 0x29;
constexpr int kInfoFields = 0x30, kInfoBases = 0x38;
constexpr int kFieldStride = 0x20, kFieldOffset = 0x10;
constexpr int kBaseStride = 0x10, kBaseInfo = 0x08;

bool read_name(uintptr_t at, char* out, size_t n) {
    const uintptr_t s = mem::rv<uintptr_t>(at);
    if (s < 0x10000 || !mem::read(s, out, n)) return false;
    out[n - 1] = 0;
    return out[0] != 0;
}

// The offset of `name` in `info`'s class, searching its bases (each at its
// own offset inside the class) after its own fields. -1 when absent.
int find_field(uintptr_t info, const char* name, int depth) {
    if (!info || depth > 16) return -1;
    const int count = mem::rv<int16_t>(info + kInfoFieldCount);
    const uintptr_t fields = mem::rv<uintptr_t>(info + kInfoFields);
    if (count > 0 && count < 4096 && fields > 0x10000) {
        char fn[96];
        for (int i = 0; i < count; ++i) {
            const uintptr_t f = fields + (uintptr_t)i * kFieldStride;
            if (read_name(f, fn, sizeof fn) && !strcmp(fn, name)) return mem::rv<int32_t>(f + kFieldOffset);
        }
    }
    const int bases = mem::rv<uint8_t>(info + kInfoBaseCount);
    const uintptr_t barr = mem::rv<uintptr_t>(info + kInfoBases);
    if (bases <= 0 || bases > 8 || barr < 0x10000) return -1;
    for (int i = 0; i < bases; ++i) {
        const uintptr_t e = barr + (uintptr_t)i * kBaseStride;
        const int at = mem::rv<int32_t>(e);
        const int off = find_field(mem::rv<uintptr_t>(e + kBaseInfo), name, depth + 1);
        if (off >= 0 && at >= 0 && at < 0x100000) return at + off;
    }
    return -1;
}

// One module's type scope and its class lookups, cached for one resolve pass.
struct Scope {
    const char* module = nullptr;
    void* scope = nullptr;
};

void* schema_system() { return engine::interface("schemasystem.dll", "SchemaSystem_001"); }

void* find_scope(void* sys, const char* module) {
    void* scope = nullptr;
    return engine::vcall(sys, kFindScopeSlot, (void*)module, nullptr, &scope) ? scope : nullptr;
}

// The class info for `cls`, checked by its own name; 0 when absent.
uintptr_t find_class(void* scope, const char* cls) {
    void* info = nullptr;
    if (!engine::vcall_out(scope, kFindClassSlot, &info, cls) || !info) return 0;
    char nm[128];
    if (!read_name((uintptr_t)info + kInfoName, nm, sizeof nm) || strcmp(nm, cls)) return 0;
    return (uintptr_t)info;
}

const char* name_of(const Offset& o, char* buf, size_t n) {
    snprintf(buf, n, "%s::%s", o.cls(), o.field() ? o.field() : "sizeof");
    return buf;
}
} // namespace

// Writes verdicts into Offsets (a friend).
struct Resolver {
    static void set(Offset& o, int value, State s) { o.value_ = value; o.state_ = s; }
    static void reset(Offset& o) { o.value_ = o.dumped_; o.state_ = State::Dumped; }
};

Offset::Offset(const char* cls, const char* field, int dumped, const char* module)
    : cls_(cls), field_(field), module_(module), dumped_(dumped), value_(dumped) {
    if (g_last) g_last->next_ = this; else g_first = this;
    g_last = this;
}
Offset* Offset::first() { return g_first; }

void reset() {
    for (Offset* o = g_first; o; o = o->next()) Resolver::reset(*o);
    g_status = Status::NotYet;
    g_summary = {};
    for (ModuleState& e : g_modules) e = {};
    p_schema.clear();
}

namespace {
// Resolves every Offset of `module` against its scope. Returns the summary;
// classes_found 0 means the walk broke (the offsets are put back).
Summary pass(void* scope, const char* module, int& classes_found, int& classes_asked) {
    Summary s{};
    classes_found = classes_asked = 0;
    const char* last_cls = nullptr;
    uintptr_t last_info = 0;
    for (Offset* o = g_first; o; o = o->next()) {
        if (strcmp(o->module(), module)) continue;
        ++s.total;
        if (!last_cls || strcmp(last_cls, o->cls())) {
            last_cls = o->cls();
            last_info = find_class(scope, o->cls());
            ++classes_asked;
            if (last_info) ++classes_found;
        }
        const int got = !last_info ? -1
                      : o->field() ? find_field(last_info, o->field(), 0)
                                   : mem::rv<int32_t>(last_info + kInfoSize);
        if (got < 0 || got > 0x100000) {
            Resolver::set(*o, o->dumped(), State::Missing);
            ++s.missing;
        } else if (got != o->dumped()) {
            Resolver::set(*o, got, State::Moved);
            ++s.moved;
        } else {
            Resolver::set(*o, got, State::Resolved);
            ++s.resolved;
        }
    }
    if (classes_found == 0)
        for (Offset* o = g_first; o; o = o->next())
            if (!strcmp(o->module(), module)) Resolver::reset(*o);
    return s;
}

void report(const char* module) {
    char buf[160];
    for (Offset* o = g_first; o; o = o->next()) {
        if (strcmp(o->module(), module)) continue;
        if (o->state() == State::Moved)
            GK_INFO("[schema] %s moved: 0x%X -> 0x%X", name_of(*o, buf, sizeof buf), o->dumped(), o->get());
        else if (o->state() == State::Missing)
            GK_ERROR("[schema] %s is gone from the schema (renamed or removed); what needs it stays off",
                     name_of(*o, buf, sizeof buf));
    }
}
} // namespace

Status resolve() {
    if (g_status != Status::NotYet) return g_status;
    void* sys = schema_system();
    if (!sys) return Status::NotYet;
    // A scope appears when its module registers, after load.
    void* scope = find_scope(sys, kRequired);
    if (!scope) return Status::NotYet;

    int classes_found = 0, classes_asked = 0;
    Summary s = pass(scope, kRequired, classes_found, classes_asked);
    // Not one class found: the walk itself is what broke, not the fields.
    if (classes_found == 0) {
        g_status = Status::Unavailable;
        g_summary = {s.total, 0, 0, 0, g_status};
        GK_ERROR("[schema] the schema system answered but none of %d classes resolved; its layout changed. "
                 "Using the dumped offsets for this build.", classes_asked);
        p_schema.set("can't walk the schema; %d dumped offsets in use", s.total);
        return g_status;
    }
    report(kRequired);
    s.status = g_status = Status::Done;
    g_summary = s;
    GK_INFO("[schema] %d offsets: %d as dumped, %d moved, %d missing", s.total, s.resolved, s.moved, s.missing);
    p_schema.set("%d offsets, %d moved, %d missing", s.total, s.moved, s.missing);
    return g_status;
}

Status resolve_module(const char* module) {
    if (!strcmp(module, kRequired)) return resolve();
    ModuleState* m = nullptr;
    for (ModuleState& e : g_modules) {
        if (e.module && !strcmp(e.module, module)) { m = &e; break; }
        if (!e.module) { e.module = module; m = &e; break; }
    }
    if (!m) return Status::Unavailable;
    if (m->status != Status::NotYet) return m->status;
    void* sys = schema_system();
    void* scope = sys ? find_scope(sys, module) : nullptr;
    if (!scope) return Status::NotYet;

    int classes_found = 0, classes_asked = 0;
    Summary s = pass(scope, module, classes_found, classes_asked);
    if (s.total == 0) {
        m->status = Status::Done;   // nothing declared there
    } else if (classes_found == 0) {
        m->status = Status::Unavailable;
        GK_ERROR("[schema] %s: none of %d classes resolved; its dumped offsets stay", module, classes_asked);
    } else {
        report(module);
        m->status = Status::Done;
        GK_INFO("[schema] %s: %d offsets: %d as dumped, %d moved, %d missing", module, s.total, s.resolved, s.moved,
                s.missing);
    }
    s.status = m->status;
    m->summary = s;
    return m->status;
}

Summary summary() { return g_summary; }

Summary summary(const char* module) {
    if (!strcmp(module, kRequired)) return g_summary;
    for (const ModuleState& e : g_modules)
        if (e.module && !strcmp(e.module, module)) return e.summary;
    return {};
}

} // namespace gk::game::schema
