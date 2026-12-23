#pragma once
// 실행 중인 라이브러리의 버전 · 의존 SDK 버전 (헤더의 ARCHIVORYTA_VERSION_* 와 다를 수 있다 — 공유 라이브러리).

#include <string_view>

#include <archivoryta/core/Types.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

struct VersionInfo {
    u32 major = 0;
    u32 minor = 0;
    u32 patch = 0;
    std::string_view version;      // "0.1.0"
    std::string_view gitCommit;
    u32 cAbiVersion = 0;
    std::string_view axiontelaVersion;     // 빌드에 쓴 Axiontela
    std::string_view compressorytaVersion; // 실행 중인 Compressoryta
    std::string_view serivexaVersion;      // Package 기능이 없으면 빈 문자열
    bool packageSupport = false;
};

[[nodiscard]] ARCHIVORYTA_API VersionInfo versionInfo() noexcept;

} // namespace archivoryta
