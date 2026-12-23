#pragma once
// ArchivePath — 아카이브 안의 경로 정규화 · 검증. docs/Security.md
//
// 정규형: UTF-8, 구분자 '/', 앞뒤 '/' 없음, "." · 빈 구성 요소 없음, ".." 없음. 디렉터리 엔트리도 끝 '/' 없이 저장한다
// (ArchiveEntryInfo::type 으로 구분). 비교 · 검색은 정규형 바이트 비교 (대소문자 구분).
//
// normalize 가 거부하는 것 (ErrorCode::UnsafePath — 모든 플랫폼에서 같은 결과):
//   절대 경로 ("/x", "\\x", "C:..." , "C:\\x", "\\\\server\\share", "//x"), ".." 구성 요소 (Zip Slip / Path Traversal),
//   NUL 등 제어 문자 (0x00-0x1F, 0x7F), 잘못된 UTF-8 (EncodingError), 길이 · 깊이 제한 초과 (LimitExceeded)
// 추가로 portable 검사 (PathPolicy::portableNames, 기본 켬 — 추출 대상이 Windows 가 아니어도 같은 규칙):
//   Windows 예약 이름 (CON PRN AUX NUL COM1-9 LPT1-9 CONIN$ CONOUT$, 확장자가 붙어도), Windows 금지 문자 < > : " | ? *,
//   끝이 '.' 또는 ' ' 인 구성 요소 (Windows 가 조용히 잘라 다른 파일과 충돌한다)
// '\\' 는 구분자로 바꾼다 (Windows 도구가 만든 ZIP 호환). 그 결과도 위 검사를 받는다.

#include <string>
#include <string_view>
#include <vector>

#include <archivoryta/core/Error.hpp>
#include <archivoryta/core/Limits.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

struct PathPolicy {
    bool portableNames = true;          // Windows 예약 이름 · 금지 문자 · 끝 '.'/' ' 거부
    bool backslashIsSeparator = true;   // '\\' → '/'
    u64 maxPathLength = 4096;
    u64 maxPathDepth = 128;

    [[nodiscard]] static PathPolicy fromLimits(const ArchiveLimits& limits) noexcept {
        PathPolicy p;
        p.maxPathLength = limits.maxPathLength;
        p.maxPathDepth = limits.maxPathDepth;
        return p;
    }
};

class ARCHIVORYTA_API ArchivePath {
public:
    // 원본 경로 → 정규형. 빈 결과 (예: "./" 나 "/") 는 InvalidArgument 가 아닌 UnsafePath (루트 자체를 가리킨다)
    [[nodiscard]] static Result<std::string> normalize(std::string_view raw, const PathPolicy& policy = {});
    // 이미 정규형인가 (normalize(p) == p)
    [[nodiscard]] static bool isNormalized(std::string_view path, const PathPolicy& policy = {}) noexcept;
    // "a/b/c" → {"a","b","c"} (정규형 입력)
    [[nodiscard]] static std::vector<std::string_view> split(std::string_view path);
    // "a/b/c" → "a/b", "a" → ""
    [[nodiscard]] static std::string_view parent(std::string_view path) noexcept;
    // "a/b/c.txt" → "c.txt"
    [[nodiscard]] static std::string_view fileName(std::string_view path) noexcept;
    // 두 정규형 경로를 잇는다 ("a", "b/c" → "a/b/c"; 빈 쪽은 무시)
    [[nodiscard]] static std::string join(std::string_view a, std::string_view b);
    // 대소문자 충돌 검사용 키 (ASCII 소문자화 + 유니코드는 그대로 — 0.2.0 에서 유니코드 대소문자 · NFC/NFD 정규화 [Planned])
    [[nodiscard]] static std::string foldCase(std::string_view path);
    // dir (정규형, "" = 루트) 바로 아래 · 아래 전체에 path 가 있는가
    [[nodiscard]] static bool isWithin(std::string_view path, std::string_view dir, bool recursive) noexcept;
    // Windows 예약 이름인가 (구성 요소 하나, 대소문자 무시, 확장자 무시: "con.txt" 도 예약)
    [[nodiscard]] static bool isWindowsReservedName(std::string_view component) noexcept;
};

// glob 일치 — '*' (구분자 '/' 를 넘지 않는 임의 문자열), '**' (구분자 포함 임의 문자열), '?' (한 글자, '/' 제외),
// '[abc]' '[a-z]' '[!a]' 문자 집합. 패턴에 '/' 가 없으면 파일 이름 (마지막 구성 요소) 에 맞춘다 ("*.png" → 모든 폴더의 png).
[[nodiscard]] ARCHIVORYTA_API bool globMatch(std::string_view pattern, std::string_view path) noexcept;

} // namespace archivoryta
