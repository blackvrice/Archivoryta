#include "compression/CompressionAdapter.hpp"

#include <compressoryta/Compressoryta.hpp>

#include "core/Internal.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

namespace cmpr = compressoryta;

namespace {

constexpr usize kBufferSize = 64 * 1024;

std::optional<cmpr::CompressionFormat> toFormat(ArchiveCompression c) noexcept {
    switch (c) {
    case ArchiveCompression::None: return cmpr::CompressionFormat::Store;
    case ArchiveCompression::Deflate: return cmpr::CompressionFormat::DeflateRaw;
    case ArchiveCompression::Gzip: return cmpr::CompressionFormat::Gzip;
    case ArchiveCompression::Zstd: return cmpr::CompressionFormat::Zstd;
    case ArchiveCompression::Lz4: return cmpr::CompressionFormat::Lz4Frame;
    }
    return std::nullopt;
}

Error mapError(const cmpr::Error& e, std::string_view what) {
    ErrorCode code = ErrorCode::CompressionError;
    switch (e.code) {
    case cmpr::ErrorCode::CorruptedData: code = ErrorCode::CorruptedArchive; break;
    case cmpr::ErrorCode::TruncatedInput: code = ErrorCode::TruncatedArchive; break;
    case cmpr::ErrorCode::ChecksumMismatch: code = ErrorCode::ChecksumMismatch; break;
    case cmpr::ErrorCode::LimitExceeded: code = ErrorCode::LimitExceeded; break;
    case cmpr::ErrorCode::OutOfMemory: code = ErrorCode::OutOfMemory; break;
    case cmpr::ErrorCode::UnsupportedFormat:
    case cmpr::ErrorCode::UnsupportedOperation: code = ErrorCode::UnsupportedFeature; break;
    case cmpr::ErrorCode::InvalidArgument: code = ErrorCode::InvalidArgument; break;
    case cmpr::ErrorCode::Cancelled: code = ErrorCode::Cancelled; break;
    default: break;
    }
    return Error{code, std::string(what) + ": " + e.describe(), {}, 0};
}

cmpr::ResourceLimits decodeLimits() noexcept {
    // 출력 크기 · 압축률은 Archivoryta 가 실제 바이트로 검사한다 (ArchiveLimits). 메모리 · 창 제한은 Compressoryta 기본값 유지
    return cmpr::ResourceLimits::forFiles();
}

class DecompressingInput final : public InputStream {
public:
    DecompressingInput(InputStream* source, std::unique_ptr<InputStream> owned, cmpr::DecompressionStream stream)
        : source_(source), owned_(std::move(owned)), stream_(std::move(stream)), in_(kBufferSize) {}

    Result<usize> read(ByteSpan out) override {
        if (done_ || out.empty()) {
            return usize{0};
        }
        if (failed_) {
            return makeError(ErrorCode::InvalidState, "decompression stream failed earlier");
        }
        for (;;) {
            if (inPos_ == inLen_ && !sourceEof_ && last_ != cmpr::StreamStatus::NeedOutput) {
                auto n = source_->read(in_);
                if (!n) {
                    failed_ = true;
                    return std::unexpected(n.error());
                }
                inPos_ = 0;
                inLen_ = *n;
                if (*n == 0) {
                    sourceEof_ = true;
                }
            }
            const bool haveInput = inPos_ < inLen_;
            if (!haveInput && last_ != cmpr::StreamStatus::NeedOutput) {
                auto r = stream_.finish();
                if (!r) {
                    failed_ = true;
                    return std::unexpected(mapError(r.error(), "decompression"));
                }
                done_ = true;
                return usize{0};
            }
            auto step = stream_.update(cmpr::ConstByteSpan(in_.data() + inPos_, inLen_ - inPos_),
                                       cmpr::ByteSpan(out.data(), out.size()));
            if (!step) {
                failed_ = true;
                return std::unexpected(mapError(step.error(), "decompression"));
            }
            inPos_ += step->bytesConsumed;
            last_ = step->status;
            if (step->bytesProduced > 0) {
                return step->bytesProduced;
            }
            if (step->bytesConsumed == 0 && last_ == cmpr::StreamStatus::NeedOutput) {
                failed_ = true;
                return makeError(ErrorCode::InternalError, "decompression made no progress");
            }
        }
    }

private:
    InputStream* source_;
    std::unique_ptr<InputStream> owned_;
    cmpr::DecompressionStream stream_;
    std::vector<std::byte> in_;
    usize inPos_ = 0;
    usize inLen_ = 0;
    bool sourceEof_ = false;
    bool done_ = false;
    bool failed_ = false;
    cmpr::StreamStatus last_ = cmpr::StreamStatus::Ready;
};

class CompressingOutputImpl final : public CompressingOutput {
public:
    CompressingOutputImpl(OutputStream& sink, cmpr::CompressionStream stream)
        : sink_(sink), stream_(std::move(stream)), out_(kBufferSize) {}

    Status write(ConstByteSpan data) override {
        if (finished_) {
            return makeError(ErrorCode::InvalidState, "compression stream already finished");
        }
        usize pos = 0;
        while (pos < data.size()) {
            auto step = stream_.update(cmpr::ConstByteSpan(data.data() + pos, data.size() - pos),
                                       cmpr::ByteSpan(out_.data(), out_.size()));
            if (!step) {
                return std::unexpected(mapError(step.error(), "compression"));
            }
            pos += step->bytesConsumed;
            if (auto s = emit(step->bytesProduced); !s) {
                return s;
            }
            if (step->bytesConsumed == 0 && step->bytesProduced == 0) {
                return makeError(ErrorCode::InternalError, "compression made no progress");
            }
        }
        input_ += data.size();
        return {};
    }

    u64 position() const noexcept override { return input_; }

    Status finish() override {
        if (finished_) {
            return {};
        }
        for (;;) {
            auto step = stream_.finish(cmpr::ByteSpan(out_.data(), out_.size()));
            if (!step) {
                return std::unexpected(mapError(step.error(), "compression"));
            }
            if (auto s = emit(step->bytesProduced); !s) {
                return s;
            }
            if (step->status == cmpr::StreamStatus::Finished) {
                break;
            }
        }
        finished_ = true;
        return {};
    }

    u64 compressedBytes() const noexcept override { return output_; }

private:
    Status emit(usize n) {
        if (n == 0) {
            return {};
        }
        output_ += n;
        return sink_.write(ConstByteSpan(out_.data(), n));
    }

    OutputStream& sink_;
    cmpr::CompressionStream stream_;
    std::vector<std::byte> out_;
    u64 input_ = 0;
    u64 output_ = 0;
    bool finished_ = false;
};

Result<cmpr::DecompressionStream> makeDecoder(ArchiveCompression compression) {
    const auto format = toFormat(compression);
    if (!format || compression == ArchiveCompression::None) {
        return makeError(ErrorCode::InvalidArgument, "not a compressed stream");
    }
    if (!cmpr::isFormatSupported(*format)) {
        return makeError(ErrorCode::UnsupportedFeature,
                         std::string("compression not available in this Compressoryta build: ") +
                             std::string(compressionName(compression)));
    }
    cmpr::DecompressionOptions o;
    o.format = *format;
    o.allowConcatenated = compression != ArchiveCompression::Deflate;
    o.allowTrailingData = false;
    o.limits = decodeLimits();
    auto s = cmpr::DecompressionStream::create(o);
    if (!s) {
        return std::unexpected(mapError(s.error(), "decompression"));
    }
    return std::move(*s);
}

} // namespace

bool compressionAvailable(ArchiveCompression compression) noexcept {
    if (compression == ArchiveCompression::None) {
        return true;
    }
    const auto f = toFormat(compression);
    return f && cmpr::isFormatSupported(*f);
}

Status validateLevel(ArchiveCompression compression, std::optional<int> level) {
    if (!compressionAvailable(compression)) {
        return makeError(ErrorCode::UnsupportedFeature,
                         std::string("compression not available: ") + std::string(compressionName(compression)));
    }
    if (!level || compression == ArchiveCompression::None) {
        return {};
    }
    auto info = cmpr::codecInfo(*toFormat(compression));
    if (!info) {
        return std::unexpected(mapError(info.error(), "codec info"));
    }
    if (*level < info->minLevel || *level > info->maxLevel) {
        return makeError(ErrorCode::InvalidArgument,
                         "compression level " + std::to_string(*level) + " outside " +
                             std::to_string(info->minLevel) + ".." + std::to_string(info->maxLevel),
                         std::string(compressionName(compression)));
    }
    return {};
}

Result<std::unique_ptr<InputStream>> makeDecompressingInput(InputStream& source, ArchiveCompression compression) {
    auto d = makeDecoder(compression);
    if (!d) {
        return std::unexpected(d.error());
    }
    return std::unique_ptr<InputStream>(new DecompressingInput(&source, nullptr, std::move(*d)));
}

Result<std::unique_ptr<InputStream>> makeDecompressingInput(std::unique_ptr<InputStream> source,
                                                            ArchiveCompression compression) {
    auto d = makeDecoder(compression);
    if (!d) {
        return std::unexpected(d.error());
    }
    InputStream* raw = source.get();
    return std::unique_ptr<InputStream>(new DecompressingInput(raw, std::move(source), std::move(*d)));
}

Result<std::unique_ptr<CompressingOutput>> makeCompressingOutput(OutputStream& sink, ArchiveCompression compression,
                                                                 std::optional<int> level,
                                                                 std::optional<u64> pledgedSize) {
    if (auto s = validateLevel(compression, level); !s) {
        return std::unexpected(s.error());
    }
    cmpr::CompressionOptions o;
    o.format = *toFormat(compression);
    o.level = level;
    o.includeChecksum = compression == ArchiveCompression::Zstd || compression == ArchiveCompression::Lz4;
    o.storeContentSize = pledgedSize.has_value();
    o.limits = cmpr::ResourceLimits::forFiles();
    auto s = cmpr::CompressionStream::create(o);
    if (!s) {
        return std::unexpected(mapError(s.error(), "compression"));
    }
    if (pledgedSize && (compression == ArchiveCompression::Zstd || compression == ArchiveCompression::Lz4)) {
        if (auto b = s->begin(*pledgedSize); !b) {
            return std::unexpected(mapError(b.error(), "compression"));
        }
    }
    return std::unique_ptr<CompressingOutput>(new CompressingOutputImpl(sink, std::move(*s)));
}

Result<std::vector<std::byte>> compressBuffer(ConstByteSpan data, ArchiveCompression compression,
                                              std::optional<int> level) {
    if (auto s = validateLevel(compression, level); !s) {
        return std::unexpected(s.error());
    }
    cmpr::CompressionOptions o;
    o.format = *toFormat(compression);
    o.level = level;
    o.limits = cmpr::ResourceLimits::forFiles();
    auto r = cmpr::compress(cmpr::ConstByteSpan(data.data(), data.size()), o);
    if (!r) {
        return std::unexpected(mapError(r.error(), "compression"));
    }
    return std::move(*r);
}

} // namespace archivoryta::detail
