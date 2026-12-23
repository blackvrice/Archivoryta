#pragma once
// ArchiveEntryInfo — 엔트리 메타데이터 (형식에 관계없는 공통 표현).

#include <optional>
#include <string>

#include <archivoryta/format/ArchiveFormat.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

// ID 는 C ABI (arct_entry_type) 와 같다
enum class EntryType : u32 {
    File = 0,
    Directory = 1,
    Symlink = 2,
    Hardlink = 3,
    Other = 4, // 장치 · FIFO 등 — 추출하지 않는다 (건너뛴다)
};

[[nodiscard]] ARCHIVORYTA_API std::string_view entryTypeName(EntryType type) noexcept;

struct ArchiveEntryInfo {
    u64 index = 0;                // 아카이브 안 순서 (0 부터)
    std::string path;             // 정규형 경로 (ArchivePath) — 디렉터리도 끝 '/' 없이
    std::string rawPath;          // 형식에 기록된 원래 이름 (UTF-8 로 바꾼 것 — CP437 등). 진단용
    EntryType type = EntryType::File;
    u64 uncompressedSize = 0;     // 원본 크기 (헤더 값 — 읽을 때 실제 크기로 다시 검증한다)
    u64 compressedSize = 0;       // 저장된 크기 (ZIP: 엔트리 압축 크기, TAR: 원본과 같음)
    ArchiveCompression compression = ArchiveCompression::None; // ZIP 엔트리 방식. TAR 는 None (외곽은 아카이브 전체)
    std::optional<u32> crc32;     // ZIP CRC-32 (TAR 는 없음)
    std::optional<i64> modifiedTime; // Unix 초 (UTC). ZIP DOS 시각은 지역 시각이 아니라 UTC 로 해석한다 (docs/Metadata.md)
    std::optional<u32> permissions;  // POSIX 모드 하위 12 비트 (rwx + setuid/setgid/sticky)
    std::string linkTarget;       // Symlink · Hardlink 의 대상 (검증하지 않은 원본 — 추출 시 검사)
    u32 uid = 0;
    u32 gid = 0;
    std::string userName;         // TAR uname
    std::string groupName;        // TAR gname
    std::string comment;          // ZIP 엔트리 주석
    bool encrypted = false;       // ZIP 암호화 비트 — 읽기는 UnsupportedFeature
    bool hasDataDescriptor = false;
    bool utf8Flag = false;        // ZIP 범용 비트 11
    bool zip64 = false;           // ZIP64 extra 를 썼다
    u32 formatMethod = 0;         // 형식에 기록된 방식 번호 (ZIP compression method: 0 Stored, 8 Deflated, 12 bzip2 ...)
    // false: 이 빌드가 데이터를 읽을 수 없는 엔트리 (알 수 없는 ZIP 방식 · 암호화) — 읽기 · 추출은 UnsupportedFeature
    bool supported = true;

    [[nodiscard]] bool isFile() const noexcept { return type == EntryType::File; }
    [[nodiscard]] bool isDirectory() const noexcept { return type == EntryType::Directory; }
    [[nodiscard]] bool isLink() const noexcept { return type == EntryType::Symlink || type == EntryType::Hardlink; }
};

// 아카이브 전체 메타데이터 · 통계
struct ArchiveMetadata {
    ArchiveFormat format = ArchiveFormat::Unknown;
    u64 archiveSize = 0;          // 아카이브 바이트 수 (모르면 0 — 순차 스트림)
    u64 entryCount = 0;
    u64 fileCount = 0;
    u64 directoryCount = 0;
    u64 linkCount = 0;
    u64 totalUncompressedSize = 0;
    u64 totalCompressedSize = 0;
    std::string comment;          // ZIP 아카이브 주석
    bool zip64 = false;           // ZIP64 끝 레코드가 있다
    u64 prefixBytes = 0;          // ZIP 앞에 붙은 바이트 (자기 해제 실행 파일 등)

    [[nodiscard]] double compressionRatio() const noexcept {
        return totalCompressedSize == 0 ? 0.0
                                        : static_cast<double>(totalUncompressedSize) /
                                              static_cast<double>(totalCompressedSize);
    }
};

} // namespace archivoryta
