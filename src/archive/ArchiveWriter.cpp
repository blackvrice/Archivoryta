// ArchiveWriter — 경로 검증 · 충돌 검사 · 결정론적 메타데이터 · 임시 파일 → 원자적 완료.
#include <archivoryta/archive/ArchiveWriter.hpp>

#include <algorithm>
#include <chrono>
#include <set>
#include <unordered_set>

#include <archivoryta/integrity/Integrity.hpp>

#include "compression/CompressionAdapter.hpp"
#include "core/Internal.hpp"
#include "format/Backend.hpp"
#include "security/SafeFileSystem.hpp"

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
#include <unistd.h>
#endif

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

namespace detail {

enum class WriterPhase { Open, EntryOpen, Failed, Finished, Aborted };

struct WriterState {
    WriterOptions options;
    ArchiveFormat format = ArchiveFormat::Unknown;
    std::filesystem::path target;      // 파일 대상일 때
    std::filesystem::path tempPath;
    std::unique_ptr<FileOutput> file;
    OutputStream* sink = nullptr;      // 아카이브 바이트가 가는 곳 (파일 또는 사용자)
    std::unique_ptr<CompressingOutput> outer; // TAR.* 외곽 압축
    std::unique_ptr<FormatWriter> writer;
    WriterPhase phase = WriterPhase::Open;
    u64 generation = 0;
    u64 entryCount = 0;
    u64 totalSize = 0;
    u64 skippedSymlinks = 0;
    std::unordered_set<std::string> files;       // 파일 · 링크 경로
    std::unordered_set<std::string> explicitDirs;
    std::unordered_set<std::string> impliedDirs; // 엔트리의 부모 (명시적 디렉터리 포함)
    // 열린 엔트리 (openEntry)
    std::string openPath;
    u64 openWritten = 0;
    std::optional<u64> openHint;

    ~WriterState() { abort(); }

    Status fail(Error e) {
        if (phase == WriterPhase::Open || phase == WriterPhase::EntryOpen) {
            phase = WriterPhase::Failed;
        }
        return std::unexpected(std::move(e));
    }

    void abort() noexcept {
        if (phase == WriterPhase::Finished || phase == WriterPhase::Aborted) {
            return;
        }
        phase = WriterPhase::Aborted;
        writer.reset();
        outer.reset();
        if (file) {
            (void)file->close();
            file.reset();
        }
        if (!tempPath.empty()) {
            std::error_code ec;
            std::filesystem::remove(tempPath, ec);
            tempPath.clear();
        }
    }

    Status checkUsable() const {
        switch (phase) {
        case WriterPhase::Open: return {};
        case WriterPhase::EntryOpen:
            return makeError(ErrorCode::InvalidState, "an entry stream is still open — close it first");
        case WriterPhase::Failed:
            return makeError(ErrorCode::InvalidState, "writer failed earlier; the archive cannot be completed");
        case WriterPhase::Finished: return makeError(ErrorCode::InvalidState, "archive already finished");
        case WriterPhase::Aborted: return makeError(ErrorCode::InvalidState, "archive was aborted");
        }
        return {};
    }

    Status checkCancel(std::string_view entry) {
        if (options.cancel && options.cancel->isCancelled()) {
            return fail(Error{ErrorCode::Cancelled, "archive creation cancelled", std::string(entry), 0});
        }
        if (options.progress) {
            Progress p{entry, entryCount, 0, totalSize, 0};
            if (!options.progress(p)) {
                return fail(Error{ErrorCode::Cancelled, "archive creation cancelled by progress callback",
                                  std::string(entry), 0});
            }
        }
        return {};
    }

    // 경로 정규화 + 충돌 검사 (상태는 바꾸지 않는다 — register 에서 기록)
    Result<std::string> preparePath(std::string_view raw, EntryType type) const {
        PathPolicy policy; // portable: 어느 OS 에서 풀어도 안전한 이름만 만든다
        auto p = ArchivePath::normalize(raw, policy);
        if (!p) {
            Error e = p.error();
            if (e.context.empty()) {
                e.context = std::string(raw);
            }
            return std::unexpected(std::move(e));
        }
        const std::string& path = *p;
        if (files.contains(path)) {
            return makeError(ErrorCode::DuplicateEntry, "entry path already added", path);
        }
        if (type == EntryType::Directory) {
            if (explicitDirs.contains(path)) {
                return makeError(ErrorCode::DuplicateEntry, "directory entry already added", path);
            }
        } else if (impliedDirs.contains(path) || explicitDirs.contains(path)) {
            return makeError(ErrorCode::DuplicateEntry, "path is already used as a directory", path);
        }
        for (std::string_view parent = ArchivePath::parent(path); !parent.empty(); parent = ArchivePath::parent(parent)) {
            if (files.contains(std::string(parent))) {
                return makeError(ErrorCode::DuplicateEntry, "parent path is a file entry: " + std::string(parent), path);
            }
        }
        return *p;
    }

    void registerPath(const std::string& path, EntryType type) {
        if (type == EntryType::Directory) {
            explicitDirs.insert(path);
            impliedDirs.insert(path);
        } else {
            files.insert(path);
        }
        for (std::string_view parent = ArchivePath::parent(path); !parent.empty(); parent = ArchivePath::parent(parent)) {
            if (!impliedDirs.insert(std::string(parent)).second) {
                break;
            }
        }
        ++entryCount;
    }

    Result<PendingEntry> makeEntry(std::string path, EntryType type, const EntryOptions& eo,
                                   std::optional<i64> sourceTime, std::optional<u32> sourcePerms) const {
        PendingEntry e;
        e.path = std::move(path);
        e.type = type;
        e.comment = eo.comment;
        if (format == ArchiveFormat::Zip && type == EntryType::File) {
            e.compression = eo.compression.value_or(options.compression);
            if (e.compression != ArchiveCompression::None && e.compression != ArchiveCompression::Deflate) {
                return makeError(ErrorCode::UnsupportedFeature,
                                 "ZIP entries support Store (None) and Deflate only in 0.1.0, not " +
                                     std::string(compressionName(e.compression)),
                                 e.path);
            }
            e.level = eo.level ? eo.level : options.level;
            if (e.compression != ArchiveCompression::None) {
                if (auto s = validateLevel(e.compression, e.level); !s) {
                    return std::unexpected(s.error());
                }
            }
        } else {
            e.compression = ArchiveCompression::None;
        }
        const u32 defaultPerms = type == EntryType::Directory ? 0755u : (type == EntryType::Symlink ? 0777u : 0644u);
        if (options.deterministic) {
            e.modifiedTime = eo.modifiedTime.value_or(options.fixedTimestamp);
            e.permissions = eo.permissions.value_or(defaultPerms) & 07777u;
            if (!eo.permissions && type == EntryType::File && sourcePerms && (*sourcePerms & 0111u)) {
                e.permissions = 0755u; // 실행 비트만 보존 (결정론적 정규화)
            }
        } else {
            if (eo.modifiedTime) {
                e.modifiedTime = *eo.modifiedTime;
            } else if (sourceTime) {
                e.modifiedTime = *sourceTime;
            } else {
                e.modifiedTime = std::chrono::duration_cast<std::chrono::seconds>(
                                     std::chrono::system_clock::now().time_since_epoch())
                                     .count();
            }
            e.permissions = eo.permissions.value_or(sourcePerms.value_or(defaultPerms)) & 07777u;
        }
        // setuid/setgid/sticky 는 만들지 않는다 (명시적으로 준 경우만)
        if (!eo.permissions) {
            e.permissions &= 0777u;
        }
        return e;
    }

    // 엔트리 데이터를 스트림으로 쓴다
    // 작은 ZIP 엔트리 (원본이 메모리에 있음): 미리 압축해서 더 작을 때만 Deflate, 아니면 Store.
    // 크기 · CRC 를 알고 쓰므로 로컬 헤더를 고치거나 Data Descriptor 를 쓸 필요가 없다.
    static constexpr u64 kPrecompressLimit = 4 * kMiB;

    bool canPrecompress(u64 size) const noexcept { return writer->supportsPrecompressed() && size <= kPrecompressLimit; }

    Status writeBufferedEntry(PendingEntry entry, ConstByteSpan data) {
        const u32 crc = crc32(data);
        if (entry.compression == ArchiveCompression::Deflate && !data.empty()) {
            auto packed = detail::compressBuffer(data, ArchiveCompression::Deflate, entry.level);
            if (!packed) {
                return fail(packed.error());
            }
            if (packed->size() < data.size()) {
                if (auto s = writer->writePrecompressed(entry, *packed, crc, data.size()); !s) {
                    return fail(s.error());
                }
                totalSize += data.size();
                return {};
            }
        }
        entry.compression = ArchiveCompression::None;
        if (auto s = writer->writePrecompressed(entry, data, crc, data.size()); !s) {
            return fail(s.error());
        }
        totalSize += data.size();
        return {};
    }

    Status writeStreamEntry(PendingEntry entry, InputStream& input, std::optional<u64> expected) {
        if (auto s = writer->beginEntry(entry); !s) {
            return fail(s.error());
        }
        std::vector<std::byte> buffer(256 * 1024);
        u64 written = 0;
        for (;;) {
            auto n = input.read(buffer);
            if (!n) {
                Error e = n.error();
                if (e.context.empty()) {
                    e.context = entry.path;
                }
                return fail(std::move(e));
            }
            if (*n == 0) {
                break;
            }
            written += *n;
            if (written > options.maxEntrySize) {
                return fail(Error{ErrorCode::LimitExceeded, "entry exceeds WriterOptions::maxEntrySize", entry.path, 0});
            }
            if (expected && written > *expected) {
                return fail(Error{ErrorCode::InvalidArgument, "source is larger than its declared size", entry.path, 0});
            }
            if (auto s = writer->writeData(ConstByteSpan(buffer).first(*n)); !s) {
                return fail(s.error());
            }
            if (options.cancel && options.cancel->isCancelled()) {
                return fail(Error{ErrorCode::Cancelled, "archive creation cancelled", entry.path, 0});
            }
        }
        if (expected && written != *expected) {
            return fail(Error{ErrorCode::InvalidArgument,
                              "source size changed while reading (" + std::to_string(written) + " of " +
                                  std::to_string(*expected) + " bytes)",
                              entry.path, 0});
        }
        if (auto s = writer->endEntry(); !s) {
            return fail(s.error());
        }
        totalSize += written;
        return {};
    }
};

namespace {

std::optional<i64> fileTimeToUnix(const std::filesystem::file_time_type& t) {
    try {
        const auto sys = std::chrono::clock_cast<std::chrono::system_clock>(t);
        return std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch()).count();
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<u32> sourcePermissions(const std::filesystem::file_status& st, bool directory) {
#if defined(_WIN32)
    (void)st;
    return directory ? 0755u : 0644u;
#else
    (void)directory;
    return static_cast<u32>(st.permissions()) & 0777u;
#endif
}

// 임시 파일 → 대상. replace=false 면 이미 있을 때 AlreadyExists (원자적)
Status commitFile(const std::filesystem::path& temp, const std::filesystem::path& target, bool replace) {
#if defined(_WIN32)
    const DWORD flags = MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0);
    if (!MoveFileExW(temp.c_str(), target.c_str(), flags)) {
        const DWORD err = GetLastError();
        if (err == ERROR_ALREADY_EXISTS || err == ERROR_FILE_EXISTS) {
            return makeError(ErrorCode::AlreadyExists, "destination archive already exists", pathToUtf8(target));
        }
        return std::unexpected(systemErrorFromCode(static_cast<i32>(err), "cannot move archive into place",
                                                   pathToUtf8(target)));
    }
    return {};
#else
    if (replace) {
        if (::rename(temp.c_str(), target.c_str()) != 0) {
            return std::unexpected(lastSystemError("cannot move archive into place", pathToUtf8(target)));
        }
        return {};
    }
    if (::link(temp.c_str(), target.c_str()) != 0) {
        if (errno == EEXIST) {
            return makeError(ErrorCode::AlreadyExists, "destination archive already exists", pathToUtf8(target));
        }
        // 하드 링크를 못 만드는 파일 시스템 — 확인 후 rename (짧은 경쟁 구간이 있다)
        std::error_code ec;
        if (std::filesystem::exists(target, ec)) {
            return makeError(ErrorCode::AlreadyExists, "destination archive already exists", pathToUtf8(target));
        }
        if (::rename(temp.c_str(), target.c_str()) != 0) {
            return std::unexpected(lastSystemError("cannot move archive into place", pathToUtf8(target)));
        }
        return {};
    }
    ::unlink(temp.c_str());
    return {};
#endif
}

Result<std::unique_ptr<WriterState>> makeState(ArchiveFormat format, const WriterOptions& options) {
    if (!ArchiveFormatRegistry::isSupported(format)) {
        return makeError(ErrorCode::UnsupportedFormat,
                         "cannot write format: " + std::string(formatName(format)));
    }
    if (format == ArchiveFormat::Zip && options.compression != ArchiveCompression::None &&
        options.compression != ArchiveCompression::Deflate) {
        return makeError(ErrorCode::UnsupportedFeature, "ZIP entries support Store (None) and Deflate only in 0.1.0");
    }
    auto st = std::make_unique<WriterState>();
    st->options = options;
    st->format = format;
    return st;
}

Status attachFormat(WriterState& st) {
    WriterContext ctx;
    ctx.deterministic = st.options.deterministic;
    OutputStream* tarSink = st.sink;
    ArchiveCompression outer = ArchiveCompression::None;
    switch (st.format) {
    case ArchiveFormat::TarGzip: outer = ArchiveCompression::Gzip; break;
    case ArchiveFormat::TarZstd: outer = ArchiveCompression::Zstd; break;
    case ArchiveFormat::TarLz4: outer = ArchiveCompression::Lz4; break;
    default: break;
    }
    if (outer != ArchiveCompression::None) {
        if (auto s = validateLevel(outer, st.options.level); !s) {
            return s;
        }
        auto c = makeCompressingOutput(*st.sink, outer, st.options.level);
        if (!c) {
            return std::unexpected(c.error());
        }
        st.outer = std::move(*c);
        tarSink = st.outer.get();
    }
    auto w = st.format == ArchiveFormat::Zip ? makeZipWriter(*st.sink, ctx) : makeTarWriter(*tarSink, ctx);
    if (!w) {
        return std::unexpected(w.error());
    }
    st.writer = std::move(*w);
    return {};
}

} // namespace

} // namespace detail

using detail::WriterPhase;
using detail::WriterState;

// ---- EntryWriteStream ----------------------------------------------------------------

EntryWriteStream::EntryWriteStream(WriterState* writer, u64 generation) noexcept
    : writer_(writer), generation_(generation) {}

EntryWriteStream::~EntryWriteStream() {
    if (!closed_ && writer_ && writer_->generation == generation_ && writer_->phase == WriterPhase::EntryOpen) {
        writer_->phase = WriterPhase::Failed; // 불완전한 엔트리 — 아카이브를 완성하지 못하게 한다
    }
}

Status EntryWriteStream::write(ConstByteSpan data) {
    if (closed_ || !writer_ || writer_->generation != generation_ || writer_->phase != WriterPhase::EntryOpen) {
        return makeError(ErrorCode::InvalidState, "entry stream is not open");
    }
    auto& st = *writer_;
    if (written_ + data.size() > st.options.maxEntrySize) {
        return st.fail(Error{ErrorCode::LimitExceeded, "entry exceeds WriterOptions::maxEntrySize", st.openPath, 0});
    }
    if (st.openHint && written_ + data.size() > *st.openHint) {
        return st.fail(Error{ErrorCode::InvalidArgument, "more data than sizeHint", st.openPath, 0});
    }
    if (st.options.cancel && st.options.cancel->isCancelled()) {
        return st.fail(Error{ErrorCode::Cancelled, "archive creation cancelled", st.openPath, 0});
    }
    if (auto s = st.writer->writeData(data); !s) {
        return st.fail(s.error());
    }
    written_ += data.size();
    st.openWritten = written_;
    return {};
}

Status EntryWriteStream::close() {
    if (closed_ || !writer_ || writer_->generation != generation_ || writer_->phase != WriterPhase::EntryOpen) {
        return makeError(ErrorCode::InvalidState, "entry stream is not open");
    }
    closed_ = true;
    auto& st = *writer_;
    if (st.openHint && written_ != *st.openHint) {
        return st.fail(Error{ErrorCode::InvalidArgument, "entry size differs from sizeHint", st.openPath, 0});
    }
    if (auto s = st.writer->endEntry(); !s) {
        return st.fail(s.error());
    }
    st.totalSize += written_;
    st.phase = WriterPhase::Open;
    return {};
}

// ---- ArchiveWriter ------------------------------------------------------------------

ArchiveWriter::ArchiveWriter(std::unique_ptr<WriterState> state) noexcept : state_(std::move(state)) {}
ArchiveWriter::ArchiveWriter(ArchiveWriter&&) noexcept = default;
ArchiveWriter& ArchiveWriter::operator=(ArchiveWriter&& other) noexcept {
    if (this != &other) {
        if (state_) {
            state_->abort();
        }
        state_ = std::move(other.state_);
    }
    return *this;
}
ArchiveWriter::~ArchiveWriter() = default; // WriterState 소멸자가 abort

Result<ArchiveWriter> ArchiveWriter::create(const std::filesystem::path& path, ArchiveFormat format,
                                            const WriterOptions& options) {
    return detail::guard([&]() -> Result<ArchiveWriter> {
        if (path.empty()) {
            return makeError(ErrorCode::InvalidArgument, "empty archive path");
        }
        auto st = detail::makeState(format, options);
        if (!st) {
            return std::unexpected(st.error());
        }
        std::error_code ec;
        if (!options.overwrite && std::filesystem::exists(path, ec)) {
            return makeError(ErrorCode::AlreadyExists, "archive already exists (set WriterOptions::overwrite)",
                             detail::pathToUtf8(path));
        }
        if (std::filesystem::is_directory(path, ec)) {
            return makeError(ErrorCode::AlreadyExists, "archive path is a directory", detail::pathToUtf8(path));
        }
        auto& s = **st;
        s.target = path;
        // 같은 폴더의 임시 파일 (같은 볼륨 — 원자적 rename)
        for (int attempt = 0; attempt < 8; ++attempt) {
            std::filesystem::path temp = path;
            temp += ".arct-tmp-" + detail::randomTempName();
            auto f = FileOutput::open(temp, FileOutput::Mode::CreateNew);
            if (f) {
                s.tempPath = temp;
                s.file = std::move(*f);
                break;
            }
            if (f.error().code != ErrorCode::AlreadyExists) {
                return std::unexpected(f.error());
            }
        }
        if (!s.file) {
            return makeError(ErrorCode::IoError, "cannot create a temporary archive file", detail::pathToUtf8(path));
        }
        s.sink = s.file.get();
        if (auto a = detail::attachFormat(s); !a) {
            return std::unexpected(a.error()); // ~WriterState 가 임시 파일을 지운다
        }
        return ArchiveWriter(std::move(*st));
    });
}

Result<ArchiveWriter> ArchiveWriter::create(OutputStream& output, ArchiveFormat format, const WriterOptions& options) {
    return detail::guard([&]() -> Result<ArchiveWriter> {
        auto st = detail::makeState(format, options);
        if (!st) {
            return std::unexpected(st.error());
        }
        (*st)->sink = &output;
        if (auto a = detail::attachFormat(**st); !a) {
            return std::unexpected(a.error());
        }
        return ArchiveWriter(std::move(*st));
    });
}

ArchiveFormat ArchiveWriter::format() const noexcept {
    return state_ ? state_->format : ArchiveFormat::Unknown;
}

u64 ArchiveWriter::entryCount() const noexcept {
    return state_ ? state_->entryCount : 0;
}

#define ARCT_WRITER_CHECK()                                                                                           \
    if (!state_) {                                                                                                     \
        return makeError(ErrorCode::InvalidState, "moved-from writer");                                               \
    }                                                                                                                  \
    if (auto usable_ = state_->checkUsable(); !usable_) {                                                              \
        return std::unexpected(usable_.error());                                                                       \
    }

Status ArchiveWriter::addFile(const std::filesystem::path& source, std::string_view archivePath,
                              const EntryOptions& options) {
    ARCT_WRITER_CHECK();
    return detail::guard([&]() -> Status {
        auto& st = *state_;
        std::string name = archivePath.empty() ? detail::pathToUtf8(source.filename()) : std::string(archivePath);
        auto path = st.preparePath(name, EntryType::File);
        if (!path) {
            return std::unexpected(path.error());
        }
        if (auto c = st.checkCancel(*path); !c) {
            return c;
        }
        std::error_code ec;
        const auto status = std::filesystem::status(source, ec);
        if (ec) {
            return std::unexpected(detail::errorFromStd(ec, "cannot stat source file", detail::pathToUtf8(source)));
        }
        if (!std::filesystem::is_regular_file(status)) {
            return makeError(ErrorCode::InvalidArgument, "source is not a regular file", detail::pathToUtf8(source));
        }
        auto in = FileInput::open(source);
        if (!in) {
            return std::unexpected(in.error());
        }
        const u64 size = (*in)->size();
        if (size > st.options.maxEntrySize) {
            return makeError(ErrorCode::LimitExceeded, "source exceeds WriterOptions::maxEntrySize",
                             detail::pathToUtf8(source));
        }
        if (options.sizeHint && *options.sizeHint != size) {
            return makeError(ErrorCode::InvalidArgument, "sizeHint differs from the file size", detail::pathToUtf8(source));
        }
        const auto mtime = std::filesystem::last_write_time(source, ec);
        auto entry = st.makeEntry(*path, EntryType::File, options, ec ? std::nullopt : detail::fileTimeToUnix(mtime),
                                  detail::sourcePermissions(status, false));
        if (!entry) {
            return std::unexpected(entry.error());
        }
        entry->size = size;
        if (st.canPrecompress(size)) {
            // 작은 파일은 통째로 읽어 Store 대체를 적용한다 (압축이 커지는 파일). 다 읽기 전에는 아무것도 쓰지 않는다.
            std::vector<std::byte> data(static_cast<usize>(size));
            u64 got = 0;
            while (got < size) {
                auto n = (*in)->read(ByteSpan(data).subspan(static_cast<usize>(got)));
                if (!n) {
                    Error e = n.error();
                    if (e.context.empty()) {
                        e.context = *path;
                    }
                    return std::unexpected(std::move(e));
                }
                if (*n == 0) {
                    break;
                }
                got += *n;
            }
            std::byte extra[1];
            auto more = (*in)->read(extra);
            if (!more) {
                return std::unexpected(more.error());
            }
            if (got != size || *more != 0) {
                return makeError(ErrorCode::InvalidArgument, "source size changed while reading", *path);
            }
            if (auto s = st.writeBufferedEntry(std::move(*entry), data); !s) {
                return s;
            }
            st.registerPath(*path, EntryType::File);
            return {};
        }
        if (auto s = st.writeStreamEntry(std::move(*entry), **in, size); !s) {
            return s;
        }
        st.registerPath(*path, EntryType::File);
        return {};
    });
}

Status ArchiveWriter::addDirectoryEntry(std::string_view archivePath, const EntryOptions& options) {
    ARCT_WRITER_CHECK();
    return detail::guard([&]() -> Status {
        auto& st = *state_;
        auto path = st.preparePath(archivePath, EntryType::Directory);
        if (!path) {
            return std::unexpected(path.error());
        }
        auto entry = st.makeEntry(*path, EntryType::Directory, options, std::nullopt, std::nullopt);
        if (!entry) {
            return std::unexpected(entry.error());
        }
        entry->size = 0;
        if (auto s = st.writer->beginEntry(*entry); !s) {
            return st.fail(s.error());
        }
        if (auto s = st.writer->endEntry(); !s) {
            return st.fail(s.error());
        }
        st.registerPath(*path, EntryType::Directory);
        return {};
    });
}

Status ArchiveWriter::addSymlink(std::string_view archivePath, std::string_view target, const EntryOptions& options) {
    ARCT_WRITER_CHECK();
    return detail::guard([&]() -> Status {
        auto& st = *state_;
        if (target.empty()) {
            return makeError(ErrorCode::InvalidArgument, "empty symlink target", std::string(archivePath));
        }
        if (!detail::isValidUtf8(target)) {
            return makeError(ErrorCode::EncodingError, "symlink target is not valid UTF-8", std::string(archivePath));
        }
        auto path = st.preparePath(archivePath, EntryType::Symlink);
        if (!path) {
            return std::unexpected(path.error());
        }
        auto entry = st.makeEntry(*path, EntryType::Symlink, options, std::nullopt, std::nullopt);
        if (!entry) {
            return std::unexpected(entry.error());
        }
        entry->linkTarget = std::string(target);
        entry->size = 0;
        if (auto s = st.writer->beginEntry(*entry); !s) {
            return st.fail(s.error());
        }
        if (auto s = st.writer->endEntry(); !s) {
            return st.fail(s.error());
        }
        st.registerPath(*path, EntryType::Symlink);
        return {};
    });
}

Status ArchiveWriter::addBuffer(std::string_view archivePath, ConstByteSpan data, const EntryOptions& options) {
    ARCT_WRITER_CHECK();
    return detail::guard([&]() -> Status {
        auto& st = *state_;
        auto path = st.preparePath(archivePath, EntryType::File);
        if (!path) {
            return std::unexpected(path.error());
        }
        if (auto c = st.checkCancel(*path); !c) {
            return c;
        }
        if (data.size() > st.options.maxEntrySize) {
            return makeError(ErrorCode::LimitExceeded, "buffer exceeds WriterOptions::maxEntrySize", *path);
        }
        if (options.sizeHint && *options.sizeHint != data.size()) {
            return makeError(ErrorCode::InvalidArgument, "sizeHint differs from the buffer size", *path);
        }
        auto entry = st.makeEntry(*path, EntryType::File, options, std::nullopt, std::nullopt);
        if (!entry) {
            return std::unexpected(entry.error());
        }
        entry->size = data.size();
        if (st.canPrecompress(data.size())) {
            if (auto s = st.writeBufferedEntry(std::move(*entry), data); !s) {
                return s;
            }
            st.registerPath(*path, EntryType::File);
            return {};
        }
        MemoryInput in(data);
        if (auto s = st.writeStreamEntry(std::move(*entry), in, data.size()); !s) {
            return s;
        }
        st.registerPath(*path, EntryType::File);
        return {};
    });
}

Status ArchiveWriter::addStream(std::string_view archivePath, InputStream& input, const EntryOptions& options) {
    ARCT_WRITER_CHECK();
    return detail::guard([&]() -> Status {
        auto& st = *state_;
        auto path = st.preparePath(archivePath, EntryType::File);
        if (!path) {
            return std::unexpected(path.error());
        }
        if (auto c = st.checkCancel(*path); !c) {
            return c;
        }
        if (options.sizeHint && *options.sizeHint > st.options.maxEntrySize) {
            return makeError(ErrorCode::LimitExceeded, "sizeHint exceeds WriterOptions::maxEntrySize", *path);
        }
        auto entry = st.makeEntry(*path, EntryType::File, options, std::nullopt, std::nullopt);
        if (!entry) {
            return std::unexpected(entry.error());
        }
        entry->size = options.sizeHint;
        if (auto s = st.writeStreamEntry(std::move(*entry), input, options.sizeHint); !s) {
            return s;
        }
        st.registerPath(*path, EntryType::File);
        return {};
    });
}

Result<std::unique_ptr<EntryWriteStream>> ArchiveWriter::openEntry(std::string_view archivePath,
                                                                   const EntryOptions& options) {
    ARCT_WRITER_CHECK();
    return detail::guard([&]() -> Result<std::unique_ptr<EntryWriteStream>> {
        auto& st = *state_;
        auto path = st.preparePath(archivePath, EntryType::File);
        if (!path) {
            return std::unexpected(path.error());
        }
        if (options.sizeHint && *options.sizeHint > st.options.maxEntrySize) {
            return makeError(ErrorCode::LimitExceeded, "sizeHint exceeds WriterOptions::maxEntrySize", *path);
        }
        auto entry = st.makeEntry(*path, EntryType::File, options, std::nullopt, std::nullopt);
        if (!entry) {
            return std::unexpected(entry.error());
        }
        entry->size = options.sizeHint;
        if (auto s = st.writer->beginEntry(*entry); !s) {
            return std::unexpected(st.fail(s.error()).error());
        }
        // 엔트리를 시작했으므로 경로를 지금 기록한다 (실패하면 writer 전체가 Failed)
        st.registerPath(*path, EntryType::File);
        st.phase = WriterPhase::EntryOpen;
        st.openPath = *path;
        st.openWritten = 0;
        st.openHint = options.sizeHint;
        ++st.generation;
        return std::make_unique<EntryWriteStream>(&st, st.generation);
    });
}

Status ArchiveWriter::addDirectory(const std::filesystem::path& sourceDirectory, std::string_view archivePrefix,
                                   bool recursive) {
    ARCT_WRITER_CHECK();
    return detail::guard([&]() -> Status {
        auto& st = *state_;
        std::error_code ec;
        if (!std::filesystem::is_directory(sourceDirectory, ec)) {
            return makeError(ErrorCode::InvalidArgument, "source is not a directory",
                             detail::pathToUtf8(sourceDirectory));
        }
        std::string prefix;
        if (!archivePrefix.empty()) {
            auto p = ArchivePath::normalize(archivePrefix);
            if (!p) {
                return std::unexpected(p.error());
            }
            prefix = std::move(*p);
        }

        struct Item {
            std::string archivePath;
            std::filesystem::path source;
            enum Kind { File, Dir, Link } kind;
        };
        std::vector<Item> items;
        auto collect = [&](auto&& self, const std::filesystem::path& dir, const std::string& rel) -> Status {
            std::filesystem::directory_iterator it(dir, std::filesystem::directory_options::none, ec);
            if (ec) {
                return std::unexpected(detail::errorFromStd(ec, "cannot list directory", detail::pathToUtf8(dir)));
            }
            for (const auto& de : it) {
                const auto sst = de.symlink_status(ec);
                if (ec) {
                    return std::unexpected(
                        detail::errorFromStd(ec, "cannot stat", detail::pathToUtf8(de.path())));
                }
                const std::string name = detail::pathToUtf8(de.path().filename());
                const std::string childRel = rel.empty() ? name : rel + "/" + name;
                const std::string arch = prefix.empty() ? childRel : prefix + "/" + childRel;
                if (std::filesystem::is_symlink(sst)) {
                    items.push_back({arch, de.path(), Item::Link});
                } else if (std::filesystem::is_directory(sst)) {
                    items.push_back({arch, de.path(), Item::Dir});
                    if (recursive) {
                        if (auto s = self(self, de.path(), childRel); !s) {
                            return s;
                        }
                    }
                } else if (std::filesystem::is_regular_file(sst)) {
                    items.push_back({arch, de.path(), Item::File});
                }
                // 장치 · FIFO · 소켓은 넣지 않는다
            }
            return {};
        };
        if (auto s = collect(collect, sourceDirectory, std::string{}); !s) {
            return s;
        }
        // 결정론적 순서: 경로 바이트 순 (디렉터리가 내용보다 먼저 온다 — "a" < "a/b")
        std::ranges::sort(items, [](const Item& a, const Item& b) { return a.archivePath < b.archivePath; });

        if (!prefix.empty() && !st.explicitDirs.contains(prefix)) {
            if (auto s = addDirectoryEntry(prefix); !s) {
                return s;
            }
        }
        for (const auto& item : items) {
            switch (item.kind) {
            case Item::Dir:
                if (auto s = addDirectoryEntry(item.archivePath); !s) {
                    return s;
                }
                break;
            case Item::File:
                if (auto s = addFile(item.source, item.archivePath); !s) {
                    return s;
                }
                break;
            case Item::Link: {
                if (!st.options.storeSymlinks) {
                    ++st.skippedSymlinks;
                    break;
                }
                auto target = std::filesystem::read_symlink(item.source, ec);
                if (ec) {
                    return std::unexpected(
                        detail::errorFromStd(ec, "cannot read symlink", detail::pathToUtf8(item.source)));
                }
                std::string t = detail::pathToUtf8(target);
                std::ranges::replace(t, '\\', '/');
                if (auto s = addSymlink(item.archivePath, t); !s) {
                    return s;
                }
                break;
            }
            }
        }
        return {};
    });
}

Result<ArchiveWriteSummary> ArchiveWriter::finish() {
    ARCT_WRITER_CHECK();
    return detail::guard([&]() -> Result<ArchiveWriteSummary> {
        auto& st = *state_;
        if (auto s = st.writer->finish(st.options.comment); !s) {
            return std::unexpected(st.fail(s.error()).error());
        }
        if (st.outer) {
            if (auto s = st.outer->finish(); !s) {
                return std::unexpected(st.fail(s.error()).error());
            }
        }
        ArchiveWriteSummary sum;
        sum.entryCount = st.entryCount;
        sum.totalUncompressedSize = st.totalSize;
        sum.archiveSize = st.sink->position();
        sum.skippedSymlinks = st.skippedSymlinks;
        sum.zip64 = st.writer->usedZip64();
        if (auto s = st.sink->flush(); !s) {
            return std::unexpected(st.fail(s.error()).error());
        }
        if (st.file) {
            if (auto s = st.file->close(); !s) {
                return std::unexpected(st.fail(s.error()).error());
            }
            st.file.reset();
            if (auto s = detail::commitFile(st.tempPath, st.target, st.options.overwrite); !s) {
                return std::unexpected(st.fail(s.error()).error());
            }
            st.tempPath.clear();
        }
        st.writer.reset();
        st.outer.reset();
        st.phase = WriterPhase::Finished;
        return sum;
    });
}

void ArchiveWriter::abort() noexcept {
    if (state_) {
        state_->abort();
    }
}

} // namespace archivoryta
