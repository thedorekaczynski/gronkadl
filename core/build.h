// core/build.h - which build this is. A crash report's module+offset frames
// only mean something against the PDB of the same build: the log's session
// header and Settings both show this.
#pragma once

namespace gk::build {

const char* hash();       // the commit, "c0d47ab12f"
const char* dirty();      // "" from a clean tree, else a short id of the uncommitted changes
const char* time();       // when this identity was compiled, "Dec 15 2026 05:20:11"
const char* describe();   // "c0d47ab12f+3f2a9c1d, Dec 15 2026 05:20:11"

} // namespace gk::build
