#pragma once
// 기본 정수 · 바이트 타입. 크기 · 오프셋은 모두 64 비트 (u64) 다 — 4 GiB 를 넘는 아카이브 · 엔트리를 표현한다.

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

#include <archivoryta/core/Export.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i32 = std::int32_t;
using i64 = std::int64_t;
using usize = std::size_t;

using ByteSpan = std::span<std::byte>;
using ConstByteSpan = std::span<const std::byte>;

inline constexpr u64 kKiB = 1024;
inline constexpr u64 kMiB = 1024 * kKiB;
inline constexpr u64 kGiB = 1024 * kMiB;
inline constexpr u64 kUnlimited = std::numeric_limits<u64>::max();

} // namespace archivoryta
