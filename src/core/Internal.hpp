#pragma once
// 내부 공통 도우미 (공개 헤더 아님).

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <archivoryta/core/Error.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

// 경로 ↔ UTF-8 (Windows 는 wchar_t 경로 — 코드 페이지를 거치지 않는다)
[[nodiscard]] std::string pathToUtf8(const std::filesystem::path& path);
[[nodiscard]] std::filesystem::path utf8ToPath(std::string_view utf8);

// 엄격한 UTF-8 검사 (과잉 길이 · 서로게이트 · 범위 밖 · 잘린 바이트열 거부)
[[nodiscard]] bool isValidUtf8(std::string_view s) noexcept;

// 운영체제 오류 (GetLastError · errno) → Error. code 는 원인에 맞춰 NotFound · PermissionDenied · AlreadyExists · IoError
[[nodiscard]] Error lastSystemError(std::string message, std::string context = {});
[[nodiscard]] Error systemErrorFromCode(i32 systemCode, std::string message, std::string context = {});
[[nodiscard]] Error errorFromStd(const std::error_code& ec, std::string message, std::string context = {});

// 리틀 엔디언 읽기 · 쓰기
[[nodiscard]] inline u16 loadLe16(const std::byte* p) noexcept {
    return static_cast<u16>(static_cast<u16>(p[0]) | (static_cast<u16>(p[1]) << 8));
}
[[nodiscard]] inline u32 loadLe32(const std::byte* p) noexcept {
    return static_cast<u32>(p[0]) | (static_cast<u32>(p[1]) << 8) | (static_cast<u32>(p[2]) << 16) |
           (static_cast<u32>(p[3]) << 24);
}
[[nodiscard]] inline u64 loadLe64(const std::byte* p) noexcept {
    return static_cast<u64>(loadLe32(p)) | (static_cast<u64>(loadLe32(p + 4)) << 32);
}
inline void storeLe16(std::byte* p, u16 v) noexcept {
    p[0] = static_cast<std::byte>(v & 0xFF);
    p[1] = static_cast<std::byte>(v >> 8);
}
inline void storeLe32(std::byte* p, u32 v) noexcept {
    for (int i = 0; i < 4; ++i) {
        p[i] = static_cast<std::byte>((v >> (8 * i)) & 0xFF);
    }
}
inline void storeLe64(std::byte* p, u64 v) noexcept {
    for (int i = 0; i < 8; ++i) {
        p[i] = static_cast<std::byte>((v >> (8 * i)) & 0xFF);
    }
}

// 겹침 없는 덧셈 (넘치면 false)
[[nodiscard]] inline bool addOverflows(u64 a, u64 b, u64& out) noexcept {
    out = a + b;
    return out < a;
}
[[nodiscard]] inline bool addOverflows(u64 a, u64 b) noexcept {
    return a + b < a;
}

[[nodiscard]] inline ConstByteSpan asBytes(std::string_view s) noexcept {
    return {reinterpret_cast<const std::byte*>(s.data()), s.size()};
}
[[nodiscard]] inline std::string_view asString(ConstByteSpan b) noexcept {
    return {reinterpret_cast<const char*>(b.data()), b.size()};
}

// 바이트 버퍼에 LE 값을 덧붙이는 작은 빌더
class ByteBuilder {
public:
    void u8v(u8 v) { data_.push_back(static_cast<std::byte>(v)); }
    void u16v(u16 v) {
        std::byte b[2];
        storeLe16(b, v);
        data_.insert(data_.end(), b, b + 2);
    }
    void u32v(u32 v) {
        std::byte b[4];
        storeLe32(b, v);
        data_.insert(data_.end(), b, b + 4);
    }
    void u64v(u64 v) {
        std::byte b[8];
        storeLe64(b, v);
        data_.insert(data_.end(), b, b + 8);
    }
    void bytes(ConstByteSpan b) { data_.insert(data_.end(), b.begin(), b.end()); }
    void str(std::string_view s) { bytes(asBytes(s)); }
    [[nodiscard]] std::vector<std::byte>& data() noexcept { return data_; }
    [[nodiscard]] usize size() const noexcept { return data_.size(); }

private:
    std::vector<std::byte> data_;
};

// Unix 초 ↔ 달력 (UTC, 윤초 무시 — std::chrono 의 civil 변환)
struct CivilTime {
    int year = 1970;
    unsigned month = 1, day = 1, hour = 0, minute = 0, second = 0;
};
[[nodiscard]] CivilTime civilFromUnix(i64 seconds) noexcept;
[[nodiscard]] i64 unixFromCivil(const CivilTime& t) noexcept;

// 경계에서 예외를 Error 로 바꾼다 (std::bad_alloc → OutOfMemory)
template <class F>
auto guard(F&& f) noexcept -> decltype(f()) {
    try {
        return f();
    } catch (const std::bad_alloc&) {
        return std::unexpected<Error>(Error{ErrorCode::OutOfMemory, "out of memory", {}, 0});
    } catch (const std::exception& e) {
        return std::unexpected<Error>(Error{ErrorCode::InternalError, e.what(), {}, 0});
    } catch (...) {
        return std::unexpected<Error>(Error{ErrorCode::InternalError, "unknown exception", {}, 0});
    }
}

} // namespace archivoryta::detail
