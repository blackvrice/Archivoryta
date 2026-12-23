#include <archivoryta/integrity/Integrity.hpp>

#include <array>

#include <axiontela/utility/Sha256.hpp>
#include <compressoryta/checksum/Checksum.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

namespace cmpr = compressoryta;

struct Crc32::State {
    cmpr::Checksum checksum;
};

namespace {
cmpr::ConstByteSpan toCmpr(ConstByteSpan s) noexcept {
    return {s.data(), s.size()};
}
} // namespace

u32 crc32(ConstByteSpan data) noexcept {
    auto v = cmpr::computeChecksum(cmpr::ChecksumType::Crc32, toCmpr(data));
    return v ? static_cast<u32>(*v) : 0u;
}

Crc32::Crc32() noexcept {
    auto c = cmpr::Checksum::create(cmpr::ChecksumType::Crc32);
    if (c) {
        state_.reset(new (std::nothrow) State{std::move(*c)});
    }
}
Crc32::Crc32(Crc32&&) noexcept = default;
Crc32& Crc32::operator=(Crc32&&) noexcept = default;
Crc32::~Crc32() = default;

void Crc32::update(ConstByteSpan data) noexcept {
    if (state_ && !data.empty()) {
        state_->checksum.update(toCmpr(data));
    }
}

u32 Crc32::value() const noexcept {
    return state_ ? static_cast<u32>(state_->checksum.value()) : 0u;
}

void Crc32::reset() noexcept {
    if (state_) {
        state_->checksum.reset();
    }
}

std::string sha256Hex(ConstByteSpan data) {
    return axiontela::toHex(axiontela::sha256(
        std::span<const axiontela::u8>(reinterpret_cast<const axiontela::u8*>(data.data()), data.size())));
}

Result<std::string> sha256Hex(InputStream& in, u64* bytesRead) {
    axiontela::Sha256 h;
    std::array<std::byte, 64 * 1024> buf{};
    u64 total = 0;
    for (;;) {
        auto n = in.read(buf);
        if (!n) {
            return std::unexpected(n.error());
        }
        if (*n == 0) {
            break;
        }
        h.update(std::span<const axiontela::u8>(reinterpret_cast<const axiontela::u8*>(buf.data()), *n));
        total += *n;
    }
    if (bytesRead) {
        *bytesRead = total;
    }
    return axiontela::toHex(h.finish());
}

} // namespace archivoryta
