// ZIP 쓰기 — 로컬 헤더 · 데이터 · (Data Descriptor) · 중앙 디렉터리 · (ZIP64 끝 레코드) · EOCD.
#include <algorithm>
#include <array>
#include <limits>

#include <archivoryta/integrity/Integrity.hpp>

#include "compression/CompressionAdapter.hpp"
#include "core/Internal.hpp"
#include "format/Backend.hpp"
#include "format/zip/ZipFormat.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

using namespace zip;

namespace {

constexpr u16 kMadeBy = (kHostUnix << 8) | 30; // Unix, APPNOTE 3.0 — 외부 속성에 POSIX 모드
constexpr u64 kZip64Threshold = 0xFFFF0000ull;  // 이보다 큰 크기는 로컬 헤더에 ZIP64 extra 를 예약한다 (압축 팽창 여유)

void dosDateTime(i64 unixTime, u16& time, u16& date) noexcept {
    CivilTime t = civilFromUnix(unixTime);
    if (t.year < 1980) {
        t = CivilTime{1980, 1, 1, 0, 0, 0};
    } else if (t.year > 2107) {
        t = CivilTime{2107, 12, 31, 23, 59, 58};
    }
    time = static_cast<u16>((t.hour << 11) | (t.minute << 5) | (t.second / 2));
    date = static_cast<u16>(((t.year - 1980) << 9) | (t.month << 5) | t.day);
}

bool needsUtf8Flag(std::string_view s) noexcept {
    return std::any_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; });
}

i32 clampTime32(i64 t) noexcept {
    return static_cast<i32>(std::clamp<i64>(t, std::numeric_limits<i32>::min(), std::numeric_limits<i32>::max()));
}

struct CentralRecord {
    std::string name;
    std::string comment;
    u16 flags = 0;
    u16 method = 0;
    u16 dosTime = 0;
    u16 dosDate = 0;
    i64 mtime = 0;
    u32 crc = 0;
    u64 csize = 0;
    u64 usize = 0;
    u64 offset = 0;
    u32 external = 0;
};

// 출력 앞에 쓰기 위치를 세는 어댑터 (압축기가 직접 쓴다)
class ZipWriter final : public FormatWriter {
public:
    ZipWriter(OutputStream& out, const WriterContext& ctx) noexcept : out_(out), ctx_(ctx) {}

    Status beginEntry(const PendingEntry& e) override {
        if (inEntry_) {
            return makeError(ErrorCode::InvalidState, "previous ZIP entry not finished");
        }
        cur_ = CentralRecord{};
        cur_.name = e.path;
        if (e.type == EntryType::Directory) {
            cur_.name.push_back('/');
        }
        cur_.comment = e.comment;
        cur_.mtime = e.modifiedTime;
        dosDateTime(e.modifiedTime, cur_.dosTime, cur_.dosDate);
        u32 mode = e.permissions & 07777;
        switch (e.type) {
        case EntryType::Directory:
            cur_.external = ((kUnixDir | mode) << 16) | 0x10u;
            cur_.method = kMethodStored;
            break;
        case EntryType::Symlink:
            cur_.external = (kUnixLink | 0777u) << 16;
            cur_.method = kMethodStored;
            break;
        default:
            cur_.external = (kUnixFile | mode) << 16;
            cur_.method = e.compression == ArchiveCompression::Deflate ? kMethodDeflated : kMethodStored;
            break;
        }
        if (e.type == EntryType::File && e.compression != ArchiveCompression::None &&
            e.compression != ArchiveCompression::Deflate) {
            return makeError(ErrorCode::UnsupportedFeature,
                             "ZIP entries support only store and deflate in Archivoryta 0.1.0", e.path);
        }
        if (needsUtf8Flag(cur_.name) || needsUtf8Flag(cur_.comment)) {
            cur_.flags |= kFlagUtf8;
        }
        reservedZip64_ = e.size && *e.size >= kZip64Threshold;
        descriptor_ = !out_.seekable();
        if (descriptor_) {
            cur_.flags |= kFlagDescriptor;
        }
        cur_.offset = out_.position();
        expected_ = e.size;
        if (auto s = writeLocalHeader(); !s) {
            return s;
        }
        dataStart_ = out_.position();
        crc_.reset();
        usize_ = 0;
        compressor_.reset();
        if (cur_.method == kMethodDeflated) {
            auto c = makeCompressingOutput(out_, ArchiveCompression::Deflate, e.level);
            if (!c) {
                return std::unexpected(c.error());
            }
            compressor_ = std::move(*c);
        }
        inEntry_ = true;
        return {};
    }

    Status writeData(ConstByteSpan data) override {
        if (!inEntry_) {
            return makeError(ErrorCode::InvalidState, "no ZIP entry open");
        }
        crc_.update(data);
        usize_ += data.size();
        return compressor_ ? compressor_->write(data) : out_.write(data);
    }

    Status endEntry() override {
        if (!inEntry_) {
            return makeError(ErrorCode::InvalidState, "no ZIP entry open");
        }
        inEntry_ = false;
        if (compressor_) {
            if (auto s = compressor_->finish(); !s) {
                return s;
            }
            compressor_.reset();
        }
        cur_.crc = crc_.value();
        cur_.usize = usize_;
        cur_.csize = out_.position() - dataStart_;
        if (expected_ && *expected_ != usize_) {
            return makeError(ErrorCode::InvalidArgument, "entry size differs from its size hint", cur_.name);
        }
        if (!reservedZip64_ && (cur_.csize >= kMax32 || cur_.usize >= kMax32)) {
            return makeError(ErrorCode::LimitExceeded,
                             "entry exceeded 4 GiB without a ZIP64 reservation (give EntryOptions::sizeHint)",
                             cur_.name);
        }
        if (descriptor_) {
            ByteBuilder b;
            b.u32v(kDescriptorSig);
            b.u32v(cur_.crc);
            if (reservedZip64_) {
                b.u64v(cur_.csize);
                b.u64v(cur_.usize);
            } else {
                b.u32v(static_cast<u32>(cur_.csize));
                b.u32v(static_cast<u32>(cur_.usize));
            }
            if (auto s = out_.write(b.data()); !s) {
                return s;
            }
        } else {
            std::array<std::byte, 12> patch{};
            storeLe32(patch.data(), cur_.crc);
            if (reservedZip64_) {
                if (auto s = out_.writeAt(cur_.offset + 14, ConstByteSpan(patch.data(), 4)); !s) {
                    return s;
                }
                std::array<std::byte, 16> sizes{};
                storeLe64(sizes.data(), cur_.usize);
                storeLe64(sizes.data() + 8, cur_.csize);
                if (auto s = out_.writeAt(zip64ExtraAt_ + 4, sizes); !s) {
                    return s;
                }
            } else {
                storeLe32(patch.data() + 4, static_cast<u32>(cur_.csize));
                storeLe32(patch.data() + 8, static_cast<u32>(cur_.usize));
                if (auto s = out_.writeAt(cur_.offset + 14, patch); !s) {
                    return s;
                }
            }
        }
        if (reservedZip64_ || cur_.offset >= kMax32) {
            zip64Used_ = true;
        }
        central_.push_back(std::move(cur_));
        return {};
    }

    bool supportsPrecompressed() const noexcept override { return true; }

    Status writePrecompressed(const PendingEntry& e, ConstByteSpan stored, u32 crc, u64 uncompressedSize) override {
        PendingEntry known = e;
        known.size = uncompressedSize;
        // 크기를 알므로 Data Descriptor 없이 로컬 헤더에 바로 쓴다
        cur_ = CentralRecord{};
        cur_.name = e.path;
        cur_.comment = e.comment;
        cur_.mtime = e.modifiedTime;
        dosDateTime(e.modifiedTime, cur_.dosTime, cur_.dosDate);
        cur_.external = (kUnixFile | (e.permissions & 07777)) << 16;
        cur_.method = e.compression == ArchiveCompression::Deflate ? kMethodDeflated : kMethodStored;
        if (needsUtf8Flag(cur_.name) || needsUtf8Flag(cur_.comment)) {
            cur_.flags |= kFlagUtf8;
        }
        cur_.crc = crc;
        cur_.usize = uncompressedSize;
        cur_.csize = stored.size();
        cur_.offset = out_.position();
        reservedZip64_ = cur_.usize >= kZip64Threshold || cur_.csize >= kZip64Threshold;
        descriptor_ = false;
        if (auto s = writeLocalHeader(); !s) {
            return s;
        }
        if (auto s = out_.write(stored); !s) {
            return s;
        }
        if (reservedZip64_ || cur_.offset >= kMax32) {
            zip64Used_ = true;
        }
        central_.push_back(std::move(cur_));
        return {};
    }

    Status finish(std::string_view comment) override {
        if (inEntry_) {
            return makeError(ErrorCode::InvalidState, "ZIP entry still open");
        }
        if (comment.size() > kMaxComment) {
            return makeError(ErrorCode::InvalidArgument, "archive comment longer than 65535 bytes");
        }
        const u64 cdOffset = out_.position();
        for (const auto& c : central_) {
            if (auto s = writeCentral(c); !s) {
                return s;
            }
        }
        const u64 cdSize = out_.position() - cdOffset;
        const u64 count = central_.size();
        const bool zip64End = count >= kMax16 || cdSize >= kMax32 || cdOffset >= kMax32;
        ByteBuilder b;
        if (zip64End) {
            zip64Used_ = true;
            const u64 recordOffset = out_.position();
            b.u32v(kZip64EocdSig);
            b.u64v(kZip64EocdSize - 12);
            b.u16v(kMadeBy);
            b.u16v(45);
            b.u32v(0);
            b.u32v(0);
            b.u64v(count);
            b.u64v(count);
            b.u64v(cdSize);
            b.u64v(cdOffset);
            b.u32v(kZip64LocatorSig);
            b.u32v(0);
            b.u64v(recordOffset);
            b.u32v(1);
        }
        b.u32v(kEocdSig);
        b.u16v(0);
        b.u16v(0);
        b.u16v(static_cast<u16>(std::min<u64>(count, kMax16)));
        b.u16v(static_cast<u16>(std::min<u64>(count, kMax16)));
        b.u32v(static_cast<u32>(std::min<u64>(cdSize, kMax32)));
        b.u32v(static_cast<u32>(std::min<u64>(cdOffset, kMax32)));
        b.u16v(static_cast<u16>(comment.size()));
        b.str(comment);
        return out_.write(b.data());
    }

    bool usedZip64() const noexcept override { return zip64Used_; }

private:
    Status writeLocalHeader() {
        if (cur_.name.size() > kMax16) {
            return makeError(ErrorCode::LimitExceeded, "ZIP entry name longer than 65535 bytes", cur_.name);
        }
        const bool known = !descriptor_ && cur_.csize != 0;
        ByteBuilder b;
        b.u32v(kLocalSig);
        b.u16v(reservedZip64_ ? 45 : (cur_.method == kMethodDeflated ? 20 : 10));
        b.u16v(cur_.flags);
        b.u16v(cur_.method);
        b.u16v(cur_.dosTime);
        b.u16v(cur_.dosDate);
        b.u32v(known ? cur_.crc : 0);
        if (reservedZip64_) {
            b.u32v(kMax32);
            b.u32v(kMax32);
        } else {
            b.u32v(known ? static_cast<u32>(cur_.csize) : 0);
            b.u32v(known ? static_cast<u32>(cur_.usize) : 0);
        }
        const u16 extraLen = static_cast<u16>(9 + (reservedZip64_ ? 20 : 0));
        b.u16v(static_cast<u16>(cur_.name.size()));
        b.u16v(extraLen);
        b.str(cur_.name);
        // Info-ZIP 확장 시각 (UTC 수정 시각)
        b.u16v(kExtraTimestamp);
        b.u16v(5);
        b.u8v(1);
        b.u32v(static_cast<u32>(clampTime32(cur_.mtime)));
        if (reservedZip64_) {
            zip64ExtraAt_ = cur_.offset + b.size();
            b.u16v(kExtraZip64);
            b.u16v(16);
            b.u64v(known ? cur_.usize : 0);
            b.u64v(known ? cur_.csize : 0);
        }
        return out_.write(b.data());
    }

    Status writeCentral(const CentralRecord& c) {
        ByteBuilder extra;
        extra.u16v(kExtraTimestamp);
        extra.u16v(5);
        extra.u8v(1);
        extra.u32v(static_cast<u32>(clampTime32(c.mtime)));
        const bool bigU = c.usize >= kMax32, bigC = c.csize >= kMax32, bigO = c.offset >= kMax32;
        if (bigU || bigC || bigO) {
            extra.u16v(kExtraZip64);
            extra.u16v(static_cast<u16>(8 * (bigU + bigC + bigO)));
            if (bigU) extra.u64v(c.usize);
            if (bigC) extra.u64v(c.csize);
            if (bigO) extra.u64v(c.offset);
        }
        if (c.comment.size() > kMax16) {
            return makeError(ErrorCode::InvalidArgument, "entry comment longer than 65535 bytes", c.name);
        }
        ByteBuilder b;
        b.u32v(kCentralSig);
        b.u16v(kMadeBy);
        b.u16v((bigU || bigC || bigO) ? 45 : (c.method == kMethodDeflated ? 20 : 10));
        b.u16v(c.flags);
        b.u16v(c.method);
        b.u16v(c.dosTime);
        b.u16v(c.dosDate);
        b.u32v(c.crc);
        b.u32v(bigC ? kMax32 : static_cast<u32>(c.csize));
        b.u32v(bigU ? kMax32 : static_cast<u32>(c.usize));
        b.u16v(static_cast<u16>(c.name.size()));
        b.u16v(static_cast<u16>(extra.size()));
        b.u16v(static_cast<u16>(c.comment.size()));
        b.u16v(0);
        b.u16v(0);
        b.u32v(c.external);
        b.u32v(bigO ? kMax32 : static_cast<u32>(c.offset));
        b.str(c.name);
        b.bytes(extra.data());
        b.str(c.comment);
        return out_.write(b.data());
    }

    OutputStream& out_;
    WriterContext ctx_;
    std::vector<CentralRecord> central_;
    CentralRecord cur_;
    bool inEntry_ = false;
    bool reservedZip64_ = false;
    bool descriptor_ = false;
    bool zip64Used_ = false;
    u64 dataStart_ = 0;
    u64 zip64ExtraAt_ = 0;
    u64 usize_ = 0;
    std::optional<u64> expected_;
    Crc32 crc_;
    std::unique_ptr<CompressingOutput> compressor_;
};

} // namespace

Result<std::unique_ptr<FormatWriter>> makeZipWriter(OutputStream& out, const WriterContext& context) {
    if (!compressionAvailable(ArchiveCompression::Deflate)) {
        return makeError(ErrorCode::UnsupportedFormat, "ZIP needs Deflate, missing from this Compressoryta build");
    }
    return std::unique_ptr<FormatWriter>(new ZipWriter(out, context));
}

} // namespace archivoryta::detail
