#pragma once
#include <string_view>

namespace gk::script::steam {

// Script thread. A null error means Steam received the request locally.
// The caller can check read_name later for the resulting name.
bool read_name(char (&out)[256]);
const char* set_name(std::string_view name);
bool valid_name(std::string_view name);

// Test hosts can supply their own profile without contacting Steam.
using Fake = bool (*)(char* out, const char* desired);
void fake(Fake profile);

} // namespace gk::script::steam
