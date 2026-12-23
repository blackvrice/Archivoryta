#pragma once
// 명시적 오류 처리. 공개 함수는 예외를 던지지 않고 Result<T> 를 돌려준다.
//
//   auto reader = archivoryta::ArchiveReader::open("assets.zip");
//   if (!reader) { std::println("{}", reader.error().describe()); return 1; }
//
// - ErrorCode 값은 C ABI (arct_status) 와 같은 숫자다 — 값을 바꾸거나 재사용하지 않고 끝에 추가만 한다.
// - 지원하지 않는 기능 · 형식은 성공처럼 처리하지 않고 UnsupportedFormat / UnsupportedFeature 를 돌려준다.
// - Axiontela 의 Result 체계와 잇는다: toAxiontelaError() · toAxiontelaResult().
// 스레드 안전: 값 타입.

#include <expected>
#include <string>
#include <string_view>
#include <type_traits>

#include <axiontela/base/Error.hpp>

#include <archivoryta/core/Types.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

enum class ErrorCode : u32 {
    Unknown = 1,
    InvalidArgument = 2,     // 잘못된 인자 · 옵션 (빈 경로, 범위 밖 수준 ...)
    InvalidState = 3,        // 객체가 그 동작을 할 수 없는 상태 (finish 뒤 add, 닫힌 스트림 ...)
    NotFound = 4,            // 엔트리 · 파일 없음
    AlreadyExists = 5,       // 덮어쓰기 정책 Reject 에서 대상이 이미 있다 · 같은 엔트리 이름을 두 번 추가
    IoError = 6,             // 파일 · 스트림 읽기 · 쓰기 실패
    PermissionDenied = 7,    // 운영체제가 접근을 거부
    UnsupportedFormat = 8,   // 알 수 없는 · 이 빌드에 없는 아카이브 형식
    UnsupportedFeature = 9,  // 형식은 알지만 그 기능은 아직 지원하지 않는다 (암호화 엔트리, 다중 디스크 ZIP ...)
    CorruptedArchive = 10,   // 손상된 헤더 · 잘못된 오프셋 · 크기 불일치 · 구조 오류
    TruncatedArchive = 11,   // 데이터가 구조 중간에서 끝났다 (조기 EOF)
    ChecksumMismatch = 12,   // CRC32 · 헤더 체크섬 · 패키지 해시 불일치
    LimitExceeded = 13,      // ArchiveLimits 초과 (엔트리 수 · 크기 · 압축률 · 경로 길이 · 깊이 · 메모리)
    UnsafePath = 14,         // 경로 이탈 (Zip Slip) · 절대 경로 · 예약 이름 · 링크 이탈 · 추출 대상 밖
    DuplicateEntry = 15,     // 같은 (또는 대소문자만 다른) 경로의 엔트리
    EncodingError = 16,      // 파일 이름 인코딩 오류 (잘못된 UTF-8 등)
    OutOfMemory = 17,        // 메모리 할당 실패
    Cancelled = 18,          // 취소 요청 (CancellationToken · 진행률 콜백)
    CompressionError = 19,   // 압축 · 해제 백엔드 (Compressoryta) 오류
    BufferTooSmall = 20,     // 사용자 출력 버퍼가 작다
    InternalError = 21,      // 라이브러리 내부 오류 (버그)
};
inline constexpr ErrorCode kLastErrorCode = ErrorCode::InternalError;

[[nodiscard]] ARCHIVORYTA_API std::string_view errorCodeName(ErrorCode code) noexcept;
// 가장 가까운 Axiontela 범주
[[nodiscard]] ARCHIVORYTA_API axiontela::ErrorCode toAxiontelaCode(ErrorCode code) noexcept;

struct Error {
    ErrorCode code = ErrorCode::Unknown;
    std::string message; // 사람이 읽는 원인 (영어)
    std::string context; // 대상: 엔트리 경로 · 파일 경로 등. 없으면 빈 문자열
    i32 systemCode = 0;  // 운영체제 오류 번호 (errno · GetLastError). 없으면 0

    // "CorruptedArchive: <message> [<context>]"
    [[nodiscard]] ARCHIVORYTA_API std::string describe() const;
    [[nodiscard]] ARCHIVORYTA_API axiontela::Error toAxiontelaError() const;
};

template <class T>
using Result = std::expected<T, Error>;
using Status = Result<void>;

[[nodiscard]] inline std::unexpected<Error> makeError(ErrorCode code, std::string message, std::string context = {},
                                                      i32 systemCode = 0) {
    return std::unexpected<Error>(Error{code, std::move(message), std::move(context), systemCode});
}

// Axiontela 오류를 옮긴다 (NotFound · AlreadyExists · PermissionDenied · IoError · Cancelled · OutOfMemory 는 같은 뜻으로)
[[nodiscard]] ARCHIVORYTA_API Error fromAxiontelaError(const axiontela::Error& error);

template <class T>
[[nodiscard]] axiontela::Result<T> toAxiontelaResult(Result<T>&& r) {
    if (r) {
        if constexpr (std::is_void_v<T>) {
            return {};
        } else {
            return std::move(*r);
        }
    }
    return std::unexpected<axiontela::Error>(r.error().toAxiontelaError());
}

} // namespace archivoryta
