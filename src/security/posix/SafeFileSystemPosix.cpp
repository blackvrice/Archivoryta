// POSIX: openat(O_NOFOLLOW | O_DIRECTORY) 체인 — 디렉터리 fd 기준으로 만들고 옮긴다 (경로 문자열을 다시 해석하지 않는다).
#include "security/SafeFileSystem.hpp"

#include <cerrno>
#include <cstring>
#include <unordered_map>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include "core/Internal.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

struct SafeTempFile::Impl {
    int fd = -1;
    int dirFd = -1;          // 빌린 fd (SafeRoot 소유)
    std::string name;        // 임시 이름 (dirFd 기준)
    u64 position = 0;
    bool committed = false;
};

struct SafeRoot::Impl {
    std::filesystem::path root;
    std::unordered_map<std::string, int> dirs;

    ~Impl() {
        for (auto& [k, fd] : dirs) {
            ::close(fd);
        }
    }

    int dirFd(std::string_view rel) const {
        auto it = dirs.find(std::string(rel));
        return it == dirs.end() ? -1 : it->second;
    }
};

SafeTempFile::SafeTempFile(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}

SafeTempFile::~SafeTempFile() {
    discard();
}

void SafeTempFile::discard() noexcept {
    if (impl_ && impl_->fd >= 0) {
        ::close(impl_->fd);
        impl_->fd = -1;
        if (!impl_->committed) {
            ::unlinkat(impl_->dirFd, impl_->name.c_str(), 0);
        }
    }
}

Status SafeTempFile::write(ConstByteSpan data) {
    usize done = 0;
    while (done < data.size()) {
        const ssize_t n = ::write(impl_->fd, data.data() + done, std::min<usize>(data.size() - done, 1u << 30));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return std::unexpected(lastSystemError("write failed during extraction"));
        }
        if (n == 0) {
            return makeError(ErrorCode::IoError, "write made no progress during extraction");
        }
        done += static_cast<usize>(n);
    }
    impl_->position += data.size();
    return {};
}

u64 SafeTempFile::position() const noexcept {
    return impl_->position;
}

Status SafeTempFile::setModifiedTime(i64 unixSeconds) {
    struct timespec ts[2];
    ts[0].tv_sec = 0;
    ts[0].tv_nsec = UTIME_OMIT;
    ts[1].tv_sec = static_cast<time_t>(unixSeconds);
    ts[1].tv_nsec = 0;
    if (::futimens(impl_->fd, ts) != 0) {
        return std::unexpected(lastSystemError("cannot set modification time"));
    }
    return {};
}

Status SafeTempFile::setPermissions(u32 mode) {
    // setuid · setgid · sticky 는 복원하지 않는다
    if (::fchmod(impl_->fd, static_cast<mode_t>(mode & 0777)) != 0) {
        return std::unexpected(lastSystemError("cannot set permissions"));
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
    const int fd = ::open(impl->root.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        return std::unexpected(lastSystemError("cannot open destination", pathToUtf8(root)));
    }
    impl->dirs.emplace("", fd);
    return std::unique_ptr<SafeRoot>(new SafeRoot(std::move(impl)));
}

Result<u64> SafeRoot::ensureDirectory(std::string_view relDir) {
    u64 created = 0;
    std::string prefix;
    int parent = impl_->dirFd("");
    usize start = 0;
    while (start < relDir.size()) {
        usize end = relDir.find('/', start);
        if (end == std::string_view::npos) {
            end = relDir.size();
        }
        const std::string comp(relDir.substr(start, end - start));
        if (!prefix.empty()) {
            prefix.push_back('/');
        }
        prefix += comp;
        start = end + 1;
        if (const int known = impl_->dirFd(prefix); known >= 0) {
            parent = known;
            continue;
        }
        int fd = ::openat(parent, comp.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0 && errno == ENOENT) {
            if (::mkdirat(parent, comp.c_str(), 0755) == 0) {
                ++created;
            } else if (errno != EEXIST) {
                return std::unexpected(lastSystemError("cannot create directory", prefix));
            }
            fd = ::openat(parent, comp.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        }
        if (fd < 0) {
            if (errno == ELOOP || errno == ENOTDIR) {
                return makeError(ErrorCode::UnsafePath, "path component is a symbolic link or not a directory",
                                 prefix);
            }
            return std::unexpected(lastSystemError("cannot open directory", prefix));
        }
        impl_->dirs.emplace(prefix, fd);
        parent = fd;
    }
    return created;
}

Result<NodeKind> SafeRoot::lookup(std::string_view relPath) {
    const std::string_view parentRel = relPath.substr(0, relPath.rfind('/') == std::string_view::npos
                                                             ? 0
                                                             : relPath.rfind('/'));
    const std::string_view name = relPath.substr(parentRel.empty() ? 0 : parentRel.size() + 1);
    int dirFd = impl_->dirFd(parentRel);
    if (dirFd < 0) {
        // 부모를 아직 열지 않았다 — 만들지 않고 따라가 본다
        auto made = ensureDirectory(parentRel);
        if (!made) {
            if (made.error().code == ErrorCode::NotFound) {
                return NodeKind::None;
            }
            return std::unexpected(made.error());
        }
        dirFd = impl_->dirFd(parentRel);
    }
    struct stat st{};
    if (::fstatat(dirFd, std::string(name).c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0) {
        if (errno == ENOENT) {
            return NodeKind::None;
        }
        return std::unexpected(lastSystemError("cannot inspect path", std::string(relPath)));
    }
    if (S_ISREG(st.st_mode)) {
        return NodeKind::File;
    }
    if (S_ISDIR(st.st_mode)) {
        return NodeKind::Directory;
    }
    return NodeKind::Other;
}

Result<std::unique_ptr<SafeTempFile>> SafeRoot::createTemp(std::string_view relDir) {
    if (impl_->dirFd(relDir) < 0) {
        if (auto s = ensureDirectory(relDir); !s) {
            return std::unexpected(s.error());
        }
    }
    auto t = std::make_unique<SafeTempFile::Impl>();
    t->dirFd = impl_->dirFd(relDir);
    for (int attempt = 0; attempt < 16 && t->fd < 0; ++attempt) {
        t->name = randomTempName();
        t->fd = ::openat(t->dirFd, t->name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0666);
        if (t->fd < 0 && errno != EEXIST) {
            return std::unexpected(lastSystemError("cannot create file", std::string(relDir)));
        }
    }
    if (t->fd < 0) {
        return makeError(ErrorCode::IoError, "cannot create a temporary file", std::string(relDir));
    }
    return std::make_unique<SafeTempFile>(std::move(t));
}

Status SafeRoot::commit(SafeTempFile& file, std::string_view relPath, bool replace) {
    auto& t = file.impl();
    const usize slash = relPath.rfind('/');
    const std::string name(slash == std::string_view::npos ? relPath : relPath.substr(slash + 1));
    if (::fsync(t.fd) != 0 && errno != EINVAL) {
        return std::unexpected(lastSystemError("flush failed", std::string(relPath)));
    }
    if (replace) {
        if (::renameat(t.dirFd, t.name.c_str(), t.dirFd, name.c_str()) != 0) {
            return std::unexpected(lastSystemError("cannot move file into place", std::string(relPath)));
        }
    } else {
        // 바꾸지 않는 이름 변경: 하드 링크 (이미 있으면 EEXIST) 후 임시 이름 삭제
        if (::linkat(t.dirFd, t.name.c_str(), t.dirFd, name.c_str(), 0) != 0) {
            if (errno == EEXIST) {
                return makeError(ErrorCode::AlreadyExists, "destination file already exists", std::string(relPath));
            }
            if (errno != EPERM && errno != ENOTSUP && errno != EOPNOTSUPP) {
                return std::unexpected(lastSystemError("cannot move file into place", std::string(relPath)));
            }
            // 하드 링크를 지원하지 않는 파일 시스템: 확인 후 이름 변경 (경쟁 창이 있다 — docs/Security.md)
            struct stat st{};
            if (::fstatat(t.dirFd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0) {
                return makeError(ErrorCode::AlreadyExists, "destination file already exists", std::string(relPath));
            }
            if (::renameat(t.dirFd, t.name.c_str(), t.dirFd, name.c_str()) != 0) {
                return std::unexpected(lastSystemError("cannot move file into place", std::string(relPath)));
            }
        } else {
            ::unlinkat(t.dirFd, t.name.c_str(), 0);
        }
    }
    t.committed = true;
    ::close(t.fd);
    t.fd = -1;
    return {};
}

Status SafeRoot::setDirectoryModifiedTime(std::string_view relDir, i64 unixSeconds) {
    const int fd = impl_->dirFd(relDir);
    if (fd < 0) {
        return makeError(ErrorCode::NotFound, "directory not opened", std::string(relDir));
    }
    struct timespec ts[2];
    ts[0].tv_sec = 0;
    ts[0].tv_nsec = UTIME_OMIT;
    ts[1].tv_sec = static_cast<time_t>(unixSeconds);
    ts[1].tv_nsec = 0;
    if (::futimens(fd, ts) != 0) {
        return std::unexpected(lastSystemError("cannot set directory time", std::string(relDir)));
    }
    return {};
}

} // namespace archivoryta::detail
