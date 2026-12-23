#include <archivoryta/stream/Stream.hpp>

#include <array>
#include <vector>

#include "core/Internal.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

Status readExact(InputStream& in, ByteSpan out) {
    usize done = 0;
    while (done < out.size()) {
        auto n = in.read(out.subspan(done));
        if (!n) {
            return std::unexpected(n.error());
        }
        if (*n == 0) {
            return makeError(ErrorCode::TruncatedArchive, "unexpected end of stream");
        }
        done += *n;
    }
    return {};
}

Status readExactAt(RandomAccessInput& in, u64 offset, ByteSpan out) {
    usize done = 0;
    while (done < out.size()) {
        auto n = in.readAt(offset + done, out.subspan(done));
        if (!n) {
            return std::unexpected(n.error());
        }
        if (*n == 0) {
            return makeError(ErrorCode::TruncatedArchive, "unexpected end of data");
        }
        done += *n;
    }
    return {};
}

Result<u64> copyStream(InputStream& in, OutputStream& out, ByteSpan buffer) {
    std::vector<std::byte> own;
    if (buffer.empty()) {
        own.resize(64 * 1024);
        buffer = own;
    }
    u64 total = 0;
    for (;;) {
        auto n = in.read(buffer);
        if (!n) {
            return std::unexpected(n.error());
        }
        if (*n == 0) {
            return total;
        }
        if (auto s = out.write(buffer.first(*n)); !s) {
            return std::unexpected(s.error());
        }
        total += *n;
    }
}

Result<std::vector<std::byte>> readAll(InputStream& in, u64 maxSize) {
    return detail::guard([&]() -> Result<std::vector<std::byte>> {
        std::vector<std::byte> data;
        if (auto rem = in.remaining(); rem && *rem <= maxSize) {
            data.reserve(static_cast<usize>(*rem));
        }
        std::array<std::byte, 64 * 1024> buf{};
        for (;;) {
            auto n = in.read(buf);
            if (!n) {
                return std::unexpected(n.error());
            }
            if (*n == 0) {
                return data;
            }
            if (*n > maxSize - data.size()) {
                return makeError(ErrorCode::LimitExceeded, "data exceeds the memory limit", "maxMemoryUsage");
            }
            data.insert(data.end(), buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(*n));
        }
    });
}

} // namespace archivoryta
