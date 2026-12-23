// libFuzzer 진입점 — FUZZ_TARGET_ZIP 또는 FUZZ_TARGET_TAR 를 정의해 빌드한다 (clang -fsanitize=fuzzer,address,undefined).
#include <cstddef>
#include <cstdint>

#include "fuzz_targets.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
#if defined(FUZZ_TARGET_ZIP)
    return fuzzing::fuzzZip(data, size);
#else
    return fuzzing::fuzzTar(data, size);
#endif
}
