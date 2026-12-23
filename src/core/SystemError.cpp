#include "core/Internal.hpp"

#include <chrono>
#include <system_error>

#include <axiontela/io/FileIo.hpp>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#endif

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

std::string pathToUtf8(const std::filesystem::path& path) {
    return axiontela::io::displayPath(path);
}

std::filesystem::path utf8ToPath(std::string_view utf8) {
    std::u8string u(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size());
    return std::filesystem::path(u);
}

Error systemErrorFromCode(i32 systemCode, std::string message, std::string context) {
    ErrorCode code = ErrorCode::IoError;
#if defined(_WIN32)
    switch (static_cast<DWORD>(systemCode)) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_DRIVE: code = ErrorCode::NotFound; break;
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION: code = ErrorCode::PermissionDenied; break;
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS: code = ErrorCode::AlreadyExists; break;
    case ERROR_NOT_ENOUGH_MEMORY:
    case ERROR_OUTOFMEMORY: code = ErrorCode::OutOfMemory; break;
    default: break;
    }
    std::string text = std::system_category().message(systemCode);
#else
    switch (systemCode) {
    case ENOENT:
    case ENOTDIR: code = ErrorCode::NotFound; break;
    case EACCES:
    case EPERM: code = ErrorCode::PermissionDenied; break;
    case EEXIST: code = ErrorCode::AlreadyExists; break;
    case ENOMEM: code = ErrorCode::OutOfMemory; break;
    case ELOOP: code = ErrorCode::UnsafePath; break;
    default: break;
    }
    std::string text = std::generic_category().message(systemCode);
#endif
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ' || text.back() == '.')) {
        text.pop_back();
    }
    if (!text.empty()) {
        message += ": ";
        message += text;
    }
    return Error{code, std::move(message), std::move(context), systemCode};
}

Error lastSystemError(std::string message, std::string context) {
#if defined(_WIN32)
    const auto err = static_cast<i32>(::GetLastError());
#else
    const auto err = static_cast<i32>(errno);
#endif
    return systemErrorFromCode(err, std::move(message), std::move(context));
}

Error errorFromStd(const std::error_code& ec, std::string message, std::string context) {
    Error e = fromAxiontelaError(axiontela::makeSystemError(ec, std::move(message), std::move(context)).error());
    if (ec == std::errc::no_such_file_or_directory) {
        e.code = ErrorCode::NotFound;
    }
    return e;
}

CivilTime civilFromUnix(i64 seconds) noexcept {
    using namespace std::chrono;
    const sys_seconds tp{std::chrono::seconds{seconds}};
    const auto dp = floor<days>(tp);
    const year_month_day ymd{dp};
    const hh_mm_ss hms{tp - dp};
    CivilTime t;
    t.year = static_cast<int>(ymd.year());
    t.month = static_cast<unsigned>(ymd.month());
    t.day = static_cast<unsigned>(ymd.day());
    t.hour = static_cast<unsigned>(hms.hours().count());
    t.minute = static_cast<unsigned>(hms.minutes().count());
    t.second = static_cast<unsigned>(hms.seconds().count());
    return t;
}

i64 unixFromCivil(const CivilTime& t) noexcept {
    using namespace std::chrono;
    const year_month_day ymd{year{t.year}, month{t.month}, day{t.day}};
    if (!ymd.ok()) {
        return 0;
    }
    const sys_days d{ymd};
    return d.time_since_epoch().count() * 86400LL + static_cast<i64>(t.hour) * 3600 + static_cast<i64>(t.minute) * 60 +
           static_cast<i64>(t.second);
}

} // namespace archivoryta::detail
