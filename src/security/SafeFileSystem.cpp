#include "security/SafeFileSystem.hpp"

#include <atomic>
#include <chrono>
#include <random>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

std::string numberedName(std::string_view fileName, u64 n) {
    const usize dot = fileName.rfind('.');
    const bool hasExt = dot != std::string_view::npos && dot != 0;
    std::string stem(hasExt ? fileName.substr(0, dot) : fileName);
    std::string ext(hasExt ? fileName.substr(dot) : std::string_view{});
    return stem + " (" + std::to_string(n) + ")" + ext;
}

std::string randomTempName() {
    static std::atomic<u64> counter{0};
    thread_local std::mt19937_64 rng{std::random_device{}() ^
                                     static_cast<u64>(std::chrono::steady_clock::now().time_since_epoch().count())};
    const u64 v = rng() ^ (counter.fetch_add(1) << 1);
    static constexpr char kHex[] = "0123456789abcdef";
    std::string s = ".arct-";
    for (int i = 0; i < 16; ++i) {
        s.push_back(kHex[(v >> (i * 4)) & 0xF]);
    }
    s += ".tmp";
    return s;
}

} // namespace archivoryta::detail
