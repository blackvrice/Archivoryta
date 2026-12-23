#pragma once
// ArchiveLimits — 외부에서 받은 아카이브는 신뢰하지 않는다. docs/Security.md
//
// 헤더에 적힌 크기 · 개수는 검증 없이 할당 · 반복에 쓰지 않는다. 실제로 해제한 바이트 수로도 다시 검사한다.
// 제한을 넘으면 ErrorCode::LimitExceeded (context 에 제한 이름).

#include <archivoryta/core/Types.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

struct ArchiveLimits {
    u64 maxEntryCount = 1'000'000;             // 아카이브의 엔트리 수
    u64 maxEntrySize = 16 * kGiB;              // 엔트리 하나의 원본 (해제) 크기
    u64 maxTotalSize = 64 * kGiB;              // 추출 · 검증 · 순차 읽기에서 해제한 원본 합계
    // 엔트리별 해제 크기 / 압축 크기 상한 (zip bomb). 0 = 끔. 원본이 1 MiB 이하인 엔트리는 검사하지 않는다 (정상 고압축 오탐 방지)
    double maxCompressionRatio = 1000.0;
    u64 maxPathLength = 4096;                  // 정규화한 엔트리 경로 바이트 수 (UTF-8)
    u64 maxPathDepth = 128;                    // 경로 구성 요소 수
    u64 maxMetadataSize = 64 * kMiB;           // ZIP 중앙 디렉터리 · 주석 · extra · TAR 확장 헤더 (pax · GNU longname) 합계/개별
    u64 maxNestingDepth = 4;                   // openNested 로 연 중첩 아카이브 깊이 (0 = 중첩 금지)
    u64 maxMemoryUsage = 1 * kGiB;             // 메모리로 읽기 (readEntry) · 메모리 아카이브 · 색인의 상한

    [[nodiscard]] static ArchiveLimits defaults() noexcept { return {}; }
    // 모든 제한을 끈다 (신뢰하는 데이터에만)
    [[nodiscard]] static ArchiveLimits unlimited() noexcept {
        ArchiveLimits l;
        l.maxEntryCount = kUnlimited;
        l.maxEntrySize = kUnlimited;
        l.maxTotalSize = kUnlimited;
        l.maxCompressionRatio = 0.0;
        l.maxPathLength = kUnlimited;
        l.maxPathDepth = kUnlimited;
        l.maxMetadataSize = kUnlimited;
        l.maxNestingDepth = kUnlimited;
        l.maxMemoryUsage = kUnlimited;
        return l;
    }
};

} // namespace archivoryta
