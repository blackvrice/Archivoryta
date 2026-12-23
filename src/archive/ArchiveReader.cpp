#include <archivoryta/archive/ArchiveReader.hpp>

#include <algorithm>
#include <array>

#include "archive/Internal.hpp"
#include "core/Internal.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

using detail::ReaderState;

namespace detail {
struct ReaderAccess {
    static ArchiveReader make(std::shared_ptr<ReaderState> st) { return ArchiveReader(std::move(st)); }
};
} // namespace detail

// ---- EntryReadStream ----------------------------------------------------------------

EntryReadStream::EntryReadStream(std::unique_ptr<detail::EntryStreamState> state) noexcept : state_(std::move(state)) {}
EntryReadStream::~EntryReadStream() = default;

const ArchiveEntryInfo& EntryReadStream::entry() const noexcept {
    return *state_->entry;
}

u64 EntryReadStream::bytesRead() const noexcept {
    return state_->produced;
}

std::optional<u64> EntryReadStream::remaining() const noexcept {
    const u64 size = state_->entry->uncompressedSize;
    return state_->produced <= size ? size - state_->produced : 0;
}

Result<usize> EntryReadStream::read(ByteSpan out) {
    auto& s = *state_;
    if (s.failed) {
        return makeError(ErrorCode::InvalidState, "entry stream failed earlier", s.entry->path);
    }
    if (s.done || out.empty()) {
        return usize{0};
    }
    auto fail = [&](Error e) -> Result<usize> {
        s.failed = true;
        if (e.context.empty()) {
            e.context = s.entry->path;
        }
        return std::unexpected(std::move(e));
    };
    // 선언보다 1 바이트 더 읽어 본다 (데이터가 선언보다 길면 손상)
    const u64 declared = s.entry->uncompressedSize;
    auto n = s.data->read(out);
    if (!n) {
        return fail(n.error());
    }
    if (*n == 0) {
        if (s.produced != declared) {
            return fail(Error{ErrorCode::CorruptedArchive,
                              "entry data is shorter than its declared size (" + std::to_string(s.produced) + " of " +
                                  std::to_string(declared) + ")",
                              {}, 0});
        }
        if (s.entry->crc32 && s.crc.value() != *s.entry->crc32) {
            return fail(Error{ErrorCode::ChecksumMismatch, "CRC-32 mismatch", {}, 0});
        }
        s.done = true;
        return usize{0};
    }
    s.produced += *n;
    if (s.produced > declared) {
        return fail(Error{ErrorCode::CorruptedArchive, "entry data is longer than its declared size", {}, 0});
    }
    if (s.produced > s.limits.maxEntrySize) {
        return fail(Error{ErrorCode::LimitExceeded, "entry exceeds maxEntrySize", {}, 0});
    }
    if (s.limits.maxCompressionRatio > 0.0 && s.produced > kMiB && s.entry->compressedSize != s.entry->uncompressedSize) {
        const double ratio = static_cast<double>(s.produced) / static_cast<double>(std::max<u64>(s.entry->compressedSize, 1));
        if (ratio > s.limits.maxCompressionRatio) {
            return fail(Error{ErrorCode::LimitExceeded, "entry compression ratio exceeds the limit (possible zip bomb)",
                              {}, 0});
        }
    }
    s.crc.update(out.first(*n));
    return n;
}

namespace detail {

std::unique_ptr<EntryReadStream> makeEntryStream(std::shared_ptr<const void> keepAlive, const ArchiveEntryInfo& entry,
                                                 std::unique_ptr<InputStream> owned, InputStream* data,
                                                 const ArchiveLimits& limits) {
    auto st = std::make_unique<EntryStreamState>();
    st->keepAlive = std::move(keepAlive);
    st->entry = &entry;
    st->owned = std::move(owned);
    st->data = st->owned ? st->owned.get() : data;
    st->limits = limits;
    return std::make_unique<EntryReadStream>(std::move(st));
}

bool isIntegrityIssue(ErrorCode code) noexcept {
    switch (code) {
    case ErrorCode::CorruptedArchive:
    case ErrorCode::TruncatedArchive:
    case ErrorCode::ChecksumMismatch:
    case ErrorCode::LimitExceeded:
    case ErrorCode::UnsupportedFeature:
    case ErrorCode::UnsafePath:
    case ErrorCode::EncodingError:
    case ErrorCode::CompressionError:
    case ErrorCode::DuplicateEntry: return true;
    default: return false;
    }
}

} // namespace detail

// ---- 열기 -------------------------------------------------------------------------

namespace {

Result<std::shared_ptr<ReaderState>> buildState(std::shared_ptr<RandomAccessInput> input, const ArchiveOptions& options,
                                                u64 nesting) {
    auto st = std::make_shared<ReaderState>();
    st->options = options;
    st->nesting = nesting;
    st->source = std::make_shared<detail::SharedSource>(std::move(input));

    ArchiveFormat format = options.format;
    if (format == ArchiveFormat::Unknown) {
        std::vector<std::byte> head(static_cast<usize>(std::min<u64>(st->source->size(), 64 * kKiB)));
        if (auto s = st->source->readExactAt(0, head); !s) {
            return std::unexpected(s.error());
        }
        const auto d = detectFormat(head);
        format = d.format;
        if (format == ArchiveFormat::Unknown && st->source->size() >= 22) {
            // 앞에 다른 데이터가 붙은 ZIP (자기 해제 실행 파일 등) — 끝 레코드로 확인
            auto z = detail::indexZip(st->source, options);
            if (z) {
                st->format = ArchiveFormat::Zip;
                st->entries = std::move(z->entries);
                st->locations = std::move(z->locations);
                st->metadata = std::move(z->metadata);
                st->backend = std::move(z->backend);
            }
        }
        if (format == ArchiveFormat::Unknown && !st->backend) {
            return makeError(ErrorCode::UnsupportedFormat,
                             d.evidence.empty() ? "unrecognized archive format" : std::string(d.evidence));
        }
    }
    if (!st->backend) {
        if (!ArchiveFormatRegistry::isSupported(format)) {
            return makeError(ErrorCode::UnsupportedFormat, "format not available in this build: " +
                                                               std::string(formatName(format)));
        }
        Result<detail::IndexResult> r = makeError(ErrorCode::UnsupportedFormat, "unknown format");
        switch (format) {
        case ArchiveFormat::Zip: r = detail::indexZip(st->source, options); break;
        case ArchiveFormat::Tar: r = detail::indexTar(st->source, ArchiveCompression::None, options); break;
        case ArchiveFormat::TarGzip: r = detail::indexTar(st->source, ArchiveCompression::Gzip, options); break;
        case ArchiveFormat::TarZstd: r = detail::indexTar(st->source, ArchiveCompression::Zstd, options); break;
        case ArchiveFormat::TarLz4: r = detail::indexTar(st->source, ArchiveCompression::Lz4, options); break;
        default: break;
        }
        if (!r) {
            return std::unexpected(r.error());
        }
        st->format = format;
        st->entries = std::move(r->entries);
        st->locations = std::move(r->locations);
        st->metadata = std::move(r->metadata);
        st->backend = std::move(r->backend);
    }

    // 색인 메모리 추정
    u64 memory = 0;
    for (const auto& e : st->entries) {
        memory += sizeof(ArchiveEntryInfo) + sizeof(detail::EntryLocation) + e.path.size() * 3 + e.rawPath.size() +
                  e.linkTarget.size() + e.comment.size() + 64;
    }
    if (memory > options.limits.maxMemoryUsage) {
        return makeError(ErrorCode::LimitExceeded, "archive index exceeds maxMemoryUsage", "maxMemoryUsage");
    }

    // 경로 색인 · 중복 · 디렉터리
    std::unordered_map<std::string, std::string> folded;
    auto& md = st->metadata;
    md.entryCount = st->entries.size();
    for (usize i = 0; i < st->entries.size(); ++i) {
        const auto& e = st->entries[i];
        switch (e.type) {
        case EntryType::File: ++md.fileCount; break;
        case EntryType::Directory: ++md.directoryCount; break;
        case EntryType::Symlink:
        case EntryType::Hardlink: ++md.linkCount; break;
        default: break;
        }
        md.totalUncompressedSize += e.uncompressedSize;
        md.totalCompressedSize += e.compressedSize;
        if (st->locations[i].unsafeName || e.path.empty()) {
            continue; // 이름 오류 · 루트 자신 ("./")
        }
        auto [it, inserted] = st->byPath.try_emplace(e.path, i);
        if (!inserted) {
            const auto& prev = st->entries[it->second];
            const bool bothDirs = prev.isDirectory() && e.isDirectory();
            if (!bothDirs && options.duplicates == DuplicatePolicy::Reject) {
                return makeError(ErrorCode::DuplicateEntry, "archive contains the same path twice", e.path);
            }
            it->second = i;
        }
        if (options.rejectCaseCollisions) {
            const std::string f = ArchivePath::foldCase(e.path);
            auto [fit, fnew] = folded.try_emplace(f, e.path);
            if (!fnew && fit->second != e.path) {
                return makeError(ErrorCode::DuplicateEntry, "paths differ only by case: " + fit->second, e.path);
            }
        }
        if (e.isDirectory()) {
            st->directories.insert(e.path);
        }
        for (std::string_view p = ArchivePath::parent(e.path); !p.empty(); p = ArchivePath::parent(p)) {
            if (!st->directories.insert(std::string(p)).second) {
                break;
            }
        }
    }
    // 파일이 디렉터리 자리에 있으면 (a 파일 + a/b) 구조 오류
    for (const auto& [path, idx] : st->byPath) {
        if (!st->entries[idx].isDirectory() && st->directories.contains(path)) {
            if (options.duplicates == DuplicatePolicy::Reject) {
                return makeError(ErrorCode::DuplicateEntry, "path is used as both a file and a directory", path);
            }
        }
    }
    return st;
}

Result<ArchiveReader> openWith(std::shared_ptr<RandomAccessInput> input, const ArchiveOptions& options, u64 nesting) {
    if (!input) {
        return makeError(ErrorCode::InvalidArgument, "null input");
    }
    auto st = detail::guard([&]() { return buildState(std::move(input), options, nesting); });
    if (!st) {
        return std::unexpected(st.error());
    }
    return detail::ReaderAccess::make(std::move(*st));
}

} // namespace

ArchiveReader::ArchiveReader(std::shared_ptr<ReaderState> state) noexcept : state_(std::move(state)) {}
ArchiveReader::ArchiveReader(ArchiveReader&&) noexcept = default;
ArchiveReader& ArchiveReader::operator=(ArchiveReader&&) noexcept = default;
ArchiveReader::~ArchiveReader() = default;

Result<ArchiveReader> ArchiveReader::open(const std::filesystem::path& path, const ArchiveOptions& options) {
    auto f = FileInput::open(path);
    if (!f) {
        return std::unexpected(f.error());
    }
    std::shared_ptr<RandomAccessInput> in(std::move(*f));
    return openWith(std::move(in), options, 0);
}

Result<ArchiveReader> ArchiveReader::openMemory(ConstByteSpan data, const ArchiveOptions& options) {
    return openWith(std::make_shared<MemoryInput>(data), options, 0);
}

Result<ArchiveReader> ArchiveReader::openMemory(std::vector<std::byte> data, const ArchiveOptions& options) {
    if (data.size() > options.limits.maxMemoryUsage) {
        return makeError(ErrorCode::LimitExceeded, "memory archive exceeds maxMemoryUsage", "maxMemoryUsage");
    }
    return openWith(std::make_shared<OwnedMemoryInput>(std::move(data)), options, 0);
}

Result<ArchiveReader> ArchiveReader::open(std::shared_ptr<RandomAccessInput> input, const ArchiveOptions& options) {
    return openWith(std::move(input), options, 0);
}

// ---- 조회 -------------------------------------------------------------------------

ArchiveFormat ArchiveReader::format() const noexcept {
    return state_->format;
}

bool ArchiveReader::randomAccess() const noexcept {
    return state_->backend->randomAccess();
}

const ArchiveOptions& ArchiveReader::options() const noexcept {
    return state_->options;
}

ArchiveMetadata ArchiveReader::metadata() const {
    return state_->metadata;
}

const std::vector<ArchiveEntryInfo>& ArchiveReader::entries() const noexcept {
    return state_->entries;
}

u64 ArchiveReader::nestingDepth() const noexcept {
    return state_->nesting;
}

namespace {
std::optional<std::string> normalizeQuery(std::string_view path, const ArchiveOptions& options) {
    PathPolicy p = options.pathPolicy;
    p.portableNames = false; // 조회는 이미 색인된 이름과 비교만 한다
    p.maxPathLength = kUnlimited;
    p.maxPathDepth = kUnlimited;
    auto n = ArchivePath::normalize(path, p);
    if (!n) {
        return std::nullopt;
    }
    return std::move(*n);
}
} // namespace

const ArchiveEntryInfo* ArchiveReader::find(std::string_view path) const {
    auto n = normalizeQuery(path, state_->options);
    if (!n) {
        return nullptr;
    }
    auto it = state_->byPath.find(*n);
    return it == state_->byPath.end() ? nullptr : &state_->entries[it->second];
}

bool ArchiveReader::exists(std::string_view path) const {
    auto n = normalizeQuery(path, state_->options);
    if (!n) {
        return false;
    }
    return state_->byPath.contains(*n) || state_->directories.contains(*n);
}

bool ArchiveReader::isDirectory(std::string_view path) const {
    auto n = normalizeQuery(path, state_->options);
    return n && state_->directories.contains(*n);
}

std::vector<const ArchiveEntryInfo*> ArchiveReader::list(std::string_view directory, bool recursive) const {
    std::vector<const ArchiveEntryInfo*> out;
    std::string dir;
    if (!directory.empty() && directory != "/" && directory != ".") {
        auto n = normalizeQuery(directory, state_->options);
        if (!n) {
            return out;
        }
        dir = std::move(*n);
    }
    for (usize i = 0; i < state_->entries.size(); ++i) {
        const auto& e = state_->entries[i];
        if (state_->locations[i].unsafeName) {
            continue;
        }
        auto it = state_->byPath.find(e.path);
        if (it == state_->byPath.end() || it->second != i) {
            continue; // 덮인 중복
        }
        if (ArchivePath::isWithin(e.path, dir, recursive)) {
            out.push_back(&e);
        }
    }
    return out;
}

std::vector<const ArchiveEntryInfo*> ArchiveReader::search(std::string_view pattern) const {
    std::vector<const ArchiveEntryInfo*> out;
    for (usize i = 0; i < state_->entries.size(); ++i) {
        const auto& e = state_->entries[i];
        if (!state_->locations[i].unsafeName && globMatch(pattern, e.path)) {
            out.push_back(&e);
        }
    }
    return out;
}

// ---- 읽기 -------------------------------------------------------------------------

Result<std::unique_ptr<EntryReadStream>> ArchiveReader::openEntry(const ArchiveEntryInfo& entry) const {
    const auto& entries = state_->entries;
    if (entries.empty() || &entry < entries.data() || &entry >= entries.data() + entries.size()) {
        if (entry.path.empty()) {
            return makeError(ErrorCode::InvalidArgument, "entry does not belong to this archive");
        }
        return openEntry(entry.path);
    }
    const usize i = static_cast<usize>(&entry - entries.data());
    const auto& loc = state_->locations[i];
    if (loc.unsafeName) {
        return makeError(ErrorCode::UnsafePath, "entry has an unsafe name: " + loc.nameError, entry.rawPath);
    }
    if (entry.isDirectory()) {
        return makeError(ErrorCode::InvalidArgument, "entry is a directory", entry.path);
    }
    if (entry.isLink() || entry.type == EntryType::Other) {
        return makeError(ErrorCode::InvalidArgument, "entry is not a regular file", entry.path);
    }
    if (entry.uncompressedSize > state_->options.limits.maxEntrySize) {
        return makeError(ErrorCode::LimitExceeded, "entry exceeds maxEntrySize", entry.path);
    }
    return detail::guard([&]() -> Result<std::unique_ptr<EntryReadStream>> {
        auto data = state_->backend->openData(entry, loc);
        if (!data) {
            Error e = data.error();
            if (e.context.empty()) {
                e.context = entry.path;
            }
            return std::unexpected(std::move(e));
        }
        return detail::makeEntryStream(state_, entry, std::move(*data), nullptr, state_->options.limits);
    });
}

Result<std::unique_ptr<EntryReadStream>> ArchiveReader::openEntry(std::string_view path) const {
    const ArchiveEntryInfo* e = find(path);
    if (!e) {
        return makeError(ErrorCode::NotFound, "entry not found", std::string(path));
    }
    return openEntry(*e);
}

Result<std::vector<std::byte>> ArchiveReader::readEntry(std::string_view path) const {
    auto s = openEntry(path);
    if (!s) {
        return std::unexpected(s.error());
    }
    const auto& limits = state_->options.limits;
    if ((*s)->entry().uncompressedSize > limits.maxMemoryUsage) {
        return makeError(ErrorCode::LimitExceeded, "entry larger than maxMemoryUsage", std::string(path));
    }
    return readAll(**s, std::min(limits.maxMemoryUsage, limits.maxEntrySize));
}

Result<u64> ArchiveReader::readEntryInto(std::string_view path, ByteSpan out) const {
    auto s = openEntry(path);
    if (!s) {
        return std::unexpected(s.error());
    }
    if ((*s)->entry().uncompressedSize > out.size()) {
        return makeError(ErrorCode::BufferTooSmall,
                         "entry needs " + std::to_string((*s)->entry().uncompressedSize) + " bytes", std::string(path));
    }
    u64 total = 0;
    for (;;) {
        std::array<std::byte, 1> probe{};
        ByteSpan target = total < out.size() ? out.subspan(static_cast<usize>(total)) : ByteSpan(probe);
        auto n = (*s)->read(target);
        if (!n) {
            return std::unexpected(n.error());
        }
        if (*n == 0) {
            return total;
        }
        if (total >= out.size()) {
            return makeError(ErrorCode::CorruptedArchive, "entry data is longer than its declared size",
                             std::string(path));
        }
        total += *n;
    }
}

Result<ArchiveReader> ArchiveReader::openNested(std::string_view path, const ArchiveOptions& options) const {
    const u64 depth = state_->nesting + 1;
    if (depth > options.limits.maxNestingDepth || depth > state_->options.limits.maxNestingDepth) {
        return makeError(ErrorCode::LimitExceeded, "nested archive depth exceeds maxNestingDepth", std::string(path));
    }
    auto data = readEntry(path);
    if (!data) {
        return std::unexpected(data.error());
    }
    return openWith(std::make_shared<OwnedMemoryInput>(std::move(*data)), options, depth);
}

// ---- 추출 · 검증 -------------------------------------------------------------------

Result<ExtractSummary> ArchiveReader::extractEntry(std::string_view path, const std::filesystem::path& destination,
                                                   const ExtractOptions& options) const {
    return detail::guard([&]() -> Result<ExtractSummary> {
        const ArchiveEntryInfo* e = find(path);
        if (!e) {
            if (isDirectory(path)) {
                return makeError(ErrorCode::InvalidArgument,
                                 "implicit directory has no entry — use extractAll with includePatterns",
                                 std::string(path));
            }
            return makeError(ErrorCode::NotFound, "entry not found", std::string(path));
        }
        auto ex = detail::Extractor::create(destination, options, state_->options);
        if (!ex) {
            return std::unexpected(ex.error());
        }
        const usize i = static_cast<usize>(e - state_->entries.data());
        std::unique_ptr<EntryReadStream> data;
        if (e->isFile() && e->supported) {
            auto s = openEntry(*e);
            if (!s) {
                return std::unexpected(s.error());
            }
            data = std::move(*s);
        }
        if (auto s = (*ex)->extract(*e, data.get(), &state_->locations[i], 1); !s) {
            return std::unexpected(s.error());
        }
        if (auto s = (*ex)->finish(); !s) {
            return std::unexpected(s.error());
        }
        return (*ex)->takeSummary();
    });
}

Result<ExtractSummary> ArchiveReader::extractAll(const std::filesystem::path& destination,
                                                 const ExtractOptions& options) const {
    return detail::guard([&]() -> Result<ExtractSummary> {
        auto ex = detail::Extractor::create(destination, options, state_->options);
        if (!ex) {
            return std::unexpected(ex.error());
        }
        auto& st = *state_;
        // 덮인 중복 (KeepLast) 은 건너뛴다
        std::vector<bool> winner(st.entries.size(), false);
        std::vector<const ArchiveEntryInfo*> plan;
        for (usize i = 0; i < st.entries.size(); ++i) {
            const auto& e = st.entries[i];
            if (st.locations[i].unsafeName) {
                winner[i] = true; // 추출 시 오류로 보고된다
                continue;
            }
            auto it = st.byPath.find(e.path);
            winner[i] = it != st.byPath.end() && (it->second == i || e.isDirectory());
            if (winner[i] && (*ex)->selected(e)) {
                plan.push_back(&e);
            }
        }
        if (auto s = (*ex)->precheck(plan); !s) {
            return std::unexpected(s.error());
        }
        const u64 total = plan.size();
        auto scan = st.backend->scan(st.entries, st.locations, [&](usize i, InputStream* data) -> Status {
            if (!winner[i]) {
                return {};
            }
            const auto& e = st.entries[i];
            std::unique_ptr<EntryReadStream> verified;
            if (data && e.isFile() && e.supported && !st.locations[i].unsafeName && (*ex)->selected(e)) {
                verified = detail::makeEntryStream(state_, e, nullptr, data, st.options.limits);
            }
            return (*ex)->extract(e, verified.get(), &st.locations[i], total);
        });
        if (!scan) {
            return std::unexpected(scan.error());
        }
        if (auto s = (*ex)->finish(); !s) {
            return std::unexpected(s.error());
        }
        return (*ex)->takeSummary();
    });
}

Result<VerifyReport> ArchiveReader::verify(const VerifyOptions& options) const {
    return detail::guard([&]() -> Result<VerifyReport> {
        VerifyReport report;
        auto& st = *state_;
        std::vector<std::byte> buffer(64 * 1024);
        u64 done = 0;
        auto issue = [&](const std::string& entry, const Error& e) {
            report.issues.push_back(VerifyIssue{entry, e.code, e.message});
        };
        auto scan = st.backend->scan(st.entries, st.locations, [&](usize i, InputStream* data) -> Status {
            const auto& e = st.entries[i];
            const auto& loc = st.locations[i];
            const std::string name = e.path.empty() ? e.rawPath : e.path;
            if (options.cancel && options.cancel->isCancelled()) {
                return makeError(ErrorCode::Cancelled, "verification cancelled");
            }
            if (options.progress) {
                Progress p{name, done, st.entries.size(), report.bytesChecked, st.metadata.totalUncompressedSize};
                if (!options.progress(p)) {
                    return makeError(ErrorCode::Cancelled, "verification cancelled by progress callback");
                }
            }
            ++done;
            ++report.entriesChecked;
            if (loc.unsafeName) {
                issue(name, Error{ErrorCode::UnsafePath, loc.nameError, {}, 0});
                return {};
            }
            if (!e.supported) {
                issue(name, Error{ErrorCode::UnsupportedFeature,
                                  e.encrypted ? "encrypted entry cannot be verified"
                                              : "entry uses an unsupported method (" +
                                                    std::to_string(e.formatMethod) + ")",
                                  {}, 0});
                return {};
            }
            if (auto s = st.backend->verifyEntryStructure(e, loc); !s) {
                if (!detail::isIntegrityIssue(s.error().code)) {
                    return s;
                }
                issue(name, s.error());
                return {};
            }
            if (!options.checkData || !data || !e.isFile()) {
                return {};
            }
            auto stream = detail::makeEntryStream(state_, e, nullptr, data, st.options.limits);
            for (;;) {
                auto n = stream->read(buffer);
                if (!n) {
                    if (!detail::isIntegrityIssue(n.error().code)) {
                        return std::unexpected(n.error());
                    }
                    issue(name, n.error());
                    // 순차 (압축 TAR) 스캔은 손상 뒤 이어갈 수 없다 — 스캔이 다음 헤더에서 오류를 낸다
                    return st.backend->randomAccess() ? Status{} : Status(std::unexpected(n.error()));
                }
                if (*n == 0) {
                    break;
                }
                report.bytesChecked += *n;
                if (options.cancel && options.cancel->isCancelled()) {
                    return makeError(ErrorCode::Cancelled, "verification cancelled");
                }
            }
            return {};
        });
        if (!scan) {
            if (!detail::isIntegrityIssue(scan.error().code)) {
                return std::unexpected(scan.error());
            }
            if (report.issues.empty() || report.issues.back().message != scan.error().message) {
                issue(scan.error().context, scan.error());
            }
        }
        return report;
    });
}

} // namespace archivoryta
