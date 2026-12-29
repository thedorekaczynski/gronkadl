// platform/settings.h - every user setting, declared once, addressable by path.
//
// A setting is declared at namespace scope in the feature that owns it:
//
//   static cfg::Bool  enabled{"aim.enabled", "Aim assist", false, "Steers onto the target while the key is held."};
//   static cfg::Float fov{"aim.fov", "Field of view", 8, {.lo = .5f, .hi = 180, .fmt = "%.1f\xC2\xB0", .log = true}};
//   static cfg::Choice mode{"aim.mode", "Mode", 1, {"Off", "Mouse", "pSilent"}};
//
// and read like the value it holds (`if (enabled && dist < fov) ...`). The path
// is its config key and its address: the config file, key binds, the menu's
// reset / copy / paste and search all work through the registry, never through
// per-feature code. The label and help are what the menu shows.
//
// Threads: the menu writes on the render thread, features read on any thread.
// Values are plain aligned scalars, so a read never tears (colours may, which
// costs one frame of a mixed colour).
#pragma once
#include "core/base.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string_view>
#include <type_traits>

namespace gk::cfg {

enum class Type : uint8_t { Bool, Int, Float, Choice, Color, Key, Text };

enum Flags : uint8_t {
    NoSave = 1,   // runtime state shown in the menu, never written to disk
    NoBind = 2,   // a switch that must not take a key bind
    // Owned by something that comes and goes (a script's settings): not in
    // the registry, so the config, binds and search never see it; its owner
    // saves it and keeps it alive while the menu can draw it.
    Detached = 4,
};

class Var {
public:
    Var(Type type, const char* path, const char* label, const char* help, uint8_t flags);
    Var(const Var&) = delete;
    Var& operator=(const Var&) = delete;
    virtual ~Var() = default;

    Type type() const { return type_; }
    const char* path() const { return path_; }
    const char* label() const { return label_; }
    const char* help() const { return help_; }
    uint8_t flags() const { return flags_; }
    // Bumped on every change: autosave and the menu's "modified" dot watch it.
    uint32_t version() const { return version_; }

    virtual void reset() = 0;
    virtual bool is_default() const = 0;
    // The value as people read it ("12.5 m", "On", "#ff3b3b"), and back.
    virtual void format(char* out, size_t n) const = 0;
    virtual void format_default(char* out, size_t n) const = 0;
    virtual bool parse(std::string_view text) = 0;
    // The raw value, for copy/paste between settings of the same type and size.
    virtual const void* raw() const = 0;
    virtual size_t raw_size() const = 0;
    virtual void set_raw(const void* p) = 0;

    // Key binds (platform/binds.h). A switch's key turns it on; a number's
    // or a choice's key holds it at the bind's value. Neither changes what
    // is saved. `bind_on`: what the key is doing to it now.
    virtual bool bindable() const { return false; }
    virtual bool bind_on() const { return false; }
    virtual void bind_hold(bool, double) {}
    virtual void bind_toggle(double) {}
    // A bind's value as the menu shows it ("40 HP", "pSilent"), and the
    // saved value as a number (a choice's index), where a bind starts.
    virtual void format_value(double, char* out, size_t n) const { if (n) *out = 0; }
    virtual double number() const { return 0; }

    Var* next() const { return next_; }
    static Var* first();
    static Var* find(std::string_view path);
    static int count();

protected:
    void changed() { ++version_; }

private:
    Type type_;
    uint8_t flags_;
    const char* path_;
    const char* label_;
    const char* help_;
    uint32_t version_ = 0;
    Var* next_ = nullptr;
};

template <class T, Type K>
class Value : public Var {
public:
    Value(const char* path, const char* label, T def, const char* help, uint8_t flags)
        : Var(K, path, label, help, flags), v_(def), def_(def) {}
    operator T() const { return v_; }
    T get() const { return v_; }
    T def() const { return def_; }
    void set(T v) { if (!(v == v_)) { v_ = v; changed(); } }
    void reset() override { set(def_); }
    bool is_default() const override { return v_ == def_; }
    const void* raw() const override { return &v_; }
    size_t raw_size() const override { return sizeof v_; }
    void set_raw(const void* p) override { T v; memcpy_(&v, p, sizeof v); set(clamp(v)); }
    virtual T clamp(T v) const { return v; }

protected:
    static void memcpy_(void* d, const void* s, size_t n) { auto* a = (unsigned char*)d; auto* b = (const unsigned char*)s; while (n--) *a++ = *b++; }
    T v_, def_;
};

class Bool : public Value<bool, Type::Bool> {
public:
    Bool(const char* path, const char* label, bool def, const char* help = nullptr, uint8_t flags = 0)
        : Value(path, label, def, help, flags) {}
    void format(char* out, size_t n) const override;
    void format_default(char* out, size_t n) const override;
    bool parse(std::string_view s) override;
    // A held shortcut affects the effective value without changing what
    // profiles, clipboard copies and the autosave version represent.
    bool stored() const { return v_; }
    bool get() const { return v_ || held_.load(std::memory_order_relaxed); }
    operator bool() const { return get(); }
    void hold(bool down) { held_.store(down, std::memory_order_relaxed); }
    void toggle() { set(!v_); }
    bool bindable() const override { return !(flags() & (NoBind | Detached)); }
    bool bind_on() const override { return get(); }
    void bind_hold(bool on, double) override { hold(on); }
    void bind_toggle(double) override { toggle(); }
    void format_value(double v, char* out, size_t n) const override;
    double number() const override { return v_ ? 1 : 0; }
private:
    std::atomic<bool> held_{false};
};

// A number or a choice a key can hold at another value: while the bind is
// on, get() reads the bind's value; what is saved (stored()) stays as set.
template <class T, Type K>
class Held : public Value<T, K> {
public:
    using Value<T, K>::Value;
    T stored() const { return this->v_; }
    T get() const { return on_.load(std::memory_order_relaxed) ? held_.load(std::memory_order_relaxed) : this->v_; }
    operator T() const { return get(); }
    bool bindable() const override { return !(this->flags() & (NoBind | Detached)); }
    bool bind_on() const override { return on_.load(std::memory_order_relaxed); }
    void bind_hold(bool on, double v) override {
        held_.store(this->clamp(from_number(v)), std::memory_order_relaxed);
        on_.store(on, std::memory_order_relaxed);
    }
    void bind_toggle(double v) override { bind_hold(!bind_on(), v); }
    double number() const override { return (double)this->v_; }
protected:
    static T from_number(double v) {
        if constexpr (std::is_same_v<T, float>) return (float)v;
        else return (T)(v < 0 ? v - .5 : v + .5);
    }
private:
    std::atomic<bool> on_{false};
    std::atomic<T> held_{};
};

// `top`: a lower top something else sets for now (Unsafe mode's), read each
// time. The menu's slider and a key's value stop there; null: `hi`.
struct IntOpts { int lo = 0, hi = 100; const char* fmt = "%d"; int step = 1; int (*top)() = nullptr; };
class Int : public Held<int, Type::Int> {
public:
    Int(const char* path, const char* label, int def, IntOpts o = {}, const char* help = nullptr, uint8_t flags = 0)
        : Held(path, label, def, help, flags), opts(o) {}
    void format(char* out, size_t n) const override;
    void format_default(char* out, size_t n) const override;
    void format_value(double v, char* out, size_t n) const override;
    bool parse(std::string_view s) override;
    int clamp(int v) const override { return v < opts.lo ? opts.lo : v > opts.hi ? opts.hi : v; }
    // The highest value that can be chosen now: `hi`, or `top` below it.
    int top() const {
        const int t = opts.top ? opts.top() : opts.hi;
        return t < opts.lo ? opts.lo : t > opts.hi ? opts.hi : t;
    }
    const IntOpts opts;
};

// `log` sliders move in ratio, for ranges that span decades (a field of view
// from half a degree to 180). `zero` is what the value reads as at 0, for
// settings where 0 means off ("Off" rather than "0 ms"). `top` as IntOpts'.
struct FloatOpts {
    float lo = 0, hi = 1; const char* fmt = "%.2f"; bool log = false; float step = 0; const char* zero = nullptr;
    float (*top)() = nullptr;
};
class Float : public Held<float, Type::Float> {
public:
    Float(const char* path, const char* label, float def, FloatOpts o = {}, const char* help = nullptr, uint8_t flags = 0)
        : Held(path, label, def, help, flags), opts(o) {}
    void format(char* out, size_t n) const override;
    void format_default(char* out, size_t n) const override;
    void format_value(double v, char* out, size_t n) const override;
    bool parse(std::string_view s) override;
    float clamp(float v) const override;
    float top() const {
        const float t = opts.top ? opts.top() : opts.hi;
        return t < opts.lo ? opts.lo : t > opts.hi ? opts.hi : t;
    }
    const FloatOpts opts;
};

class Choice : public Held<int, Type::Choice> {
public:
    static constexpr int kMax = 24;
    // Options something else rules out for now (Unsafe mode's), read each
    // time: bit i locks option i. The menu's list and a key's value show
    // them greyed, with `why` as their tooltip, and never pick one.
    struct Lock {
        uint32_t (*locked)() = nullptr;
        const char* why = nullptr;
    };
    Choice(const char* path, const char* label, int def, std::initializer_list<const char*> names,
           const char* help = nullptr, uint8_t flags = 0);
    Choice(const char* path, const char* label, int def, std::initializer_list<const char*> names, const char* help,
           Lock lock, uint8_t flags = 0)
        : Choice(path, label, def, names, help, flags) {
        this->lock = lock;
    }
    // The names from an array, for settings made from data (one per ability).
    Choice(const char* path, const char* label, int def, const char* const* names, int count,
           const char* help = nullptr, uint8_t flags = 0);
    void format(char* out, size_t n) const override;
    void format_default(char* out, size_t n) const override;
    void format_value(double v, char* out, size_t n) const override;
    bool parse(std::string_view s) override;
    int clamp(int v) const override { return v < 0 ? 0 : v >= count ? count - 1 : v; }
    const char* name(int i) const { return i >= 0 && i < count ? names[i] : ""; }
    const char* names[kMax]{};
    // An option's own tooltip in the menu's list, where it needs one.
    const char* helps[kMax]{};
    int count = 0;
    Lock lock{};
    uint32_t locks() const { return lock.locked ? lock.locked() : 0; }
    bool locked(int i) const { return i >= 0 && i < 32 && (locks() >> i & 1); }
};

class Color : public Value<gk::Color, Type::Color> {
public:
    Color(const char* path, const char* label, gk::Color def, const char* help = nullptr, uint8_t flags = 0)
        : Value(path, label, def, help, flags) {}
    void format(char* out, size_t n) const override;
    void format_default(char* out, size_t n) const override;
    bool parse(std::string_view s) override;
};

// A key or mouse button (Windows virtual-key code; 0 = none).
class Key : public Value<int, Type::Key> {
public:
    Key(const char* path, const char* label, int def, const char* help = nullptr, uint8_t flags = 0)
        : Value(path, label, def, help, flags) {}
    void format(char* out, size_t n) const override;
    void format_default(char* out, size_t n) const override;
    bool parse(std::string_view s) override;
};

class Text : public Var {
public:
    static constexpr size_t kCap = 128;
    Text(const char* path, const char* label, const char* def, const char* help = nullptr, uint8_t flags = 0);
    const char* get() const { return v_; }
    operator const char*() const { return v_; }
    void set(std::string_view s);
    char* buffer() { return v_; }   // for the text field; call touch() after editing
    void touch() { changed(); }
    void reset() override;
    bool is_default() const override;
    void format(char* out, size_t n) const override;
    void format_default(char* out, size_t n) const override;
    bool parse(std::string_view s) override { set(s); return true; }
    const void* raw() const override { return v_; }
    size_t raw_size() const override { return kCap; }
    void set_raw(const void* p) override { set((const char*)p); }

private:
    char v_[kCap]{}, def_[kCap]{};
};

// Key names shared by binds, the key chip and the config file.
const char* key_name(int vk);
int key_from_name(std::string_view name);

} // namespace gk::cfg
