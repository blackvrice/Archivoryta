#pragma once
// 아카이브 형식 · 엔트리 압축 방식 · 형식 정보 · 자동 감지 (ArchiveFormatRegistry).
//
// 형식 (컨테이너) 과 압축 (Compressoryta 백엔드) 을 구분한다:
//   Zip      — 엔트리마다 압축 방식 (Store · Deflate). 중앙 디렉터리 → 임의 접근
//   Tar      — USTAR (읽기: pax · GNU longname 확장 헤더 일부). 압축 없음 → 탐색 가능한 소스면 임의 접근
//   TarGzip · TarZstd · TarLz4 — 아카이브 전체를 gzip · Zstandard · LZ4 Frame 으로 감싼 TAR → 순차 접근
// 형식 ID 값은 C ABI (arct_format) 와 같다 — 바꾸거나 재사용하지 않는다.

#include <optional>
#include <span>
#include <string_view>

#include <archivoryta/core/Error.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

enum class ArchiveFormat : u32 {
    Unknown = 0,
    Zip = 1,
    Tar = 2,
    TarGzip = 3,
    TarZstd = 4,
    TarLz4 = 5,
};

// 엔트리 데이터 압축 방식 (ZIP 엔트리) 또는 TAR 를 감싼 압축 (TarGzip ...). ID 는 C ABI (arct_compression) 와 같다.
enum class ArchiveCompression : u32 {
    None = 0,    // ZIP method 0 (Stored)
    Deflate = 1, // ZIP method 8 (Raw DEFLATE, RFC 1951)
    Gzip = 2,    // TAR.GZ 외곽 (RFC 1952)
    Zstd = 3,    // TAR.ZST 외곽 (RFC 8878)
    Lz4 = 4,     // TAR.LZ4 외곽 (LZ4 Frame)
};

struct ArchiveFormatCapabilities {
    bool read = false;
    bool write = false;
    bool randomAccess = false;     // 엔트리를 처음부터 다시 읽지 않고 바로 열 수 있다 (ZIP · 탐색 가능한 Tar)
    bool sequentialStream = false; // 탐색 불가능한 스트림에서 순차로 읽을 수 있다 (ArchiveStreamReader)
    bool streamingWrite = false;   // 탐색 불가능한 출력에 쓸 수 있다
    bool perEntryCompression = false;
    bool directories = false;
    bool symlinks = false;         // 형식이 링크를 표현한다 (추출은 LinkPolicy 로 제한)
    bool permissions = false;
    bool modificationTime = false;
    bool utf8Names = false;
    bool zip64 = false;            // 4 GiB 초과 · 65535 초과 엔트리 (docs/ArchiveFormats.md 의 검증 상태 참고)
};

struct ArchiveFormatInfo {
    ArchiveFormat format = ArchiveFormat::Unknown;
    std::string_view name;          // "zip" "tar" "tar.gz" "tar.zst" "tar.lz4"
    std::string_view displayName;
    std::string_view extensions;    // 공백으로 구분: ".tar.gz .tgz"
    ArchiveCompression outerCompression = ArchiveCompression::None;
    ArchiveFormatCapabilities capabilities;
};

// 형식 레지스트리 — 이 빌드가 아는 형식과 그 기능. 수명: 프로그램 전체. 스레드 안전 (읽기 전용).
// 사용자 정의 형식 등록은 0.2.0 이후 [Planned] — 0.1.0 은 조회만 제공한다.
class ARCHIVORYTA_API ArchiveFormatRegistry {
public:
    [[nodiscard]] static std::span<const ArchiveFormatInfo> formats() noexcept;
    [[nodiscard]] static Result<ArchiveFormatInfo> info(ArchiveFormat format);
    [[nodiscard]] static bool isSupported(ArchiveFormat format) noexcept;
    // "zip" "tar" "tar.gz" "tgz" "tar.zst" "tzst" "tar.lz4" (대소문자 무시)
    [[nodiscard]] static std::optional<ArchiveFormat> fromName(std::string_view name) noexcept;
    // 파일 이름 확장자로 추측 (쓰기 대상 형식을 정할 때만 — 읽기 감지는 detect 를 쓴다)
    [[nodiscard]] static std::optional<ArchiveFormat> fromExtension(std::string_view fileName) noexcept;
};

[[nodiscard]] ARCHIVORYTA_API std::string_view formatName(ArchiveFormat format) noexcept;
[[nodiscard]] ARCHIVORYTA_API std::string_view compressionName(ArchiveCompression compression) noexcept;
[[nodiscard]] ARCHIVORYTA_API std::optional<ArchiveCompression> compressionFromName(std::string_view name) noexcept;

struct FormatDetection {
    ArchiveFormat format = ArchiveFormat::Unknown;
    // 근거: "zip local header signature" "ustar magic + header checksum" ...
    std::string_view evidence;
};

// 데이터 앞부분 (최소 512 바이트 권장 — 압축 TAR 는 앞부분을 해제해 TAR 헤더까지 확인) 으로 형식을 감지한다.
// 확장자를 보지 않는다. 시그니처 + 구조 검증 (TAR 헤더 체크섬, ZIP 헤더 필드) 이 모두 맞아야 한다.
// 알아볼 수 없으면 format == Unknown (오류가 아니다).
[[nodiscard]] ARCHIVORYTA_API FormatDetection detectFormat(ConstByteSpan head) noexcept;

} // namespace archivoryta
