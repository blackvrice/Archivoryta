#pragma once
// ZIP 구조 상수 (APPNOTE.TXT 6.3.x)

#include <archivoryta/core/Types.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail::zip {

inline constexpr u32 kLocalSig = 0x04034b50;
inline constexpr u32 kCentralSig = 0x02014b50;
inline constexpr u32 kEocdSig = 0x06054b50;
inline constexpr u32 kZip64EocdSig = 0x06064b50;
inline constexpr u32 kZip64LocatorSig = 0x07064b50;
inline constexpr u32 kDescriptorSig = 0x08074b50;

inline constexpr usize kLocalSize = 30;
inline constexpr usize kCentralSize = 46;
inline constexpr usize kEocdSize = 22;
inline constexpr usize kZip64EocdSize = 56;
inline constexpr usize kZip64LocatorSize = 20;
inline constexpr usize kMaxComment = 0xFFFF;

inline constexpr u16 kFlagEncrypted = 0x0001;
inline constexpr u16 kFlagDescriptor = 0x0008;
inline constexpr u16 kFlagStrongEncryption = 0x0040;
inline constexpr u16 kFlagUtf8 = 0x0800;

inline constexpr u16 kMethodStored = 0;
inline constexpr u16 kMethodDeflated = 8;

inline constexpr u16 kExtraZip64 = 0x0001;
inline constexpr u16 kExtraTimestamp = 0x5455; // Info-ZIP extended timestamp
inline constexpr u16 kExtraUnicodePath = 0x7075;

inline constexpr u32 kMax32 = 0xFFFFFFFFu;
inline constexpr u16 kMax16 = 0xFFFFu;

inline constexpr u16 kHostUnix = 3;
inline constexpr u32 kUnixTypeMask = 0170000;
inline constexpr u32 kUnixDir = 0040000;
inline constexpr u32 kUnixFile = 0100000;
inline constexpr u32 kUnixLink = 0120000;

} // namespace archivoryta::detail::zip
