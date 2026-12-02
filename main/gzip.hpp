// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace okou {

// Decompresses one complete gzip member and verifies its CRC-32 and length trailer.
// Throws std::runtime_error when the data is corrupt or truncated, has trailing bytes,
// or expands beyond `limit` bytes.
std::string gunzip(std::string_view compressed, std::size_t limit);

} // namespace okou
