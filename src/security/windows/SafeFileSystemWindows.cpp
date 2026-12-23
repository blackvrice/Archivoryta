// Windows: 디렉터리 핸들 고정 (FILE_SHARE_DELETE 없음) + 재분석 지점 거부 + 최종 경로 확인.
#include "security/SafeFileSystem.hpp"

#include <unordered_map>
#include <vector>

#include "core/Internal.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

namespace {

std::wstring widen(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int n = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()),
                                        nullptr, 0);
    std::wstring w(static_cast<usize>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), w.data(), n);
    return w;
}

std::wstring finalPath(HANDLE h) {
    std::wstring buf(512, L'\0');
    for (;;) {
        const DWORD n = ::GetFinalPathNameByHandleW(h, buf.data(), static_cast<DWORD>(buf.size()),
                                                    FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (n == 0) {
            return {};
        }
        if (n < buf.size()) {
            buf.resize(n);
            return buf;
        }
        buf.resize(n + 1);
    }
}

bool startsWithPathIgnoreCase(const std::wstring& path, const std::wstring& root) {
    if (path.size() < root.size()) {
        return false;
    }
    if (::CompareStringOrdinal(path.data(), static_cast<int>(root.size()), root.data(), static_cast<int>(root.size()),
                               TRUE) != CSTR_EQUAL) {
        return false;
    }
    return path.size() == root.size() || path[root.size()] == L'\\' || (!root.empty() && root.back() == L'\\');
}

FILETIME toFileTime(i64 unixSeconds) {
    const u64 t = static_cast<u64>((unixSeconds + 11644473600LL) * 10000000LL);
    FILETIME ft;
    ft.dwLowDateTime = static_cast<DWORD>(t & 0xFFFFFFFFu);
    ft.dwHighDateTime = static_cast<DWORD>(t >> 32);
    return ft;
}

} // namespace

struct SafeTempFile::Impl {
    HANDLE handle = INVALID_HANDLE_VALUE;
    std::wstring fullPath;
    std::string relDir;
    u64 position = 0;
    bool committed = false;
};

struct SafeRoot::Impl {
    std::filesystem::path root;
    std::wstring rootFinal; // \\?\C:\... (GetFinalPathNameByHandle)
    std::unordered_map<std::string, HANDLE> dirs; // 고정한 디렉터리 핸들 ("" = 루트)

    ~Impl() {
        for (auto& [k, h] : dirs) {
            ::CloseHandle(h);
        }
    }

    std::wstring full(std::string_view rel) const {
        std::wstring w = rootFinal;
        if (!rel.empty()) {
            w.push_back(L'\\');
            std::wstring r = widen(rel);
            for (auto& c : r) {
                if (c == L'/') {
                    c = L'\\';
                }
            }
            w += r;
        }
        return w;
    }

    Status pin(const std::string& rel) {
        const std::wstring path = full(rel);
        HANDLE h = ::CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                 OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            return std::unexpected(lastSystemError("cannot open extraction directory", rel));
        }
        BY_HANDLE_FILE_INFORMATION info{};
        if (!::GetFileInformationByHandle(h, &info)) {
            Error e = lastSystemError("cannot inspect extraction directory", rel);
            ::CloseHandle(h);
            return std::unexpected(std::move(e));
        }
        if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
            ::CloseHandle(h);
            return makeError(ErrorCode::UnsafePath, "path component is a symbolic link or junction", rel);
        }
        if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            ::CloseHandle(h);
            return makeError(ErrorCode::UnsafePath, "path component exists and is not a directory", rel);
        }
        if (!startsWithPathIgnoreCase(finalPath(h), rootFinal)) {
            ::CloseHandle(h);
            return makeError(ErrorCode::UnsafePath, "directory resolves outside the destination", rel);
        }
        dirs.emplace(rel, h);
        return {};
    }
};

SafeTempFile::SafeTempFile(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}

SafeTempFile::~SafeTempFile() {
    discard();
}

void SafeTempFile::discard() noexcept {
    if (impl_ && impl_->handle != INVALID_HANDLE_VALUE) {
        if (!impl_->committed) {
            FILE_DISPOSITION_INFO d{};
            d.DeleteFile = TRUE;
            ::SetFileInformationByHandle(impl_->handle, FileDispositionInfo, &d, sizeof(d));
        }
        ::CloseHandle(impl_->handle);
        impl_->handle = INVALID_HANDLE_VALUE;
    }
}

Status SafeTempFile::write(ConstByteSpan data) {
    usize done = 0;
    while (done < data.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<usize>(data.size() - done, 1u << 30));
        DWORD wrote = 0;
        if (!::WriteFile(impl_->handle, data.data() + done, chunk, &wrote, nullptr)) {
            return std::unexpected(lastSystemError("write failed during extraction"));
        }
        if (wrote == 0) {
            return makeError(ErrorCode::IoError, "write made no progress during extraction");
        }
        done += wrote;
    }
    impl_->position += data.size();
    return {};
}

u64 SafeTempFile::position() const noexcept {
    return impl_->position;
}

Status SafeTempFile::setModifiedTime(i64 unixSeconds) {
    const FILETIME ft = toFileTime(unixSeconds);
    if (!::SetFileTime(impl_->handle, nullptr, nullptr, &ft)) {
        return std::unexpected(lastSystemError("cannot set modification time"));
    }
    return {};
}

Status SafeTempFile::setPermissions(u32 mode) {
    // Windows: 쓰기 비트가 모두 없으면 읽기 전용 속성 — 그 밖의 POSIX 비트는 표현하지 않는다
    if ((mode & 0222) == 0) {
        FILE_BASIC_INFO b{};
        if (!::GetFileInformationByHandleEx(impl_->handle, FileBasicInfo, &b, sizeof(b))) {
            return std::unexpected(lastSystemError("cannot read file attributes"));
        }
        b.FileAttributes |= FILE_ATTRIBUTE_READONLY;
        if (!::SetFileInformationByHandle(impl_->handle, FileBasicInfo, &b, sizeof(b))) {
            return std::unexpected(lastSystemError("cannot set file attributes"));
        }
    }
    return {};
}

SafeRoot::SafeRoot(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
SafeRoot::~SafeRoot() = default;

const std::filesystem::path& SafeRoot::rootPath() const noexcept {
    return impl_->root;
}

Result<std::unique_ptr<SafeRoot>> SafeRoot::open(const std::filesystem::path& root, bool create) {
    auto impl = std::make_unique<Impl>();
    std::error_code ec;
    impl->root = std::filesystem::absolute(root, ec);
    if (ec) {
        return std::unexpected(errorFromStd(ec, "invalid destination", pathToUtf8(root)));
    }
    if (create) {
        std::filesystem::create_directories(impl->root, ec);
        if (ec) {
            return std::unexpected(errorFromStd(ec, "cannot create destination", pathToUtf8(root)));
        }
    }
    // 루트는 따라간다 (호출자가 고른 경로)
    HANDLE h = ::CreateFileW(impl->root.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return std::unexpected(lastSystemError("cannot open destination", pathToUtf8(root)));
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if (!::GetFileInformationByHandle(h, &info) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        ::CloseHandle(h);
        return makeError(ErrorCode::InvalidArgument, "destination is not a directory", pathToUtf8(root));
    }
    impl->rootFinal = finalPath(h);
    if (impl->rootFinal.empty()) {
        Error e = lastSystemError("cannot resolve destination", pathToUtf8(root));
        ::CloseHandle(h);
        return std::unexpected(std::move(e));
    }
    while (impl->rootFinal.size() > 7 && impl->rootFinal.back() == L'\\') {
        impl->rootFinal.pop_back();
    }
    impl->dirs.emplace("", h);
    return std::unique_ptr<SafeRoot>(new SafeRoot(std::move(impl)));
}

Result<u64> SafeRoot::ensureDirectory(std::string_view relDir) {
    u64 created = 0;
    std::string prefix;
    usize start = 0;
    while (start < relDir.size()) {
        usize end = relDir.find('/', start);
        if (end == std::string_view::npos) {
            end = relDir.size();
        }
        if (!prefix.empty()) {
            prefix.push_back('/');
        }
        prefix.append(relDir.substr(start, end - start));
        start = end + 1;
        if (impl_->dirs.contains(prefix)) {
            continue;
        }
        const std::wstring path = impl_->full(prefix);
        if (::CreateDirectoryW(path.c_str(), nullptr)) {
            ++created;
        } else if (::GetLastError() != ERROR_ALREADY_EXISTS) {
            return std::unexpected(lastSystemError("cannot create directory", prefix));
        }
        if (auto s = impl_->pin(prefix); !s) {
            return std::unexpected(s.error());
        }
    }
    return created;
}

Result<NodeKind> SafeRoot::lookup(std::string_view relPath) {
    const std::wstring path = impl_->full(relPath);
    const DWORD attr = ::GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            return NodeKind::None;
        }
        return std::unexpected(systemErrorFromCode(static_cast<i32>(err), "cannot inspect path", std::string(relPath)));
    }
    if (attr & FILE_ATTRIBUTE_REPARSE_POINT) {
        return NodeKind::Other;
    }
    return (attr & FILE_ATTRIBUTE_DIRECTORY) ? NodeKind::Directory : NodeKind::File;
}

Result<std::unique_ptr<SafeTempFile>> SafeRoot::createTemp(std::string_view relDir) {
    if (!impl_->dirs.contains(std::string(relDir))) {
        if (auto s = ensureDirectory(relDir); !s) {
            return std::unexpected(s.error());
        }
    }
    auto t = std::make_unique<SafeTempFile::Impl>();
    t->relDir = std::string(relDir);
    for (int attempt = 0; attempt < 16; ++attempt) {
        const std::string name = randomTempName();
        t->fullPath = impl_->full(relDir.empty() ? name : std::string(relDir) + "/" + name);
        t->handle = ::CreateFileW(t->fullPath.c_str(), GENERIC_WRITE | DELETE | FILE_READ_ATTRIBUTES |
                                                          FILE_WRITE_ATTRIBUTES,
                                  0, nullptr, CREATE_NEW,
                                  FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN,
                                  nullptr);
        if (t->handle != INVALID_HANDLE_VALUE) {
            break;
        }
        if (::GetLastError() != ERROR_FILE_EXISTS) {
            return std::unexpected(lastSystemError("cannot create file", std::string(relDir)));
        }
    }
    if (t->handle == INVALID_HANDLE_VALUE) {
        return makeError(ErrorCode::IoError, "cannot create a temporary file", std::string(relDir));
    }
    auto file = std::make_unique<SafeTempFile>(std::move(t));
    if (!startsWithPathIgnoreCase(finalPath(file->impl().handle), impl_->rootFinal)) {
        return makeError(ErrorCode::UnsafePath, "file resolves outside the destination", std::string(relDir));
    }
    return file;
}

Status SafeRoot::commit(SafeTempFile& file, std::string_view relPath, bool replace) {
    auto& t = file.impl();
    const std::wstring target = impl_->full(relPath);
    std::vector<std::byte> buf(sizeof(FILE_RENAME_INFO) + (target.size() + 1) * sizeof(wchar_t));
    auto* info = reinterpret_cast<FILE_RENAME_INFO*>(buf.data());
    info->ReplaceIfExists = replace ? TRUE : FALSE;
    info->RootDirectory = nullptr;
    info->FileNameLength = static_cast<DWORD>(target.size() * sizeof(wchar_t));
    std::memcpy(info->FileName, target.c_str(), (target.size() + 1) * sizeof(wchar_t));
    if (!::SetFileInformationByHandle(t.handle, FileRenameInfo, info, static_cast<DWORD>(buf.size()))) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_ALREADY_EXISTS || err == ERROR_FILE_EXISTS) {
            return makeError(ErrorCode::AlreadyExists, "destination file already exists", std::string(relPath));
        }
        return std::unexpected(systemErrorFromCode(static_cast<i32>(err), "cannot move file into place",
                                                   std::string(relPath)));
    }
    t.committed = true;
    ::CloseHandle(t.handle);
    t.handle = INVALID_HANDLE_VALUE;
    return {};
}

Status SafeRoot::setDirectoryModifiedTime(std::string_view relDir, i64 unixSeconds) {
    const std::wstring path = impl_->full(relDir);
    HANDLE h = ::CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return std::unexpected(lastSystemError("cannot open directory", std::string(relDir)));
    }
    const FILETIME ft = toFileTime(unixSeconds);
    const BOOL ok = ::SetFileTime(h, nullptr, nullptr, &ft);
    ::CloseHandle(h);
    if (!ok) {
        return std::unexpected(lastSystemError("cannot set directory time", std::string(relDir)));
    }
    return {};
}

} // namespace archivoryta::detail
