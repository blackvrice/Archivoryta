#include <archivoryta/format/ArchiveFormat.hpp>

#include <algorithm>
#include <array>
#include <cstring>

#include <compressoryta/Compressoryta.hpp>

#include "compression/CompressionAdapter.hpp"
#include "core/Internal.hpp"
#include "format/Backend.hpp"
#include "format/tar/TarHeader.hpp"
#include "format/zip/ZipFormat.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

namespace {

constexpr ArchiveFormatCapabilities kZipCaps{
    .read = true,
    .write = true,
    .randomAccess = true,
    .sequentialStream = false,
    .streamingWrite = true,
    .perEntryCompression = true,
    .directories = true,
    .symlinks = true,
    .permissions = true,
    .modificationTime = true,
    .utf8Names = true,
    .zip64 = true,
};
constexpr ArchiveFormatCapabilities kTarCaps{
    .read = true,
    .write = true,
    .randomAccess = true,
    .sequentialStream = true,
    .streamingWrite = true,
    .perEntryCompression = false,
    .directories = true,
    .symlinks = true,
    .permissions = true,
    .modificationTime = true,
    .utf8Names = true,
    .zip64 = false,
};
constexpr ArchiveFormatCapabilities kTarCompressedCaps{
    .read = true,
    .write = true,
    .randomAccess = false,
    .sequentialStream = true,
    .streamingWrite = true,
    .perEntryCompression = false,
    .directories = true,
    .symlinks = true,
    .permissions = true,
    .modificationTime = true,
    .utf8Names = true,
    .zip64 = false,
};

constexpr std::array<ArchiveFormatInfo, 5> kFormats = {{
    {ArchiveFormat::Zip, "zip", "ZIP", ".zip", ArchiveCompression::None, kZipCaps},
    {ArchiveFormat::Tar, "tar", "TAR (USTAR)", ".tar", ArchiveCompression::None, kTarCaps},
    {ArchiveFormat::TarGzip, "tar.gz", "TAR + gzip", ".tar.gz .tgz", ArchiveCompression::Gzip, kTarCompressedCaps},
    {ArchiveFormat::TarZstd, "tar.zst", "TAR + Zstandard", ".tar.zst .tzst", ArchiveCompression::Zstd,
     kTarCompressedCaps},
    {ArchiveFormat::TarLz4, "tar.lz4", "TAR + LZ4 Frame", ".tar.lz4", ArchiveCompression::Lz4, kTarCompressedCaps},
}};

std::string lower(std::string_view s) {
    std::string r(s);
    std::transform(r.begin(), r.end(), r.begin(),
                   [](char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; });
    return r;
}

bool formatBuilt(const ArchiveFormatInfo& f) noexcept {
    return detail::compressionAvailable(f.outerCompression) &&
           (f.format != ArchiveFormat::Zip || detail::compressionAvailable(ArchiveCompression::Deflate));
}

} // namespace

std::span<const ArchiveFormatInfo> ArchiveFormatRegistry::formats() noexcept {
    return kFormats;
}

bool ArchiveFormatRegistry::isSupported(ArchiveFormat format) noexcept {
    for (const auto& f : kFormats) {
        if (f.format == format) {
            return formatBuilt(f);
        }
    }
    return false;
}

Result<ArchiveFormatInfo> ArchiveFormatRegistry::info(ArchiveFormat format) {
    for (const auto& f : kFormats) {
        if (f.format == format) {
            if (!formatBuilt(f)) {
                return makeError(ErrorCode::UnsupportedFormat,
                                 std::string(f.name) + " needs a compression codec missing from this build");
            }
            return f;
        }
    }
    return makeError(ErrorCode::UnsupportedFormat, "unknown archive format id " +
                                                       std::to_string(static_cast<u32>(format)));
}

std::optional<ArchiveFormat> ArchiveFormatRegistry::fromName(std::string_view name) noexcept {
    const std::string n = lower(name);
    if (n == "zip") return ArchiveFormat::Zip;
    if (n == "tar") return ArchiveFormat::Tar;
    if (n == "tar.gz" || n == "tgz" || n == "targz" || n == "tar-gz") return ArchiveFormat::TarGzip;
    if (n == "tar.zst" || n == "tzst" || n == "tar.zstd" || n == "tarzst") return ArchiveFormat::TarZstd;
    if (n == "tar.lz4" || n == "tlz4" || n == "tarlz4") return ArchiveFormat::TarLz4;
    return std::nullopt;
}

std::optional<ArchiveFormat> ArchiveFormatRegistry::fromExtension(std::string_view fileName) noexcept {
    const std::string n = lower(fileName);
    const auto ends = [&](std::string_view s) { return n.size() >= s.size() && n.ends_with(s); };
    if (ends(".tar.gz") || ends(".tgz")) return ArchiveFormat::TarGzip;
    if (ends(".tar.zst") || ends(".tzst") || ends(".tar.zstd")) return ArchiveFormat::TarZstd;
    if (ends(".tar.lz4")) return ArchiveFormat::TarLz4;
    if (ends(".tar")) return ArchiveFormat::Tar;
    if (ends(".zip") || ends(".jar") || ends(".apk") || ends(".nupkg")) return ArchiveFormat::Zip;
    return std::nullopt;
}

std::string_view formatName(ArchiveFormat format) noexcept {
    for (const auto& f : kFormats) {
        if (f.format == format) {
            return f.name;
        }
    }
    return "unknown";
}

std::string_view compressionName(ArchiveCompression c) noexcept {
    switch (c) {
    case ArchiveCompression::None: return "store";
    case ArchiveCompression::Deflate: return "deflate";
    case ArchiveCompression::Gzip: return "gzip";
    case ArchiveCompression::Zstd: return "zstd";
    case ArchiveCompression::Lz4: return "lz4";
    }
    return "unknown";
}

std::optional<ArchiveCompression> compressionFromName(std::string_view name) noexcept {
    const std::string n = lower(name);
    if (n == "store" || n == "none" || n == "stored") return ArchiveCompression::None;
    if (n == "deflate" || n == "deflated") return ArchiveCompression::Deflate;
    if (n == "gzip" || n == "gz") return ArchiveCompression::Gzip;
    if (n == "zstd" || n == "zstandard" || n == "zst") return ArchiveCompression::Zstd;
    if (n == "lz4") return ArchiveCompression::Lz4;
    return std::nullopt;
}

std::string_view entryTypeName(EntryType type) noexcept {
    switch (type) {
    case EntryType::File: return "file";
    case EntryType::Directory: return "directory";
    case EntryType::Symlink: return "symlink";
    case EntryType::Hardlink: return "hardlink";
    case EntryType::Other: return "other";
    }
    return "unknown";
}

// ---- 감지 ----------------------------------------------------------------------------

namespace {

// 압축된 앞부분을 해제해 TAR 헤더를 확인한다. 해제한 바이트가 512 미만이면 판단하지 않는다 (nullopt)
std::optional<bool> decodedHeadIsTar(ConstByteSpan head, compressoryta::CompressionFormat format) noexcept {
    try {
        compressoryta::DecompressionOptions o;
        o.format = format;
        o.limits = compressoryta::ResourceLimits::forFiles();
        auto stream = compressoryta::DecompressionStream::create(o);
        if (!stream) {
            return std::nullopt;
        }
        std::array<std::byte, detail::kTarBlock * 2> out{};
        usize produced = 0;
        usize consumed = 0;
        bool finished = false;
        for (int guard = 0; guard < 64 && produced < out.size(); ++guard) {
            auto step = stream->update(compressoryta::ConstByteSpan(head.data() + consumed, head.size() - consumed),
                                       compressoryta::ByteSpan(out.data() + produced, out.size() - produced));
            if (!step) {
                return false; // 압축 데이터 자체가 손상
            }
            consumed += step->bytesConsumed;
            produced += step->bytesProduced;
            if (step->status == compressoryta::StreamStatus::Finished) {
                finished = true;
                break;
            }
            if (step->bytesConsumed == 0 && step->bytesProduced == 0) {
                break;
            }
        }
        if (produced >= detail::kTarBlock) {
            if (detail::looksLikeTarHeader(out.data())) {
                return true;
            }
            if (detail::isZeroBlock(out.data())) {
                if (produced >= 2 * detail::kTarBlock) {
                    return detail::isZeroBlock(out.data() + detail::kTarBlock);
                }
                return finished ? std::optional<bool>(false) : std::nullopt;
            }
            return false;
        }
        return finished ? std::optional<bool>(false) : std::nullopt;
    } catch (...) {
        return std::nullopt;
    }
}

} // namespace

FormatDetection detectFormat(ConstByteSpan head) noexcept {
    using namespace detail;
    FormatDetection d;
    if (head.size() >= 4) {
        const u32 sig = loadLe32(head.data());
        if (sig == zip::kLocalSig && head.size() >= zip::kLocalSize) {
            const u16 version = loadLe16(head.data() + 4);
            const u16 nameLen = loadLe16(head.data() + 26);
            if ((version & 0xFF) <= 63 && nameLen > 0) {
                d.format = ArchiveFormat::Zip;
                d.evidence = "zip local file header signature";
                return d;
            }
        }
        if (sig == zip::kEocdSig && head.size() >= zip::kEocdSize) {
            d.format = ArchiveFormat::Zip;
            d.evidence = "zip end of central directory (empty archive)";
            return d;
        }
        if (sig == zip::kDescriptorSig) {
            d.format = ArchiveFormat::Zip;
            d.evidence = "zip spanning marker";
            return d;
        }
    }
    // 압축 TAR: 압축 매직 → 앞부분 해제 → TAR 헤더
    const auto compressed = compressoryta::detectFormat(compressoryta::ConstByteSpan(head.data(), head.size()));
    if (compressed) {
        struct Map {
            compressoryta::CompressionFormat c;
            ArchiveFormat a;
            std::string_view yes;
            std::string_view unchecked;
        };
        const std::array<Map, 3> maps = {{
            {compressoryta::CompressionFormat::Gzip, ArchiveFormat::TarGzip, "gzip magic + tar header",
             "gzip magic (tar header not reached)"},
            {compressoryta::CompressionFormat::Zstd, ArchiveFormat::TarZstd, "zstd magic + tar header",
             "zstd magic (tar header not reached)"},
            {compressoryta::CompressionFormat::Lz4Frame, ArchiveFormat::TarLz4, "lz4 frame magic + tar header",
             "lz4 frame magic (tar header not reached)"},
        }};
        for (const auto& m : maps) {
            if (*compressed != m.c || !compressoryta::isFormatSupported(m.c)) {
                continue;
            }
            const auto isTar = decodedHeadIsTar(head, m.c);
            if (isTar.has_value() && !*isTar) {
                d.evidence = "compressed stream that is not a tar archive";
                return d;
            }
            d.format = m.a;
            d.evidence = isTar.has_value() ? m.yes : m.unchecked;
            return d;
        }
    }
    if (head.size() >= kTarBlock && looksLikeTarHeader(head.data())) {
        d.format = ArchiveFormat::Tar;
        d.evidence = "tar header checksum";
        return d;
    }
    if (head.size() >= 2 * kTarBlock && isZeroBlock(head.data()) && isZeroBlock(head.data() + kTarBlock)) {
        d.format = ArchiveFormat::Tar;
        d.evidence = "empty tar archive (end-of-archive blocks)";
        return d;
    }
    return d;
}

// ---- 백엔드 공통 -------------------------------------------------------------------

namespace detail {

Status SharedSource::readExactAt(u64 offset, ByteSpan out) {
    usize done = 0;
    while (done < out.size()) {
        auto n = readAt(offset + done, out.subspan(done));
        if (!n) {
            return std::unexpected(n.error());
        }
        if (*n == 0) {
            return makeError(ErrorCode::TruncatedArchive, "unexpected end of archive data");
        }
        done += *n;
    }
    return {};
}

RangeInput::RangeInput(std::shared_ptr<SharedSource> source, u64 offset, u64 length)
    : source_(std::move(source)), offset_(offset), length_(length) {}

Result<usize> RangeInput::read(ByteSpan out) {
    if (out.empty() || pos_ >= length_) {
        return usize{0};
    }
    // 큰 읽기는 버퍼를 거치지 않는다
    if (bufPos_ == bufLen_ && out.size() >= 64 * 1024) {
        const usize want = static_cast<usize>(std::min<u64>(out.size(), length_ - pos_));
        auto n = source_->readAt(offset_ + pos_, out.first(want));
        if (!n) {
            return n;
        }
        if (*n == 0) {
            return makeError(ErrorCode::TruncatedArchive, "archive data ends early");
        }
        pos_ += *n;
        return n;
    }
    if (bufPos_ == bufLen_) {
        if (buffer_.empty()) {
            buffer_.resize(64 * 1024);
        }
        const usize want = static_cast<usize>(std::min<u64>(buffer_.size(), length_ - pos_));
        auto n = source_->readAt(offset_ + pos_, ByteSpan(buffer_.data(), want));
        if (!n) {
            return n;
        }
        if (*n == 0) {
            return makeError(ErrorCode::TruncatedArchive, "archive data ends early");
        }
        bufPos_ = 0;
        bufLen_ = *n;
    }
    const usize n = std::min(out.size(), bufLen_ - bufPos_);
    if (n != 0) {
        std::memcpy(out.data(), buffer_.data() + bufPos_, n);
    }
    bufPos_ += n;
    pos_ += n;
    return n;
}

Status RangeInput::skip(u64 bytes) {
    if (bytes > length_ - pos_) {
        return makeError(ErrorCode::TruncatedArchive, "archive data ends early");
    }
    const u64 inBuffer = bufLen_ - bufPos_;
    if (bytes <= inBuffer) {
        bufPos_ += static_cast<usize>(bytes);
    } else {
        bufPos_ = bufLen_ = 0;
    }
    pos_ += bytes;
    if (offset_ + pos_ > source_->size()) {
        return makeError(ErrorCode::TruncatedArchive, "archive data ends early");
    }
    return {};
}

Result<usize> RatioGuardInput::read(ByteSpan out) {
    auto n = decoded_->read(out);
    if (!n) {
        return n;
    }
    produced_ += *n;
    if (produced_ > limits_.maxTotalSize) {
        return makeError(ErrorCode::LimitExceeded, "decompressed archive exceeds maxTotalSize", "maxTotalSize");
    }
    if (limits_.maxCompressionRatio > 0.0 && produced_ > kMiB) {
        const u64 in = std::max<u64>(compressed_->count(), 1);
        if (static_cast<double>(produced_) / static_cast<double>(in) > limits_.maxCompressionRatio) {
            return makeError(ErrorCode::LimitExceeded, "archive compression ratio exceeds the limit (possible bomb)",
                             "maxCompressionRatio");
        }
    }
    return n;
}

Status ReaderBackend::scan(const std::vector<ArchiveEntryInfo>& entries, const std::vector<EntryLocation>& locations,
                           const ScanCallback& callback) {
    for (usize i = 0; i < entries.size(); ++i) {
        if (entries[i].isFile() && entries[i].supported && !locations[i].unsafeName) {
            auto data = openData(entries[i], locations[i]);
            if (!data) {
                return std::unexpected(data.error());
            }
            if (auto s = callback(i, data->get()); !s) {
                return s;
            }
        } else {
            if (auto s = callback(i, nullptr); !s) {
                return s;
            }
        }
    }
    return {};
}

Status assignEntryPath(ArchiveEntryInfo& entry, EntryLocation& location, std::string_view rawUtf8,
                       const ArchiveOptions& options) {
    entry.rawPath = std::string(rawUtf8);
    PathPolicy policy = options.pathPolicy;
    policy.maxPathLength = options.limits.maxPathLength;
    policy.maxPathDepth = options.limits.maxPathDepth;
    auto n = ArchivePath::normalize(rawUtf8, policy);
    if (n) {
        entry.path = std::move(*n);
        return {};
    }
    // "./" · "." 같은 루트 자신 (bsdtar · GNU tar 가 "tar -C dir ." 로 만든다) — 위험하지 않다.
    // path 를 비워 두면 색인 · 추출 · VFS 가 건너뛴다 (만들 것이 없다)
    if (!rawUtf8.empty() && rawUtf8.find("..") == std::string_view::npos &&
        std::ranges::all_of(rawUtf8, [](char c) { return c == '.' || c == '/' || c == '\\'; })) {
        entry.path.clear();
        return {};
    }
    if (!options.tolerateUnsafeNames) {
        Error e = n.error();
        e.context = entry.rawPath;
        return std::unexpected(std::move(e));
    }
    location.unsafeName = true;
    location.nameError = n.error().describe();
    entry.path.clear();
    return {};
}

} // namespace detail

} // namespace archivoryta
