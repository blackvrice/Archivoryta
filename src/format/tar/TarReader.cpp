// TAR 읽기 — 압축 없는 TAR (탐색 가능: 헤더만 훑어 색인 → 임의 접근) 과 TAR.GZ/ZST/LZ4 (한 번 해제하며 색인 → 순차).
#include "compression/CompressionAdapter.hpp"
#include "core/Internal.hpp"
#include "format/Backend.hpp"
#include "format/tar/TarHeader.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

namespace {

// 앞에서부터 해제한 TAR 스트림 (소유 체인)
struct DecodedTar {
    std::unique_ptr<RangeInput> raw;
    std::shared_ptr<CountingInput> counted;
    std::unique_ptr<InputStream> decoded; // RatioGuardInput
};

class CountingAdapter final : public InputStream {
public:
    explicit CountingAdapter(std::shared_ptr<CountingInput> c) noexcept : c_(std::move(c)) {}
    Result<usize> read(ByteSpan out) override { return c_->read(out); }

private:
    std::shared_ptr<CountingInput> c_;
};

Result<DecodedTar> openDecoded(const std::shared_ptr<SharedSource>& src, ArchiveCompression outer,
                               const ArchiveLimits& limits) {
    DecodedTar t;
    t.raw = std::make_unique<RangeInput>(src, 0, src->size());
    t.counted = std::make_shared<CountingInput>(*t.raw);
    auto dec = makeDecompressingInput(std::make_unique<CountingAdapter>(t.counted), outer);
    if (!dec) {
        return std::unexpected(dec.error());
    }
    t.decoded = std::make_unique<RatioGuardInput>(std::move(*dec), t.counted, limits);
    return t;
}

// TAR 엔트리 데이터 (파서에서 읽는다)
class ParserDataInput final : public InputStream {
public:
    explicit ParserDataInput(TarParser& p) noexcept : p_(p) {}
    Result<usize> read(ByteSpan out) override { return p_.readData(out); }
    std::optional<u64> remaining() const noexcept override { return p_.dataRemaining(); }

private:
    TarParser& p_;
};

// 압축 TAR 에서 엔트리 하나: 처음부터 해제해 데이터 위치까지 버린 뒤 그 크기만큼
class SkipToEntryInput final : public InputStream {
public:
    SkipToEntryInput(DecodedTar chain, u64 length) noexcept : chain_(std::move(chain)), remaining_(length) {}
    Result<usize> read(ByteSpan out) override {
        if (remaining_ == 0 || out.empty()) {
            return usize{0};
        }
        const usize want = static_cast<usize>(std::min<u64>(out.size(), remaining_));
        auto n = chain_.decoded->read(out.first(want));
        if (!n) {
            return n;
        }
        if (*n == 0) {
            return makeError(ErrorCode::TruncatedArchive, "tar archive ends inside entry data");
        }
        remaining_ -= *n;
        return n;
    }
    std::optional<u64> remaining() const noexcept override { return remaining_; }

private:
    DecodedTar chain_;
    u64 remaining_;
};

Status discard(InputStream& in, u64 bytes) {
    std::vector<std::byte> buf(64 * 1024);
    while (bytes > 0) {
        const usize want = static_cast<usize>(std::min<u64>(bytes, buf.size()));
        auto n = in.read(ByteSpan(buf.data(), want));
        if (!n) {
            return std::unexpected(n.error());
        }
        if (*n == 0) {
            return makeError(ErrorCode::TruncatedArchive, "tar archive ends early");
        }
        bytes -= *n;
    }
    return {};
}

class TarRandomBackend final : public ReaderBackend {
public:
    explicit TarRandomBackend(std::shared_ptr<SharedSource> src) noexcept : src_(std::move(src)) {}
    bool randomAccess() const noexcept override { return true; }
    Result<std::unique_ptr<InputStream>> openData(const ArchiveEntryInfo& entry,
                                                  const EntryLocation& loc) override {
        if (!entry.supported) {
            return makeError(ErrorCode::UnsupportedFeature, "unsupported tar entry type", entry.path);
        }
        return std::unique_ptr<InputStream>(std::make_unique<RangeInput>(src_, loc.dataOffset, entry.uncompressedSize));
    }

private:
    std::shared_ptr<SharedSource> src_;
};

class TarCompressedBackend final : public ReaderBackend {
public:
    TarCompressedBackend(std::shared_ptr<SharedSource> src, ArchiveCompression outer, const ArchiveOptions& options)
        : src_(std::move(src)), outer_(outer), options_(options) {}
    bool randomAccess() const noexcept override { return false; }

    Result<std::unique_ptr<InputStream>> openData(const ArchiveEntryInfo& entry,
                                                  const EntryLocation& loc) override {
        if (!entry.supported) {
            return makeError(ErrorCode::UnsupportedFeature, "unsupported tar entry type", entry.path);
        }
        auto chain = openDecoded(src_, outer_, options_.limits);
        if (!chain) {
            return std::unexpected(chain.error());
        }
        if (auto s = discard(*chain->decoded, loc.dataOffset); !s) {
            return std::unexpected(s.error());
        }
        return std::unique_ptr<InputStream>(std::make_unique<SkipToEntryInput>(std::move(*chain),
                                                                                entry.uncompressedSize));
    }

    Status scan(const std::vector<ArchiveEntryInfo>& entries, const std::vector<EntryLocation>& locations,
                const ScanCallback& callback) override {
        (void)locations;
        auto chain = openDecoded(src_, outer_, options_.limits);
        if (!chain) {
            return std::unexpected(chain.error());
        }
        TarParser parser(*chain->decoded, options_);
        ParserDataInput data(parser);
        for (usize i = 0;; ++i) {
            auto e = parser.next();
            if (!e) {
                return std::unexpected(e.error());
            }
            if (!*e) {
                if (i != entries.size()) {
                    return makeError(ErrorCode::CorruptedArchive, "tar archive changed between passes");
                }
                return {};
            }
            if (i >= entries.size() || (*e)->info.path != entries[i].path) {
                return makeError(ErrorCode::CorruptedArchive, "tar archive changed between passes");
            }
            if (auto s = callback(i, entries[i].isFile() ? &data : nullptr); !s) {
                return s;
            }
        }
    }

private:
    std::shared_ptr<SharedSource> src_;
    ArchiveCompression outer_;
    ArchiveOptions options_;
};

} // namespace

Result<IndexResult> indexTar(std::shared_ptr<SharedSource> src, ArchiveCompression outer,
                             const ArchiveOptions& options) {
    IndexResult r;
    r.metadata.archiveSize = src->size();
    switch (outer) {
    case ArchiveCompression::None: r.metadata.format = ArchiveFormat::Tar; break;
    case ArchiveCompression::Gzip: r.metadata.format = ArchiveFormat::TarGzip; break;
    case ArchiveCompression::Zstd: r.metadata.format = ArchiveFormat::TarZstd; break;
    case ArchiveCompression::Lz4: r.metadata.format = ArchiveFormat::TarLz4; break;
    default: return makeError(ErrorCode::UnsupportedFormat, "tar cannot be wrapped in this compression");
    }

    auto collect = [&](TarParser& parser) -> Status {
        for (;;) {
            auto e = parser.next();
            if (!e) {
                return std::unexpected(e.error());
            }
            if (!*e) {
                return {};
            }
            EntryLocation loc;
            loc.headerOffset = (*e)->headerOffset;
            loc.dataOffset = (*e)->dataOffset;
            loc.unsafeName = (*e)->unsafeName;
            loc.nameError = (*e)->nameError;
            r.entries.push_back(std::move((*e)->info));
            r.locations.push_back(std::move(loc));
        }
    };

    if (outer == ArchiveCompression::None) {
        RangeInput in(src, 0, src->size());
        TarParser parser(in, options, &in);
        if (auto s = collect(parser); !s) {
            return std::unexpected(s.error());
        }
        r.backend = std::make_unique<TarRandomBackend>(src);
    } else {
        auto chain = openDecoded(src, outer, options.limits);
        if (!chain) {
            return std::unexpected(chain.error());
        }
        TarParser parser(*chain->decoded, options);
        if (auto s = collect(parser); !s) {
            return std::unexpected(s.error());
        }
        // 0 블록 뒤 남은 데이터까지 해제해 압축 스트림 전체 (체크섬 포함) 를 검증한다
        if (auto s = discard(*chain->decoded, 0); !s) {
            return std::unexpected(s.error());
        }
        std::vector<std::byte> sink(64 * 1024);
        for (;;) {
            auto n = chain->decoded->read(sink);
            if (!n) {
                return std::unexpected(n.error());
            }
            if (*n == 0) {
                break;
            }
        }
        r.backend = std::make_unique<TarCompressedBackend>(src, outer, options);
    }
    return r;
}

} // namespace archivoryta::detail
