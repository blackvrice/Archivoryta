#include <archivoryta/stream/Stream.hpp>

#include <limits>

#include "core/Internal.hpp"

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
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

namespace {

#if defined(_WIN32)
HANDLE toHandle(void* h) noexcept {
    return static_cast<HANDLE>(h);
}
// 한 번에 넘기는 최대 바이트 (DWORD)
constexpr usize kMaxChunk = 1u << 30;
#else
int toFd(void* h) noexcept {
    return static_cast<int>(reinterpret_cast<intptr_t>(h)) - 1; // 0 을 nullptr 과 구분하려고 +1 해서 저장
}
void* fromFd(int fd) noexcept {
    return reinterpret_cast<void*>(static_cast<intptr_t>(fd) + 1);
}
constexpr usize kMaxChunk = 1u << 30;
#endif

Result<usize> platformReadAt(void* handle, u64 offset, ByteSpan out, const std::filesystem::path& path) {
    const usize want = std::min(out.size(), kMaxChunk);
    if (want == 0) {
        return usize{0};
    }
#if defined(_WIN32)
    OVERLAPPED ov{};
    ov.Offset = static_cast<DWORD>(offset & 0xFFFFFFFFu);
    ov.OffsetHigh = static_cast<DWORD>(offset >> 32);
    DWORD got = 0;
    if (!::ReadFile(toHandle(handle), out.data(), static_cast<DWORD>(want), &got, &ov)) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_HANDLE_EOF) {
            return usize{0};
        }
        return std::unexpected(detail::systemErrorFromCode(static_cast<i32>(err), "read failed",
                                                           detail::pathToUtf8(path)));
    }
    return static_cast<usize>(got);
#else
    for (;;) {
        const ssize_t n = ::pread(toFd(handle), out.data(), want, static_cast<off_t>(offset));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return std::unexpected(detail::lastSystemError("read failed", detail::pathToUtf8(path)));
        }
        return static_cast<usize>(n);
    }
#endif
}

Status platformWriteAt(void* handle, u64 offset, ConstByteSpan data, const std::filesystem::path& path) {
    usize done = 0;
    while (done < data.size()) {
        const usize chunk = std::min(data.size() - done, kMaxChunk);
        const u64 at = offset + done;
#if defined(_WIN32)
        OVERLAPPED ov{};
        ov.Offset = static_cast<DWORD>(at & 0xFFFFFFFFu);
        ov.OffsetHigh = static_cast<DWORD>(at >> 32);
        DWORD wrote = 0;
        if (!::WriteFile(toHandle(handle), data.data() + done, static_cast<DWORD>(chunk), &wrote, &ov)) {
            return std::unexpected(detail::lastSystemError("write failed", detail::pathToUtf8(path)));
        }
        if (wrote == 0) {
            return makeError(ErrorCode::IoError, "write made no progress", detail::pathToUtf8(path));
        }
        done += wrote;
#else
        const ssize_t n = ::pwrite(toFd(handle), data.data() + done, chunk, static_cast<off_t>(at));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return std::unexpected(detail::lastSystemError("write failed", detail::pathToUtf8(path)));
        }
        if (n == 0) {
            return makeError(ErrorCode::IoError, "write made no progress", detail::pathToUtf8(path));
        }
        done += static_cast<usize>(n);
#endif
    }
    return {};
}

void platformClose(void*& handle) noexcept {
    if (handle == nullptr) {
        return;
    }
#if defined(_WIN32)
    ::CloseHandle(toHandle(handle));
#else
    ::close(toFd(handle));
#endif
    handle = nullptr;
}

} // namespace

// ---- FileInput ------------------------------------------------------------------

Result<std::unique_ptr<FileInput>> FileInput::open(const std::filesystem::path& path) {
    std::unique_ptr<FileInput> f(new (std::nothrow) FileInput());
    if (!f) {
        return makeError(ErrorCode::OutOfMemory, "out of memory");
    }
    f->path_ = path;
#if defined(_WIN32)
    HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return std::unexpected(detail::lastSystemError("cannot open file", detail::pathToUtf8(path)));
    }
    f->handle_ = h;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!::GetFileInformationByHandle(h, &info)) {
        return std::unexpected(detail::lastSystemError("cannot stat file", detail::pathToUtf8(path)));
    }
    if (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        return makeError(ErrorCode::InvalidArgument, "path is a directory", detail::pathToUtf8(path));
    }
    f->size_ = (static_cast<u64>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
#else
    int fd = -1;
    do {
        fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        return std::unexpected(detail::lastSystemError("cannot open file", detail::pathToUtf8(path)));
    }
    f->handle_ = fromFd(fd);
    struct stat st{};
    if (::fstat(fd, &st) != 0) {
        return std::unexpected(detail::lastSystemError("cannot stat file", detail::pathToUtf8(path)));
    }
    if (!S_ISREG(st.st_mode)) {
        return makeError(ErrorCode::InvalidArgument, "path is not a regular file", detail::pathToUtf8(path));
    }
    f->size_ = static_cast<u64>(st.st_size);
#endif
    return f;
}

FileInput::~FileInput() {
    platformClose(handle_);
}

Result<usize> FileInput::read(ByteSpan out) {
    if (pos_ >= size_) {
        return usize{0};
    }
    const usize want = static_cast<usize>(std::min<u64>(out.size(), size_ - pos_));
    auto n = platformReadAt(handle_, pos_, out.first(want), path_);
    if (n) {
        pos_ += *n;
    }
    return n;
}

Result<usize> FileInput::readAt(u64 offset, ByteSpan out) {
    if (offset >= size_) {
        return usize{0};
    }
    const usize want = static_cast<usize>(std::min<u64>(out.size(), size_ - offset));
    return platformReadAt(handle_, offset, out.first(want), path_);
}

// ---- FileOutput -----------------------------------------------------------------

Result<std::unique_ptr<FileOutput>> FileOutput::open(const std::filesystem::path& path, Mode mode) {
    std::unique_ptr<FileOutput> f(new (std::nothrow) FileOutput());
    if (!f) {
        return makeError(ErrorCode::OutOfMemory, "out of memory");
    }
    f->path_ = path;
#if defined(_WIN32)
    const DWORD disposition = mode == Mode::CreateNew ? CREATE_NEW : CREATE_ALWAYS;
    HANDLE h = ::CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, disposition,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return std::unexpected(detail::lastSystemError("cannot create file", detail::pathToUtf8(path)));
    }
    f->handle_ = h;
#else
    int flags = O_WRONLY | O_CREAT | O_CLOEXEC;
    flags |= mode == Mode::CreateNew ? O_EXCL : O_TRUNC;
    int fd = -1;
    do {
        fd = ::open(path.c_str(), flags, 0644);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        return std::unexpected(detail::lastSystemError("cannot create file", detail::pathToUtf8(path)));
    }
    f->handle_ = fromFd(fd);
#endif
    return f;
}

FileOutput::~FileOutput() {
    platformClose(handle_);
}

Status FileOutput::write(ConstByteSpan data) {
    if (handle_ == nullptr) {
        return makeError(ErrorCode::InvalidState, "file is closed", detail::pathToUtf8(path_));
    }
    if (auto s = platformWriteAt(handle_, pos_, data, path_); !s) {
        return s;
    }
    pos_ += data.size();
    return {};
}

Status FileOutput::writeAt(u64 offset, ConstByteSpan data) {
    if (handle_ == nullptr) {
        return makeError(ErrorCode::InvalidState, "file is closed", detail::pathToUtf8(path_));
    }
    if (offset > pos_ || data.size() > pos_ - offset) {
        return makeError(ErrorCode::InvalidArgument, "writeAt outside the written range");
    }
    return platformWriteAt(handle_, offset, data, path_);
}

Status FileOutput::flush() {
    if (handle_ == nullptr) {
        return {};
    }
#if defined(_WIN32)
    if (!::FlushFileBuffers(toHandle(handle_))) {
        return std::unexpected(detail::lastSystemError("flush failed", detail::pathToUtf8(path_)));
    }
#else
    if (::fsync(toFd(handle_)) != 0) {
        return std::unexpected(detail::lastSystemError("flush failed", detail::pathToUtf8(path_)));
    }
#endif
    return {};
}

Status FileOutput::close() {
    if (handle_ == nullptr) {
        return {};
    }
#if defined(_WIN32)
    const BOOL ok = ::CloseHandle(toHandle(handle_));
    handle_ = nullptr;
    if (!ok) {
        return std::unexpected(detail::lastSystemError("close failed", detail::pathToUtf8(path_)));
    }
#else
    const int rc = ::close(toFd(handle_));
    handle_ = nullptr;
    if (rc != 0 && errno != EINTR) {
        return std::unexpected(detail::lastSystemError("close failed", detail::pathToUtf8(path_)));
    }
#endif
    return {};
}

} // namespace archivoryta
