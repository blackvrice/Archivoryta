#pragma once
// Reader · Extract 내부 상태.

#include <filesystem>
#include <memory>
#include <unordered_map>
#include <unordered_set>

#include <archivoryta/archive/ArchiveReader.hpp>
#include <archivoryta/integrity/Integrity.hpp>

#include "format/Backend.hpp"
#include "security/SafeFileSystem.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

struct EntryStreamState {
    std::shared_ptr<const void> keepAlive;  // 소유자 (ReaderState) 수명 연장
    const ArchiveEntryInfo* entry = nullptr;
    std::unique_ptr<InputStream> owned;
    InputStream* data = nullptr;
    ArchiveLimits limits;
    Crc32 crc;
    u64 produced = 0;
    bool done = false;
    bool failed = false;
};

[[nodiscard]] std::unique_ptr<EntryReadStream> makeEntryStream(std::shared_ptr<const void> keepAlive,
                                                               const ArchiveEntryInfo& entry,
                                                               std::unique_ptr<InputStream> owned, InputStream* data,
                                                               const ArchiveLimits& limits);

struct ReaderState {
    ArchiveOptions options;
    ArchiveFormat format = ArchiveFormat::Unknown;
    std::shared_ptr<SharedSource> source;
    std::unique_ptr<ReaderBackend> backend;
    std::vector<ArchiveEntryInfo> entries;
    std::vector<EntryLocation> locations;
    std::unordered_map<std::string, usize> byPath;   // 정규형 경로 → 엔트리 (KeepLast 면 마지막)
    std::unordered_set<std::string> directories;     // 명시적 · 암시적 디렉터리 전체
    ArchiveMetadata metadata;
    u64 nesting = 0;
};

// 추출 엔진 — ArchiveReader · ArchiveStreamReader 가 공유한다
class Extractor {
public:
    [[nodiscard]] static Result<std::unique_ptr<Extractor>> create(const std::filesystem::path& destination,
                                                                   const ExtractOptions& options,
                                                                   const ArchiveOptions& archiveOptions);
    // 패턴 필터
    [[nodiscard]] bool selected(const ArchiveEntryInfo& entry) const;
    // 임의 접근 아카이브: 추출 전에 대소문자 충돌 · 선언된 총 크기 검사
    [[nodiscard]] Status precheck(const std::vector<const ArchiveEntryInfo*>& entries);
    // 엔트리 하나. data 는 검증 스트림 (파일에만).
    [[nodiscard]] Status extract(const ArchiveEntryInfo& entry, InputStream* data, const EntryLocation* location,
                                 u64 entriesTotal);
    [[nodiscard]] Status finish();
    [[nodiscard]] ExtractSummary takeSummary() { return std::move(summary_); }

private:
    Extractor() = default;
    [[nodiscard]] Status checkCancel(std::string_view entry);
    [[nodiscard]] Status extractFile(const ArchiveEntryInfo& entry, InputStream& data);

    std::unique_ptr<SafeRoot> root_;
    ExtractOptions options_;
    ArchiveOptions archiveOptions_;
    ExtractSummary summary_;
    u64 totalBytes_ = 0;
    u64 entriesDone_ = 0;
    u64 entriesTotal_ = 0;
    std::unordered_map<std::string, std::string> folded_;  // 대소문자 접은 경로 → 원래 경로
    std::unordered_set<std::string> writtenFiles_;          // 이 세션에서 쓴 파일
    std::vector<std::pair<std::string, i64>> directoryTimes_;
};

// 검사 결과를 보고서 문제로 볼 오류인가 (손상 · 제한 · 미지원) — IO · 취소 · 메모리는 작업 실패
[[nodiscard]] bool isIntegrityIssue(ErrorCode code) noexcept;

} // namespace archivoryta::detail
