#include "script/store.h"
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cstdio>

namespace gk::script {

namespace fs = std::filesystem;

bool read_file(const fs::path& path, std::string& out, size_t cap) {
    out.clear();
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    char buf[16384];
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        if (out.size() + n > cap) { ok = false; break; }
        out.append(buf, n);
    }
    fclose(f);
    return ok;
}

bool write_atomic(const fs::path& path, std::string_view bytes, std::string& error) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    fs::path tmp = path;
    tmp += L".tmp";
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f) { error = "can't write " + path.filename().string(); return false; }
    const bool wrote = fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size() && fflush(f) == 0;
    fclose(f);
    if (!wrote || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        fs::remove(tmp, ec);
        error = "can't write " + path.filename().string() + " (disk full or the file is locked?)";
        return false;
    }
    return true;
}

Store::Store(fs::path dir) : dir_(std::move(dir)) {}

bool Store::valid_log_name(std::string_view name) {
    return !name.empty() && name.size() <= 32 &&
           std::all_of(name.begin(), name.end(), [](char c) { return std::isalnum((unsigned char)c) || c == '-' || c == '_'; });
}

bool Store::load(std::string& error) {
    table_.clear();
    sizes_.clear();
    bytes_ = 2;
    dirty_ = readonly_ = false;
    std::string text;
    const fs::path file = dir_ / "store.json";
    std::error_code ec;
    if (!fs::exists(file, ec)) return true;
    if (!read_file(file, text, kMaxTable + 1)) {
        readonly_ = true;
        error = "store.json is unreadable or over 8 MB; it is left as it is and nothing is saved";
        return false;
    }
    nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object()) {
        readonly_ = true;
        error = "store.json isn't valid JSON; it is left as it is and nothing is saved";
        return false;
    }
    for (auto& [k, v] : j.items()) {
        const size_t sz = k.size() + 4 + v.dump().size();
        sizes_[k] = sz;
        bytes_ += sz;
        table_[k] = std::move(v);
    }
    return true;
}

const nlohmann::json* Store::get(std::string_view key) const {
    auto it = table_.find(key);
    return it == table_.end() ? nullptr : &it->second;
}

bool Store::set(std::string_view key, nlohmann::json value, std::string& error) {
    if (key.empty() || key.size() > kMaxKey) { error = "a store key is 1 to 200 bytes"; return false; }
    if (readonly_) { error = "the store couldn't be read at load, so it can't be written"; return false; }
    auto old = sizes_.find(key);
    const size_t before = old == sizes_.end() ? 0 : old->second;
    if (value.is_null()) {
        if (old == sizes_.end()) return true;
        bytes_ -= before;
        sizes_.erase(old);
        table_.erase(table_.find(key));
        dirty_ = true;
        return true;
    }
    const size_t sz = key.size() + 4 + value.dump().size();
    if (bytes_ - before + sz > kMaxTable) { error = "the store is full (8 MB)"; return false; }
    bytes_ = bytes_ - before + sz;
    sizes_[std::string(key)] = sz;
    table_[std::string(key)] = std::move(value);
    dirty_ = true;
    return true;
}

std::vector<std::string> Store::keys() const {
    std::vector<std::string> out;
    out.reserve(table_.size());
    for (const auto& kv : table_) out.push_back(kv.first);
    return out;
}

bool Store::flush(std::string& error) {
    if (!dirty_ || readonly_) return true;
    nlohmann::json j = nlohmann::json::object();
    for (const auto& [k, v] : table_) j[k] = v;
    if (!write_atomic(dir_ / "store.json", j.dump(1), error)) return false;
    dirty_ = false;
    return true;
}

bool Store::append(std::string_view log, const nlohmann::json& entry, std::string& error) {
    if (!valid_log_name(log)) { error = "a log name is 1 to 32 letters, digits, - or _"; return false; }
    const fs::path file = dir_ / "logs" / (std::string(log) + ".jsonl");
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    const std::string line = entry.dump() + "\n";
    const auto have = fs::exists(file, ec) ? fs::file_size(file, ec) : 0;
    if (have + line.size() > kMaxLog) { error = "the log " + std::string(log) + " is full (16 MB)"; return false; }
    FILE* f = _wfopen(file.c_str(), L"ab");
    if (!f) { error = "can't open the log " + std::string(log); return false; }
    const bool ok = fwrite(line.data(), 1, line.size(), f) == line.size();
    fclose(f);
    if (!ok) error = "can't write the log " + std::string(log);
    return ok;
}

bool Store::tail(std::string_view log, int n, std::vector<nlohmann::json>& out, std::string& error) const {
    out.clear();
    if (!valid_log_name(log)) { error = "a log name is 1 to 32 letters, digits, - or _"; return false; }
    if (n <= 0) return true;
    const fs::path file = dir_ / "logs" / (std::string(log) + ".jsonl");
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return true;   // no log yet: nothing in it
    // Read backwards in blocks until there are n full lines.
    _fseeki64(f, 0, SEEK_END);
    const int64_t size = _ftelli64(f);
    int64_t from = size;
    std::string tailbuf;
    int lines = 0;
    while (from > 0 && lines <= n) {
        const int64_t step = std::min<int64_t>(from, 64 * 1024);
        from -= step;
        std::string block((size_t)step, '\0');
        _fseeki64(f, from, SEEK_SET);
        if (fread(block.data(), 1, (size_t)step, f) != (size_t)step) break;
        lines += (int)std::count(block.begin(), block.end(), '\n');
        tailbuf.insert(0, block);
        if (tailbuf.size() > kMaxLog) break;
    }
    fclose(f);
    size_t at = 0;
    if (from > 0) at = tailbuf.find('\n') + 1;   // a partial first line
    std::vector<std::string_view> all;
    std::string_view view(tailbuf);
    while (at < view.size()) {
        size_t end = view.find('\n', at);
        if (end == std::string_view::npos) end = view.size();
        if (end > at) all.push_back(view.substr(at, end - at));
        at = end + 1;
    }
    const size_t first = all.size() > (size_t)n ? all.size() - (size_t)n : 0;
    for (size_t i = first; i < all.size(); ++i) {
        nlohmann::json j = nlohmann::json::parse(all[i], nullptr, false);
        if (!j.is_discarded()) out.push_back(std::move(j));
    }
    return true;
}

} // namespace gk::script
