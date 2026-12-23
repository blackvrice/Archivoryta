#include <archivoryta/path/ArchivePath.hpp>

#include <array>
#include <cctype>

#include <axiontela/text/Utf8.hpp>

#include "core/Internal.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

namespace {

char asciiLower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool equalsIgnoreCase(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (usize i = 0; i < a.size(); ++i) {
        if (asciiLower(a[i]) != asciiLower(b[i])) {
            return false;
        }
    }
    return true;
}

} // namespace

// 엄격한 UTF-8 검사 — Axiontela utf8::decodeNext 가 U+FFFD 로 바꾸는 경우를 오류로 본다
bool detail::isValidUtf8(std::string_view s) noexcept {
    usize pos = 0;
    while (pos < s.size()) {
        const auto b0 = static_cast<unsigned char>(s[pos]);
        if (b0 < 0x80) {
            ++pos;
            continue;
        }
        const usize before = pos;
        const char32_t cp = axiontela::utf8::decodeNext(s, pos);
        if (cp == axiontela::utf8::kReplacement) {
            // 진짜 U+FFFD (EF BF BD) 는 허용
            if (pos - before == 3 && static_cast<unsigned char>(s[before]) == 0xEF &&
                static_cast<unsigned char>(s[before + 1]) == 0xBF && static_cast<unsigned char>(s[before + 2]) == 0xBD) {
                continue;
            }
            return false;
        }
    }
    return true;
}

namespace {
using detail::isValidUtf8;
} // namespace

bool ArchivePath::isWindowsReservedName(std::string_view component) noexcept {
    // 확장자 · 끝 공백 · 점을 떼고 비교한다 ("con.txt" "NUL " 도 예약)
    std::string_view base = component.substr(0, component.find('.'));
    while (!base.empty() && (base.back() == ' ')) {
        base.remove_suffix(1);
    }
    static constexpr std::array<std::string_view, 6> kFixed = {"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"};
    for (auto r : kFixed) {
        if (equalsIgnoreCase(base, r)) {
            return true;
        }
    }
    if (base.size() == 4 && (equalsIgnoreCase(base.substr(0, 3), "COM") || equalsIgnoreCase(base.substr(0, 3), "LPT"))) {
        const char d = base[3];
        if (d >= '0' && d <= '9') {
            return true; // COM0 · LPT0 도 일부 Windows 에서 예약
        }
    }
    // 위첨자 숫자 COM¹ ² ³ (UTF-8 C2 B9 · C2 B2 · C2 B3)
    if (base.size() == 5 && (equalsIgnoreCase(base.substr(0, 3), "COM") || equalsIgnoreCase(base.substr(0, 3), "LPT")) &&
        static_cast<unsigned char>(base[3]) == 0xC2) {
        const auto d = static_cast<unsigned char>(base[4]);
        if (d == 0xB9 || d == 0xB2 || d == 0xB3) {
            return true;
        }
    }
    return false;
}

Result<std::string> ArchivePath::normalize(std::string_view raw, const PathPolicy& policy) {
    if (raw.empty()) {
        return makeError(ErrorCode::InvalidArgument, "empty path");
    }
    if (raw.size() > policy.maxPathLength && policy.maxPathLength != kUnlimited) {
        // 정규화하면 짧아질 수 있지만 원본이 터무니없이 길면 일찍 거부한다 (상한의 4 배)
        if (raw.size() / 4 > policy.maxPathLength) {
            return makeError(ErrorCode::LimitExceeded, "path too long", "maxPathLength");
        }
    }
    if (!isValidUtf8(raw)) {
        return makeError(ErrorCode::EncodingError, "path is not valid UTF-8");
    }
    for (const char c : raw) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7F) {
            return makeError(ErrorCode::UnsafePath, "path contains a control character");
        }
    }

    std::string s(raw);
    if (policy.backslashIsSeparator) {
        for (char& c : s) {
            if (c == '\\') {
                c = '/';
            }
        }
    }
    // 절대 경로: "/x" "//server" , "C:" 드라이브 (상대 드라이브 경로 "C:x" 포함)
    if (!s.empty() && s.front() == '/') {
        return makeError(ErrorCode::UnsafePath, "absolute path");
    }
    if (!policy.backslashIsSeparator && !s.empty() && s.front() == '\\') {
        return makeError(ErrorCode::UnsafePath, "absolute path");
    }
    if (s.size() >= 2 && s[1] == ':' && std::isalpha(static_cast<unsigned char>(s[0]))) {
        return makeError(ErrorCode::UnsafePath, "drive-qualified path");
    }

    std::string out;
    out.reserve(s.size());
    u64 depth = 0;
    usize start = 0;
    while (start <= s.size()) {
        usize end = s.find('/', start);
        if (end == std::string::npos) {
            end = s.size();
        }
        const std::string_view comp(s.data() + start, end - start);
        start = end + 1;
        if (comp.empty() || comp == ".") {
            continue;
        }
        if (comp == "..") {
            return makeError(ErrorCode::UnsafePath, "path contains '..'");
        }
        if (policy.portableNames) {
            for (const char c : comp) {
                if (c == '<' || c == '>' || c == ':' || c == '"' || c == '|' || c == '?' || c == '*' ||
                    (!policy.backslashIsSeparator && c == '\\')) {
                    return makeError(ErrorCode::UnsafePath, "path contains a character that is not portable");
                }
            }
            if (comp.back() == '.' || comp.back() == ' ') {
                return makeError(ErrorCode::UnsafePath, "path component ends with '.' or ' '");
            }
            if (isWindowsReservedName(comp)) {
                return makeError(ErrorCode::UnsafePath, "path component is a reserved device name");
            }
        } else if (comp.find(':') != std::string_view::npos && comp.size() >= 2 && comp[1] == ':') {
            return makeError(ErrorCode::UnsafePath, "drive-qualified path component");
        }
        ++depth;
        if (depth > policy.maxPathDepth) {
            return makeError(ErrorCode::LimitExceeded, "path too deep", "maxPathDepth");
        }
        if (!out.empty()) {
            out.push_back('/');
        }
        out.append(comp);
    }
    if (out.empty()) {
        return makeError(ErrorCode::UnsafePath, "path refers to the archive root");
    }
    if (out.size() > policy.maxPathLength) {
        return makeError(ErrorCode::LimitExceeded, "path too long", "maxPathLength");
    }
    return out;
}

bool ArchivePath::isNormalized(std::string_view path, const PathPolicy& policy) noexcept {
    try {
        auto n = normalize(path, policy);
        return n && *n == path;
    } catch (...) {
        return false;
    }
}

std::vector<std::string_view> ArchivePath::split(std::string_view path) {
    std::vector<std::string_view> parts;
    usize start = 0;
    while (start < path.size()) {
        usize end = path.find('/', start);
        if (end == std::string_view::npos) {
            end = path.size();
        }
        if (end > start) {
            parts.push_back(path.substr(start, end - start));
        }
        start = end + 1;
    }
    return parts;
}

std::string_view ArchivePath::parent(std::string_view path) noexcept {
    const usize slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string_view{} : path.substr(0, slash);
}

std::string_view ArchivePath::fileName(std::string_view path) noexcept {
    const usize slash = path.rfind('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

std::string ArchivePath::join(std::string_view a, std::string_view b) {
    if (a.empty()) {
        return std::string(b);
    }
    if (b.empty()) {
        return std::string(a);
    }
    std::string s(a);
    s.push_back('/');
    s.append(b);
    return s;
}

std::string ArchivePath::foldCase(std::string_view path) {
    std::string s(path);
    for (char& c : s) {
        c = asciiLower(c);
    }
    return s;
}

bool ArchivePath::isWithin(std::string_view path, std::string_view dir, bool recursive) noexcept {
    if (dir.empty()) {
        return recursive || path.find('/') == std::string_view::npos;
    }
    if (path.size() <= dir.size() + 1 || path.substr(0, dir.size()) != dir || path[dir.size()] != '/') {
        return false;
    }
    if (recursive) {
        return true;
    }
    return path.find('/', dir.size() + 1) == std::string_view::npos;
}

// ---- glob ------------------------------------------------------------------------

namespace {

// [..] 집합 한 글자 비교. p 는 '[' 다음. 성공하면 p 를 ']' 다음으로
bool matchClass(std::string_view pat, usize& p, char c, bool& ok) noexcept {
    usize i = p;
    bool negate = false;
    if (i < pat.size() && (pat[i] == '!' || pat[i] == '^')) {
        negate = true;
        ++i;
    }
    bool matched = false;
    bool first = true;
    while (i < pat.size() && (first || pat[i] != ']')) {
        first = false;
        char lo = pat[i];
        if (i + 2 < pat.size() && pat[i + 1] == '-' && pat[i + 2] != ']') {
            const char hi = pat[i + 2];
            if (c >= lo && c <= hi) {
                matched = true;
            }
            i += 3;
        } else {
            if (c == lo) {
                matched = true;
            }
            ++i;
        }
    }
    if (i >= pat.size()) {
        return false; // 닫히지 않은 '[' — 패턴 오류: 불일치
    }
    p = i + 1;
    ok = matched != negate;
    return true;
}

bool globImpl(std::string_view pat, std::string_view str) noexcept {
    usize p = 0, s = 0;
    usize starP = std::string_view::npos, starS = 0;
    bool starCrossesSlash = false;
    while (s < str.size()) {
        if (p < pat.size()) {
            const char pc = pat[p];
            if (pc == '*') {
                const bool dbl = p + 1 < pat.size() && pat[p + 1] == '*';
                p += dbl ? 2 : 1;
                // "**/" 는 0 개 이상의 폴더
                if (dbl && p < pat.size() && pat[p] == '/') {
                    // 시도: 폴더 0 개 (패턴에서 '/' 를 건너뛴 경우)
                    if (globImpl(pat.substr(p + 1), str.substr(s))) {
                        return true;
                    }
                }
                starP = p;
                starS = s;
                starCrossesSlash = dbl;
                continue;
            }
            if (pc == '?' && str[s] != '/') {
                ++p;
                ++s;
                continue;
            }
            if (pc == '[' && str[s] != '/') {
                usize q = p + 1;
                bool ok = false;
                if (matchClass(pat, q, str[s], ok) && ok) {
                    p = q;
                    ++s;
                    continue;
                }
            } else if (pc != '?' && pc != '[' && pc == str[s]) {
                ++p;
                ++s;
                continue;
            }
        }
        // 되돌아가기
        if (starP != std::string_view::npos && (starCrossesSlash || str[starS] != '/')) {
            ++starS;
            s = starS;
            p = starP;
            continue;
        }
        return false;
    }
    while (p < pat.size() && pat[p] == '*') {
        ++p;
    }
    return p == pat.size();
}

} // namespace

bool globMatch(std::string_view pattern, std::string_view path) noexcept {
    if (pattern.find('/') == std::string_view::npos) {
        return globImpl(pattern, ArchivePath::fileName(path));
    }
    return globImpl(pattern, path);
}

} // namespace archivoryta
