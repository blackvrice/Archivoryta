#pragma once
#include <cstddef>

namespace fuzzing {
int fuzzZip(const unsigned char* data, size_t size);
int fuzzTar(const unsigned char* data, size_t size);
} // namespace fuzzing
