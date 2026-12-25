// 순차 아카이브 읽기 — 탐색 불가능한 입력 (TAR 계열).
#include <archivoryta/archive/ArchiveStreamReader.hpp>
#include <archivoryta/archive/ArchiveReader.hpp>

#include <algorithm>
#include <cstring>
#include <unordered_set>

#include "archive/Internal.hpp"
#include "compression/CompressionAdapter.hpp"
#include "core/Internal.hpp"
#include "format/tar/TarHeader.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

namespace detail {

namespace {

// 감지에 쓴 앞부분을 먼저 돌려주고 이어서 원본을 읽는다
class ReplayInput final : public InputStream {
public:
    ReplayInput(InputStream& inner, std::vector<std::byte> head) noexcept : inner_(inner), head_(std::move(head)) {}
    Result<usize> read(ByteSpan out) override {
        if (pos_ < head_.size()) {
            const usize n = std::min(out.size(), head_.size() - pos_);
            if (n != 0) {
                std::memcpy(out.data(), head_.data() + pos_, n);
            }
            pos_ += n;
            return n;
        }
        return inner_.read(out);
    }

private:
    InputStream& inner_;
    std::vector<std::byte> head_;
    usize pos_ = 0;
};

class CountingShared final : public InputStream {
public:
    explicit CountingShared(std::shared_ptr<CountingInput> c) noexcept : c_(std::move(c)) {}
    Result<usize> read(ByteSpan out) override { return c_->read(out); }

private:
    std::shared_ptr<CountingInput> c_;
};

// 현재 엔트리 데이터 — 파서가 헤더 크기 · 잘림을 검증한다. 오류 뒤에는 계속 실패
class StreamEntryData final : public InputStream {
public:
    explicit StreamEntryData(StreamReaderState& st) noexcept : st_(st) {}
    Result<usize> read(ByteSpan out) override;
    std::optional<u64> remaining() const noexcept override;

private:
    StreamReaderState& st_;
};

} // namespace

struct StreamReaderState {
    ArchiveOptions options;
    ArchiveFormat format = ArchiveFormat::Unknown;
    std::unique_ptr<InputStream> ownedInput;
    std::unique_ptr<ReplayInput> replay;
    std::shared_ptr<CountingInput> counted;
    std::unique_ptr<InputStream> decoded;   // RatioGuardInput (압축) — 압축 없으면 nullptr
    std::unique_ptr<TarParser> parser;
    // 순차 ZIP 스트림 읽기 상태 (v0.2.0)
    std::optional<ArchiveReader> zipReader;
    usize zipIndex = 0;
    std::unique_ptr<EntryReadStream> zipEntryStream;
    std::optional<ArchiveEntryInfo> current;
    std::unordered_set<std::string> seen;
    std::unique_ptr<StreamEntryData> data;
    bool currentUnsafe = false;
    std::string currentNameError;
    bool failed = false;
    bool ended = false;
};

Result<usize> StreamEntryData::read(ByteSpan out) {
    if (st_.failed) {
        return makeError(ErrorCode::InvalidState, "archive stream failed earlier");
    }
    if (!st_.current || !st_.current->isFile() || st_.currentUnsafe || !st_.current->supported) {
        return usize{0};
    }
    if (st_.zipReader) {
        if (!st_.zipEntryStream) return usize{0};
        auto n = st_.zipEntryStream->read(out);
        if (!n) {
            st_.failed = true;
            return std::unexpected(n.error());
        }
        return n;
    }
    auto n = st_.parser->readData(out);
    if (!n) {
        st_.failed = true;
        Error e = n.error();
        if (e.context.empty()) {
            e.context = st_.current->path;
        }
        return std::unexpected(std::move(e));
    }
    return n;
}

std::optional<u64> StreamEntryData::remaining() const noexcept {
    if (st_.zipReader) {
        return st_.zipEntryStream ? st_.zipEntryStream->remaining() : std::optional<u64>(0);
    }
    return st_.parser ? std::optional<u64>(st_.parser->dataRemaining()) : std::nullopt;
}

} // namespace detail

using detail::StreamReaderState;

namespace {

Result<std::unique_ptr<StreamReaderState>> openState(std::unique_ptr<StreamReaderState> st, InputStream& input) {
    auto& o = st->options;
    // 앞부분으로 감지 (압축 해제 후 TAR 헤더까지 확인)
    std::vector<std::byte> head(64 * kKiB);
    usize got = 0;
    while (got < head.size()) {
        auto n = input.read(ByteSpan(head).subspan(got));
        if (!n) {
            return std::unexpected(n.error());
        }
        if (*n == 0) {
            break;
        }
        got += *n;
    }
    head.resize(got);
    ArchiveFormat format = o.format;
    if (format == ArchiveFormat::Unknown) {
        const auto d = detectFormat(head);
        format = d.format;
        if (format == ArchiveFormat::Unknown) {
            return makeError(ErrorCode::UnsupportedFormat,
                             d.evidence.empty() ? "unrecognized archive format" : std::string(d.evidence));
        }
    }
    ArchiveCompression outer = ArchiveCompression::None;
    switch (format) {
    case ArchiveFormat::Tar: break;
    case ArchiveFormat::TarGzip: outer = ArchiveCompression::Gzip; break;
    case ArchiveFormat::TarZstd: outer = ArchiveCompression::Zstd; break;
    case ArchiveFormat::TarLz4: outer = ArchiveCompression::Lz4; break;
    case ArchiveFormat::Zip: {
        // v0.2.0: 순차 ZIP 스트림 읽기 (maxMemoryUsage 한도 내에서 전체 스트림을 버퍼링 후 중앙 디렉터리 색인)
        if (!ArchiveFormatRegistry::isSupported(format)) {
            return makeError(ErrorCode::UnsupportedFormat, "ZIP format not available in this build");
        }
        std::vector<std::byte> all = std::move(head);
        const u64 memLimit = o.limits.maxMemoryUsage;
        std::vector<std::byte> chunk(64 * kKiB);
        for (;;) {
            auto n = input.read(chunk);
            if (!n) return std::unexpected(n.error());
            if (*n == 0) break;
            if (memLimit != kUnlimited && all.size() + *n > memLimit) {
                return makeError(ErrorCode::LimitExceeded, "sequential ZIP stream exceeds maxMemoryUsage");
            }
            all.insert(all.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(*n));
        }
        auto zr = ArchiveReader::openMemory(std::move(all), o);
        if (!zr) return std::unexpected(zr.error());
        st->format = ArchiveFormat::Zip;
        st->zipReader = std::move(*zr);
        st->zipIndex = 0;
        st->data = std::make_unique<detail::StreamEntryData>(*st);
        return st;
    }
    default: return makeError(ErrorCode::UnsupportedFormat, "format cannot be read as a stream");
    }
    if (!ArchiveFormatRegistry::isSupported(format)) {
        return makeError(ErrorCode::UnsupportedFormat, "format not available in this build: " +
                                                           std::string(formatName(format)));
    }
    st->format = format;
    st->replay = std::make_unique<detail::ReplayInput>(input, std::move(head));
    InputStream* tarBytes = st->replay.get();
    if (outer != ArchiveCompression::None) {
        st->counted = std::make_shared<detail::CountingInput>(*st->replay);
        auto dec = detail::makeDecompressingInput(std::make_unique<detail::CountingShared>(st->counted), outer);
        if (!dec) {
            return std::unexpected(dec.error());
        }
        st->decoded = std::make_unique<detail::RatioGuardInput>(std::move(*dec), st->counted, o.limits);
        tarBytes = st->decoded.get();
    }
    st->parser = std::make_unique<detail::TarParser>(*tarBytes, st->options);
    st->data = std::make_unique<detail::StreamEntryData>(*st);
    return st;
}

} // namespace

ArchiveStreamReader::ArchiveStreamReader(std::unique_ptr<StreamReaderState> state) noexcept
    : state_(std::move(state)) {}
ArchiveStreamReader::ArchiveStreamReader(ArchiveStreamReader&&) noexcept = default;
ArchiveStreamReader& ArchiveStreamReader::operator=(ArchiveStreamReader&&) noexcept = default;
ArchiveStreamReader::~ArchiveStreamReader() = default;

Result<ArchiveStreamReader> ArchiveStreamReader::open(std::unique_ptr<InputStream> input, const ArchiveOptions& options) {
    if (!input) {
        return makeError(ErrorCode::InvalidArgument, "null input");
    }
    return detail::guard([&]() -> Result<ArchiveStreamReader> {
        auto st = std::make_unique<StreamReaderState>();
        st->options = options;
        st->ownedInput = std::move(input);
        InputStream& in = *st->ownedInput;
        auto r = openState(std::move(st), in);
        if (!r) {
            return std::unexpected(r.error());
        }
        return ArchiveStreamReader(std::move(*r));
    });
}

Result<ArchiveStreamReader> ArchiveStreamReader::open(InputStream& input, const ArchiveOptions& options) {
    return detail::guard([&]() -> Result<ArchiveStreamReader> {
        auto st = std::make_unique<StreamReaderState>();
        st->options = options;
        auto r = openState(std::move(st), input);
        if (!r) {
            return std::unexpected(r.error());
        }
        return ArchiveStreamReader(std::move(*r));
    });
}

ArchiveFormat ArchiveStreamReader::format() const noexcept {
    return state_->format;
}

Result<const ArchiveEntryInfo*> ArchiveStreamReader::next() {
    auto& st = *state_;
    if (st.failed) {
        return makeError(ErrorCode::InvalidState, "archive stream failed earlier");
    }
    if (st.ended) {
        return static_cast<const ArchiveEntryInfo*>(nullptr);
    }
    if (st.zipReader) {
        st.zipEntryStream.reset();
        const auto& entries = st.zipReader->entries();
        if (st.zipIndex >= entries.size()) {
            st.ended = true;
            st.current.reset();
            return static_cast<const ArchiveEntryInfo*>(nullptr);
        }
        st.current = entries[st.zipIndex++];
        st.currentUnsafe = st.current->path.empty();
        st.currentNameError.clear();
        if (st.current->isFile() && !st.currentUnsafe && st.current->supported) {
            auto es = st.zipReader->openEntry(st.current->path);
            if (!es) {
                st.failed = true;
                return std::unexpected(es.error());
            }
            st.zipEntryStream = std::move(*es);
        }
        return &*st.current;
    }
    auto e = detail::guard([&]() { return st.parser->next(); });
    if (!e) {
        st.failed = true;
        return std::unexpected(e.error());
    }
    if (!*e) {
        st.ended = true;
        st.current.reset();
        return static_cast<const ArchiveEntryInfo*>(nullptr);
    }
    auto& entry = **e;
    st.currentUnsafe = entry.unsafeName;
    st.currentNameError = entry.nameError;
    if (!entry.unsafeName) {
        const bool dir = entry.info.isDirectory();
        // 디렉터리 중복은 무해 — 파일 중복은 정책대로
        if (!st.seen.insert(entry.info.path).second && !dir &&
            st.options.duplicates == DuplicatePolicy::Reject) {
            st.failed = true;
            return makeError(ErrorCode::DuplicateEntry, "archive contains the same path twice", entry.info.path);
        }
    }
    st.current = std::move(entry.info);
    return &*st.current;
}

InputStream& ArchiveStreamReader::entryData() noexcept {
    return *state_->data;
}

Result<ExtractSummary> ArchiveStreamReader::extractAll(const std::filesystem::path& destination,
                                                       const ExtractOptions& options) {
    return detail::guard([&]() -> Result<ExtractSummary> {
        auto ex = detail::Extractor::create(destination, options, state_->options);
        if (!ex) {
            return std::unexpected(ex.error());
        }
        for (;;) {
            auto e = next();
            if (!e) {
                return std::unexpected(e.error());
            }
            if (!*e) {
                break;
            }
            const ArchiveEntryInfo& info = **e;
            detail::EntryLocation loc;
            loc.unsafeName = state_->currentUnsafe;
            loc.nameError = state_->currentNameError;
            if (auto s = (*ex)->extract(info, info.isFile() ? state_->data.get() : nullptr, &loc, 0); !s) {
                state_->failed = true;
                return std::unexpected(s.error());
            }
        }
        if (auto s = (*ex)->finish(); !s) {
            return std::unexpected(s.error());
        }
        return (*ex)->takeSummary();
    });
}

} // namespace archivoryta
