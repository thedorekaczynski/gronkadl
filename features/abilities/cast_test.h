// features/abilities/cast_test.h - the cast assist driven by the live test
// (features/developer/casttest.cpp): one slot cast once as if its key were
// pressed with its card on in pSilent and Press, whatever its card says, and
// what the cast did. Game thread only.
#pragma once
#include <cstdint>

namespace gk::abilities {

struct CastTest {
    bool running = false;        // armed, or the request is still open
    bool cast = false;           // the press went out
    char ability[32]{};
    char target_name[24]{};
    uint32_t target = 0;         // the hero it went at
    double pressed = 0;          // gk::now() of the press
    double delay = 0;            // the cast delay it was led through
    double flight = -1;          // seconds of projectile flight; -1 when not led
    float distance = 0, speed = 0;
    bool sure_known = false;     // the sure-hit check could tell
    bool sure = false;
    int ways = 0, hits = 0;
    const char* why = "";        // when it didn't cast: why (string literals only)
};

// Arms slot `slot` (0 to 3). False with `why` when a test is under way or the
// slot can't be.
bool test_cast(int slot, const char** why = nullptr);
const CastTest& test_state();

} // namespace gk::abilities
