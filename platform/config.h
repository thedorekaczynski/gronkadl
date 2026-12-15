// platform/config.h - settings and binds on disk, as JSON.
//
//   %APPDATA%\gronkadl\config.json          the live config, autosaved
//   %APPDATA%\gronkadl\configs\<name>.json   saved profiles
//
//   { "version": 2,
//     "settings": { "aim.fov": 8.0, "esp.box_color": "#ff3b3b", ... },
//     "binds": [ { "path": "aim.enabled", "key": "Mouse 5", "mode": "Hold" } ] }
//
// A key the file lacks keeps its default, and a key the program no longer has
// is ignored, so configs survive both new and removed settings.
#pragma once
#include <string>
#include <vector>

namespace gk::config {

void set_folder(const char* folder);     // default: %APPDATA%\gronkadl
const char* folder();

bool load(const char* profile = nullptr);   // null = the live config
bool save(const char* profile = nullptr);
bool remove(const char* profile);
std::vector<std::string> profiles();

// Saves the live config when a setting changed and has then been left alone
// for `quiet` seconds. Worker thread.
void autosave_tick(double quiet = 1.5);
// The last load/save outcome, for the Config page.
const char* status();

} // namespace gk::config
