#pragma once
#include <cstdint>
#include <vector>

namespace d3d {

// every pixel shader container in a file or an image, whatever holds it, gzip members unpacked, as a source for
// share's recipes
void AddPixelShaders(const std::vector<uint8_t>& bytes);

}  // namespace d3d
