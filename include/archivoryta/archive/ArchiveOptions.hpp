#pragma once
// 읽기 · 추출 · 쓰기 · 검증 옵션.

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <archivoryta/core/Cancellation.hpp>
#include <archivoryta/core/Limits.hpp>
#include <archivoryta/format/ArchiveFormat.hpp>
#include <archivoryta/path/ArchivePath.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

// 0.1.0 은 Read · Create 만 — Append · Modify (안전한 재작성) 는 0.2.0 [Planned]
enum class ArchiveOpenMode : u32 {
    Read = 0,
    Create = 1,
};

// 같은 경로 엔트리 (중복) 처리
enum class DuplicatePolicy : u32 {
    Reject = 0,    // 열기 실패 (DuplicateEntry) — 기본
    KeepLast = 1,  // 마지막 엔트리를 찾기 · 추출에 쓴다 (unzip 과 같은 의미), entries() 에는 모두 남는다
};

struct ArchiveOptions {
    ArchiveFormat format = ArchiveFormat::Unknown; // Unknown = 자동 감지 (시그니처 + 구조)
    ArchiveLimits limits = ArchiveLimits::defaults();
    PathPolicy pathPolicy;                         // maxPathLength · maxPathDepth 는 limits 값으로 덮어쓴다
    DuplicatePolicy duplicates = DuplicatePolicy::Reject;
    // 대소문자만 다른 경로 (A.txt / a.txt) 를 열 때 거부한다. 기본 끔 — 추출 시점에 ExtractOptions 로 검사한다
    bool rejectCaseCollisions = false;
    // 이름 오류 (정규화 실패) 엔트리: false (기본) 면 열기 실패, true 면 목록에는 남기되 path 가 비고 읽기 · 추출 거부
    bool tolerateUnsafeNames = false;
};

enum class OverwritePolicy : u32 {
    Reject = 0,  // 대상이 있으면 AlreadyExists — 기본
    Skip = 1,    // 있으면 건너뛴다 (요약에 skipped 로)
    Replace = 2, // 원자적으로 바꾼다 (임시 파일 → rename)
    Rename = 3,  // "name (1).ext" 처럼 새 이름으로
};

enum class LinkPolicy : u32 {
    Reject = 0,  // 링크 엔트리가 있으면 추출 실패 (UnsafePath) — 기본
    Skip = 1,    // 링크 엔트리를 건너뛴다
};

struct ExtractOptions {
    OverwritePolicy overwrite = OverwritePolicy::Reject;
    LinkPolicy links = LinkPolicy::Reject;
    bool restorePermissions = false;     // POSIX 실행 비트 등 (Windows 에서는 무시). setuid/setgid/sticky 는 항상 지운다
    bool restoreModifiedTime = true;
    bool rejectCaseCollisions = true;    // 대소문자만 다른 경로가 둘 이상이면 실패 (Windows · macOS 에서 덮어쓰기 공격)
    bool createDestination = true;       // 대상 폴더가 없으면 만든다
    bool verifyChecksums = true;         // CRC32 불일치 엔트리는 대상 경로에 남지 않는다
    std::vector<std::string> includePatterns; // 비어 있으면 전부 — globMatch 패턴 중 하나라도 맞는 엔트리만
    ProgressCallback progress;
    const CancellationToken* cancel = nullptr;
};

struct ExtractSummary {
    u64 filesWritten = 0;
    u64 directoriesCreated = 0;
    u64 entriesSkipped = 0;      // Skip 정책 · Other · 링크 Skip · 패턴 불일치
    u64 bytesWritten = 0;
    std::vector<std::string> renamed; // Rename 정책으로 바뀐 이름 ("원래 → 새 이름")
};

struct EntryOptions {
    std::optional<ArchiveCompression> compression; // ZIP: None · Deflate. 없으면 WriterOptions 값
    std::optional<int> level;                      // 없으면 WriterOptions 값
    std::optional<i64> modifiedTime;               // Unix 초. 없으면 원본 파일 시각 (deterministic 이면 고정값)
    std::optional<u32> permissions;                // POSIX 모드 하위 12 비트. 없으면 0644 / 0755
    std::string comment;                           // ZIP 엔트리 주석
    // 원본 크기를 미리 알면 지정 (스트림 추가). ZIP64 여부 결정 · 검증에 쓴다. 실제 크기가 다르면 InvalidArgument
    std::optional<u64> sizeHint;
};

struct WriterOptions {
    ArchiveCompression compression = ArchiveCompression::Deflate; // ZIP 엔트리 기본. TAR 계열은 무시 (형식이 정한다)
    std::optional<int> level;                                     // 없으면 Compressoryta 기본 수준
    // 결정론적 출력: 시각 → fixedTimestamp, 권한 → 0644/0755, uid/gid 0, 사용자 이름 없음, addDirectory 순서 정렬,
    // ZIP "version made by" · extra 필드 고정. 같은 입력 + 같은 호출 순서 → 같은 바이트.
    bool deterministic = false;
    i64 fixedTimestamp = 315532800; // 1980-01-01T00:00:00Z (ZIP DOS 시각의 최소값)
    std::string comment;            // ZIP 아카이브 주석
    // 이미 있는 대상 파일: false (기본) 면 AlreadyExists, true 면 finish 에서 원자적으로 바꾼다
    bool overwrite = false;
    // 추가할 원본 크기 상한 (실수로 거대한 파일을 넣는 것 방지). 기본 무제한
    u64 maxEntrySize = kUnlimited;
    // addDirectory 가 심볼릭 링크를 만나면: false (기본) 면 링크를 따라가지 않고 건너뛴다 (보고서에 skipped), true 면 링크 엔트리로 저장 (TAR · ZIP)
    bool storeSymlinks = false;
    ProgressCallback progress;
    const CancellationToken* cancel = nullptr;
};

struct ArchiveWriteSummary {
    u64 entryCount = 0;
    u64 totalUncompressedSize = 0;
    u64 archiveSize = 0;
    u64 skippedSymlinks = 0;
    bool zip64 = false;
};

struct VerifyOptions {
    bool checkData = true;    // 모든 엔트리를 해제해 CRC · 크기를 확인한다 (false 면 구조만)
    ProgressCallback progress;
    const CancellationToken* cancel = nullptr;
};

struct VerifyIssue {
    std::string entry;
    ErrorCode code = ErrorCode::Unknown;
    std::string message;
};

struct VerifyReport {
    u64 entriesChecked = 0;
    u64 bytesChecked = 0;
    std::vector<VerifyIssue> issues; // 비어 있으면 통과
    [[nodiscard]] bool ok() const noexcept { return issues.empty(); }
};

} // namespace archivoryta
