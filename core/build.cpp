#include "core/build.h"
#include "build_info.h"   // generated in the build folder by tools/build_info.cmake

namespace gk::build {

const char* hash() { return GK_GIT_HASH; }
const char* dirty() { return GK_GIT_DIRTY; }
// This file is recompiled only when the identity changes, so its compile
// time is when this commit (or this set of edits) was first built.
const char* time() { return __DATE__ " " __TIME__; }
const char* describe() {
    static const char* text = sizeof(GK_GIT_DIRTY) > 1 ? GK_GIT_HASH "+" GK_GIT_DIRTY ", " __DATE__ " " __TIME__
                                                         : GK_GIT_HASH ", " __DATE__ " " __TIME__;
    return text;
}

} // namespace gk::build
