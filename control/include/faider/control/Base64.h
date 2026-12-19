#pragma once

// base64, for a plugin's saved state in a mix.

#include <cstdint>
#include <string>
#include <vector>

namespace faider::control {

std::string base64(const uint8_t* data, size_t size);
// Decodes base64 (padding optional); false if it isn't base64.
bool unbase64(const std::string& text, std::vector<uint8_t>& out);

}  // namespace faider::control
