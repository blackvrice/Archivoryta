#include <archivoryta/stream/Stream.hpp>

#include <algorithm>
#include <cstring>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

namespace {
Result<usize> readFromSpan(ConstByteSpan data, u64 offset, ByteSpan out) {
    if (offset >= data.size() || out.empty()) {
        return usize{0};
    }
    const usize n = static_cast<usize>(std::min<u64>(out.size(), data.size() - offset));
    std::memcpy(out.data(), data.data() + offset, n);
    return n;
}
} // namespace

Result<usize> MemoryInput::read(ByteSpan out) {
    auto n = readFromSpan(data_, pos_, out);
    if (n) {
        pos_ += *n;
    }
    return n;
}

Result<usize> MemoryInput::readAt(u64 offset, ByteSpan out) {
    return readFromSpan(data_, offset, out);
}

Result<usize> OwnedMemoryInput::readAt(u64 offset, ByteSpan out) {
    return readFromSpan(data_, offset, out);
}

Status MemoryOutput::write(ConstByteSpan data) {
    if (data.size() > maxSize_ - data_.size()) {
        return makeError(ErrorCode::LimitExceeded, "memory output exceeds its maximum size", "maxSize");
    }
    try {
        data_.insert(data_.end(), data.begin(), data.end());
    } catch (const std::bad_alloc&) {
        return makeError(ErrorCode::OutOfMemory, "memory output allocation failed");
    }
    return {};
}

Status MemoryOutput::writeAt(u64 offset, ConstByteSpan data) {
    if (offset > data_.size() || data.size() > data_.size() - offset) {
        return makeError(ErrorCode::InvalidArgument, "writeAt outside the written range");
    }
    if (!data.empty()) {
        std::memcpy(data_.data() + offset, data.data(), data.size());
    }
    return {};
}

} // namespace archivoryta
