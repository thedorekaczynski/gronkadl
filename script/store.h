// script/store.h - a script's own data, kept between sessions: a table of
// keyed JSON values (store.json) plus append-only logs (logs/<name>.jsonl).
//
// One store per script file, in the data folder, so every Steam account on
// the PC shares it. Writes are atomic: the table goes to a temporary file
// that then replaces store.json, so a crash leaves the old or the new one,
// never half of each. Sizes are capped (kMaxTable, kMaxLog) so a runaway
// script can't fill the disk.
#pragma once
#include "nlohmann/json.hpp"
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace gk::script {

class Store {
public:
    static constexpr size_t kMaxTable = 8u << 20;    // bytes of store.json
    static constexpr size_t kMaxLog = 16u << 20;     // bytes per log file
    static constexpr size_t kMaxKey = 200;

    explicit Store(std::filesystem::path dir);

    // Reads store.json; a missing file is an empty table. False with `error`
    // when the file is there but unreadable (it is then left alone, and
    // nothing is written over it).
    bool load(std::string& error);

    const nlohmann::json* get(std::string_view key) const;
    bool set(std::string_view key, nlohmann::json value, std::string& error);   // null removes
    std::vector<std::string> keys() const;
    size_t size() const { return bytes_; }

    // Appends one line to logs/<log>.jsonl. Log names: letters, digits, '-'
    // and '_', up to 32.
    bool append(std::string_view log, const nlohmann::json& entry, std::string& error);
    // The newest `n` entries of a log, oldest first.
    bool tail(std::string_view log, int n, std::vector<nlohmann::json>& out, std::string& error) const;

    bool dirty() const { return dirty_; }
    // Writes store.json if it changed. False with `error` when the write failed.
    bool flush(std::string& error);

    static bool valid_log_name(std::string_view name);

private:
    std::filesystem::path dir_;
    std::map<std::string, nlohmann::json, std::less<>> table_;
    std::map<std::string, size_t, std::less<>> sizes_;   // each entry's share of store.json
    size_t bytes_ = 2;
    bool dirty_ = false;
    bool readonly_ = false;   // store.json was there but unreadable
};

// Writes `bytes` to `path` through a temporary file in the same folder.
bool write_atomic(const std::filesystem::path& path, std::string_view bytes, std::string& error);
bool read_file(const std::filesystem::path& path, std::string& out, size_t cap);

} // namespace gk::script
