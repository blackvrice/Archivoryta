// ZIP 읽기 — 끝 레코드 (EOCD · ZIP64) → 중앙 디렉터리 색인 → 엔트리별 로컬 헤더 검증 후 데이터.
#include <algorithm>
#include <array>
#include <cstring>

#include <archivoryta/integrity/Integrity.hpp>

#include "compression/CompressionAdapter.hpp"
#include "core/Internal.hpp"
#include "format/Backend.hpp"
#include "format/zip/ZipFormat.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

using namespace zip;

namespace {

// CP437 0x80..0xFF → 유니코드
constexpr std::array<char16_t, 128> kCp437 = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7, 0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC,
    0x00C4, 0x00C5, 0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9, 0x00FF, 0x00D6, 0x00DC, 0x00A2,
    0x00A3, 0x00A5, 0x20A7, 0x0192, 0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA, 0x00BF, 0x2310,
    0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB, 0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556,
    0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510, 0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C,
    0x255E, 0x255F, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567, 0x2568, 0x2564, 0x2565, 0x2559,
    0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580, 0x03B1, 0x00DF,
    0x0393, 0x03C0, 0x03A3, 0x03C3, 0x00B5, 0x03C4, 0x03A6, 0x0398, 0x03A9, 0x03B4, 0x221E, 0x03C6, 0x03B5, 0x2229,
    0x2261, 0x00B1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00F7, 0x2248, 0x00B0, 0x2219, 0x00B7, 0x221A, 0x207F, 0x00B2,
    0x25A0, 0x00A0};

void appendUtf8(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

std::string cp437ToUtf8(std::string_view raw) {
    std::string out;
    out.reserve(raw.size() * 2);
    for (const char c : raw) {
        const auto u = static_cast<unsigned char>(c);
        appendUtf8(out, u < 0x80 ? static_cast<char32_t>(u) : static_cast<char32_t>(kCp437[u - 0x80]));
    }
    return out;
}

bool isAscii(std::string_view s) noexcept {
    return std::all_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; });
}

i64 dosToUnix(u16 time, u16 date) noexcept {
    CivilTime t;
    t.year = 1980 + (date >> 9);
    t.month = (date >> 5) & 0x0F;
    t.day = date & 0x1F;
    t.hour = time >> 11;
    t.minute = (time >> 5) & 0x3F;
    t.second = (time & 0x1F) * 2u;
    if (t.month < 1 || t.month > 12 || t.day < 1 || t.hour > 23 || t.minute > 59 || t.second > 59) {
        return 315532800; // 잘못된 DOS 시각 → 1980-01-01
    }
    return unixFromCivil(t);
}

struct Eocd {
    u64 position = 0;
    u32 disk = 0;
    u32 cdDisk = 0;
    u64 entriesOnDisk = 0;
    u64 totalEntries = 0;
    u64 cdSize = 0;
    u64 cdOffset = 0;
    std::string comment;
    bool zip64 = false;
    u64 recordEnd = 0; // 중앙 디렉터리가 끝나는 위치 (EOCD 또는 ZIP64 EOCD 의 시작)
};

Result<Eocd> findEocd(SharedSource& src, const ArchiveLimits& limits) {
    const u64 size = src.size();
    if (size < kEocdSize) {
        return makeError(ErrorCode::CorruptedArchive, "file too small for a ZIP archive");
    }
    const u64 tailLen = std::min<u64>(size, kEocdSize + kMaxComment);
    std::vector<std::byte> tail(static_cast<usize>(tailLen));
    if (auto s = src.readExactAt(size - tailLen, tail); !s) {
        return std::unexpected(s.error());
    }
    // 뒤에서부터 찾는다. 주석 길이가 정확히 맞는 것을 우선, 아니면 범위 안에 들어가는 첫 후보
    std::optional<usize> best, loose;
    for (usize i = tail.size() - kEocdSize + 1; i-- > 0;) {
        if (loadLe32(&tail[i]) != kEocdSig) {
            continue;
        }
        const u16 commentLen = loadLe16(&tail[i + 20]);
        const usize after = tail.size() - i - kEocdSize;
        if (commentLen == after) {
            best = i;
            break;
        }
        if (commentLen <= after && !loose) {
            loose = i;
        }
    }
    if (!best) {
        best = loose;
    }
    if (!best) {
        return makeError(ErrorCode::CorruptedArchive, "end of central directory record not found");
    }
    const std::byte* p = &tail[*best];
    Eocd e;
    e.position = size - tailLen + *best;
    e.disk = loadLe16(p + 4);
    e.cdDisk = loadLe16(p + 6);
    e.entriesOnDisk = loadLe16(p + 8);
    e.totalEntries = loadLe16(p + 10);
    e.cdSize = loadLe32(p + 12);
    e.cdOffset = loadLe32(p + 16);
    const u16 commentLen = loadLe16(p + 20);
    e.comment.assign(reinterpret_cast<const char*>(p + kEocdSize), commentLen);
    e.recordEnd = e.position;

    // ZIP64 locator (EOCD 바로 앞 20 바이트)
    if (e.position >= kZip64LocatorSize) {
        std::array<std::byte, kZip64LocatorSize> loc{};
        if (auto s = src.readExactAt(e.position - kZip64LocatorSize, loc); !s) {
            return std::unexpected(s.error());
        }
        if (loadLe32(loc.data()) == kZip64LocatorSig) {
            const u32 locDisk = loadLe32(loc.data() + 4);
            u64 recordOffset = loadLe64(loc.data() + 8);
            const u32 disks = loadLe32(loc.data() + 16);
            if (locDisk != 0 || disks > 1) {
                return makeError(ErrorCode::UnsupportedFeature, "multi-disk (spanned) ZIP archives are not supported");
            }
            const u64 expected = e.position - kZip64LocatorSize >= kZip64EocdSize
                                     ? e.position - kZip64LocatorSize - kZip64EocdSize
                                     : 0;
            std::array<std::byte, kZip64EocdSize> rec{};
            bool found = false;
            for (const u64 at : {recordOffset, expected}) {
                if (at + kZip64EocdSize > size) {
                    continue;
                }
                if (auto s = src.readExactAt(at, rec); !s) {
                    return std::unexpected(s.error());
                }
                if (loadLe32(rec.data()) == kZip64EocdSig) {
                    recordOffset = at;
                    found = true;
                    break;
                }
            }
            if (!found) {
                return makeError(ErrorCode::CorruptedArchive, "ZIP64 end of central directory record not found");
            }
            const u64 recordSize = loadLe64(rec.data() + 4);
            if (recordSize < kZip64EocdSize - 12 || recordSize > limits.maxMetadataSize) {
                return makeError(ErrorCode::CorruptedArchive, "bad ZIP64 end of central directory size");
            }
            e.disk = loadLe32(rec.data() + 16);
            e.cdDisk = loadLe32(rec.data() + 20);
            e.entriesOnDisk = loadLe64(rec.data() + 24);
            e.totalEntries = loadLe64(rec.data() + 32);
            e.cdSize = loadLe64(rec.data() + 40);
            e.cdOffset = loadLe64(rec.data() + 48);
            e.zip64 = true;
            e.recordEnd = recordOffset;
        }
    }
    if (e.disk != 0 || e.cdDisk != 0 || e.entriesOnDisk != e.totalEntries) {
        return makeError(ErrorCode::UnsupportedFeature, "multi-disk (spanned) ZIP archives are not supported");
    }
    return e;
}

class ZipBackend final : public ReaderBackend {
public:
    ZipBackend(std::shared_ptr<SharedSource> src, u64 cdStart) noexcept : src_(std::move(src)), cdStart_(cdStart) {}

    bool randomAccess() const noexcept override { return true; }

    // 로컬 헤더를 읽어 데이터 시작 위치를 정한다
    Result<u64> dataStart(const ArchiveEntryInfo& entry, const EntryLocation& loc) {
        std::array<std::byte, kLocalSize> h{};
        if (loc.headerOffset > cdStart_ || cdStart_ - loc.headerOffset < kLocalSize) {
            return makeError(ErrorCode::CorruptedArchive, "local header offset outside the archive", entry.rawPath);
        }
        if (auto s = src_->readExactAt(loc.headerOffset, h); !s) {
            return std::unexpected(s.error());
        }
        if (loadLe32(h.data()) != kLocalSig) {
            return makeError(ErrorCode::CorruptedArchive, "bad local header signature", entry.rawPath);
        }
        const u16 method = loadLe16(h.data() + 8);
        const u16 nameLen = loadLe16(h.data() + 26);
        const u16 extraLen = loadLe16(h.data() + 28);
        if (method != entry.formatMethod) {
            return makeError(ErrorCode::CorruptedArchive, "local header method differs from central directory",
                             entry.rawPath);
        }
        if (nameLen != loc.centralName.size()) {
            return makeError(ErrorCode::CorruptedArchive, "local header name differs from central directory",
                             entry.rawPath);
        }
        std::string name(nameLen, '\0');
        if (auto s = src_->readExactAt(loc.headerOffset + kLocalSize,
                                       ByteSpan(reinterpret_cast<std::byte*>(name.data()), name.size()));
            !s) {
            return std::unexpected(s.error());
        }
        if (name != loc.centralName) {
            return makeError(ErrorCode::CorruptedArchive, "local header name differs from central directory",
                             entry.rawPath);
        }
        const u64 start = loc.headerOffset + kLocalSize + nameLen + extraLen;
        if (start > cdStart_ || entry.compressedSize > cdStart_ - start) {
            return makeError(ErrorCode::CorruptedArchive, "entry data extends past the central directory",
                             entry.rawPath);
        }
        return start;
    }

    Result<std::unique_ptr<InputStream>> openData(const ArchiveEntryInfo& entry,
                                                  const EntryLocation& loc) override {
        if (entry.encrypted) {
            return makeError(ErrorCode::UnsupportedFeature, "encrypted ZIP entries are not supported", entry.path);
        }
        if (!entry.supported) {
            return makeError(ErrorCode::UnsupportedFeature,
                             "ZIP compression method " + std::to_string(entry.formatMethod) + " is not supported",
                             entry.path);
        }
        auto start = dataStart(entry, loc);
        if (!start) {
            return std::unexpected(start.error());
        }
        auto range = std::make_unique<RangeInput>(src_, *start, entry.compressedSize);
        if (entry.formatMethod == kMethodStored) {
            return std::unique_ptr<InputStream>(std::move(range));
        }
        return makeDecompressingInput(std::unique_ptr<InputStream>(std::move(range)), ArchiveCompression::Deflate);
    }

    Status verifyEntryStructure(const ArchiveEntryInfo& entry, const EntryLocation& loc) override {
        // 모든 엔트리 (디렉터리 포함) 의 로컬 헤더를 중앙 디렉터리와 대조한다
        auto start = dataStart(entry, loc);
        if (!start) {
            return std::unexpected(start.error());
        }
        if (!entry.hasDataDescriptor) {
            return {};
        }
        // Data Descriptor: [sig] crc csize usize (4 또는 ZIP64 8 바이트 크기)
        const u64 at = *start + entry.compressedSize;
        std::array<std::byte, 24> d{};
        const u64 avail = cdStart_ - at;
        const usize n = static_cast<usize>(std::min<u64>(avail, d.size()));
        if (n < 12) {
            return makeError(ErrorCode::CorruptedArchive, "data descriptor missing", entry.path);
        }
        if (auto s = src_->readExactAt(at, ByteSpan(d.data(), n)); !s) {
            return s;
        }
        usize off = loadLe32(d.data()) == kDescriptorSig ? 4 : 0;
        const auto matches = [&](usize o, bool wide) {
            const usize need = o + 4 + (wide ? 16 : 8);
            if (need > n) {
                return false;
            }
            const u32 crc = loadLe32(d.data() + o);
            const u64 cs = wide ? loadLe64(d.data() + o + 4) : loadLe32(d.data() + o + 4);
            const u64 us = wide ? loadLe64(d.data() + o + 12) : loadLe32(d.data() + o + 8);
            return entry.crc32 && crc == *entry.crc32 && cs == entry.compressedSize && us == entry.uncompressedSize;
        };
        if (matches(off, entry.zip64) || matches(off, !entry.zip64) || (off == 4 && matches(0, false))) {
            return {};
        }
        return makeError(ErrorCode::CorruptedArchive, "data descriptor does not match the central directory",
                         entry.path);
    }

private:
    std::shared_ptr<SharedSource> src_;
    u64 cdStart_;
};

} // namespace

Result<IndexResult> indexZip(std::shared_ptr<SharedSource> src, const ArchiveOptions& options) {
    const auto& limits = options.limits;
    auto eocd = findEocd(*src, limits);
    if (!eocd) {
        return std::unexpected(eocd.error());
    }
    if (eocd->totalEntries > limits.maxEntryCount) {
        return makeError(ErrorCode::LimitExceeded, "too many entries (" + std::to_string(eocd->totalEntries) + ")",
                         "maxEntryCount");
    }
    // 메타데이터 합계 = 중앙 디렉터리 + 아카이브 주석 (각각 · 합계 모두 상한 이하)
    if (eocd->cdSize > limits.maxMetadataSize || eocd->comment.size() > limits.maxMetadataSize ||
        eocd->cdSize + eocd->comment.size() > limits.maxMetadataSize) {
        return makeError(ErrorCode::LimitExceeded, "central directory and comment exceed maxMetadataSize",
                         "maxMetadataSize");
    }
    if (eocd->cdSize > eocd->recordEnd) {
        return makeError(ErrorCode::CorruptedArchive, "central directory size exceeds the archive");
    }
    const u64 cdStart = eocd->recordEnd - eocd->cdSize;
    if (cdStart < eocd->cdOffset) {
        return makeError(ErrorCode::CorruptedArchive, "central directory offset points past its actual position");
    }
    const u64 prefix = cdStart - eocd->cdOffset; // 앞에 붙은 데이터 (SFX 스텁 등)
    if (eocd->totalEntries > eocd->cdSize / kCentralSize + 1 && eocd->totalEntries != 0) {
        return makeError(ErrorCode::CorruptedArchive, "entry count does not fit in the central directory");
    }

    std::vector<std::byte> cd;
    try {
        cd.resize(static_cast<usize>(eocd->cdSize));
    } catch (const std::bad_alloc&) {
        return makeError(ErrorCode::OutOfMemory, "central directory allocation failed");
    }
    if (auto s = src->readExactAt(cdStart, cd); !s) {
        return std::unexpected(s.error());
    }

    IndexResult r;
    r.metadata.format = ArchiveFormat::Zip;
    r.metadata.archiveSize = src->size();
    r.metadata.comment = eocd->comment;
    r.metadata.zip64 = eocd->zip64;
    r.metadata.prefixBytes = prefix;
    try {
        r.entries.reserve(static_cast<usize>(eocd->totalEntries));
        r.locations.reserve(static_cast<usize>(eocd->totalEntries));
    } catch (const std::bad_alloc&) {
        return makeError(ErrorCode::OutOfMemory, "index allocation failed");
    }

    usize pos = 0;
    for (u64 i = 0; i < eocd->totalEntries; ++i) {
        if (cd.size() - pos < kCentralSize || loadLe32(&cd[pos]) != kCentralSig) {
            return makeError(ErrorCode::CorruptedArchive, "bad central directory record " + std::to_string(i));
        }
        const std::byte* p = &cd[pos];
        const u16 madeBy = loadLe16(p + 4);
        const u16 flags = loadLe16(p + 8);
        const u16 method = loadLe16(p + 10);
        const u16 dosTime = loadLe16(p + 12);
        const u16 dosDate = loadLe16(p + 14);
        const u32 crc = loadLe32(p + 16);
        u64 csize = loadLe32(p + 20);
        u64 usize_ = loadLe32(p + 24);
        const u16 nameLen = loadLe16(p + 28);
        const u16 extraLen = loadLe16(p + 30);
        const u16 commentLen = loadLe16(p + 32);
        u32 diskStart = loadLe16(p + 34);
        const u32 external = loadLe32(p + 38);
        u64 offset = loadLe32(p + 42);
        const usize varLen = static_cast<usize>(nameLen) + extraLen + commentLen;
        if (cd.size() - pos - kCentralSize < varLen) {
            return makeError(ErrorCode::CorruptedArchive, "central directory record overruns the directory");
        }
        const std::string rawName(reinterpret_cast<const char*>(p + kCentralSize), nameLen);
        const std::byte* extra = p + kCentralSize + nameLen;
        const std::string comment(reinterpret_cast<const char*>(extra + extraLen), commentLen);

        ArchiveEntryInfo info;
        info.index = i;
        bool zip64Extra = false;
        std::optional<i64> extTime;
        std::optional<std::string> unicodeName;
        // extra 필드
        for (usize e = 0; e + 4 <= extraLen;) {
            const u16 id = loadLe16(extra + e);
            const u16 len = loadLe16(extra + e + 2);
            if (e + 4 + len > extraLen) {
                return makeError(ErrorCode::CorruptedArchive, "extra field overruns its record", rawName);
            }
            const std::byte* d = extra + e + 4;
            if (id == kExtraZip64) {
                usize q = 0;
                const auto take64 = [&](u64& v) -> bool {
                    if (q + 8 > len) {
                        return false;
                    }
                    v = loadLe64(d + q);
                    q += 8;
                    return true;
                };
                bool ok = true;
                if (usize_ == kMax32) {
                    ok = ok && take64(usize_);
                }
                if (csize == kMax32) {
                    ok = ok && take64(csize);
                }
                if (offset == kMax32) {
                    ok = ok && take64(offset);
                }
                if (diskStart == kMax16) {
                    if (q + 4 > len) {
                        ok = false;
                    } else {
                        diskStart = loadLe32(d + q);
                    }
                }
                if (!ok) {
                    return makeError(ErrorCode::CorruptedArchive, "ZIP64 extra field too short", rawName);
                }
                zip64Extra = true;
            } else if (id == kExtraTimestamp && len >= 5 && (static_cast<u8>(d[0]) & 1)) {
                extTime = static_cast<i64>(static_cast<i32>(loadLe32(d + 1)));
            } else if (id == kExtraUnicodePath && len >= 5 && static_cast<u8>(d[0]) == 1) {
                const u32 nameCrc = loadLe32(d + 1);
                std::string u(reinterpret_cast<const char*>(d + 5), len - 5u);
                if (nameCrc == crc32(asBytes(rawName)) && isValidUtf8(u)) {
                    unicodeName = std::move(u);
                }
            }
            e += 4u + len;
        }
        if (diskStart != 0) {
            return makeError(ErrorCode::UnsupportedFeature, "multi-disk (spanned) ZIP archives are not supported");
        }

        // 이름 디코딩
        std::string name;
        if (flags & kFlagUtf8) {
            if (!isValidUtf8(rawName)) {
                if (!options.tolerateUnsafeNames) {
                    return makeError(ErrorCode::EncodingError, "entry name flagged UTF-8 is not valid UTF-8",
                                     cp437ToUtf8(rawName));
                }
                name = cp437ToUtf8(rawName);
            } else {
                name = rawName;
            }
        } else if (unicodeName) {
            name = *unicodeName;
        } else if (isAscii(rawName) || isValidUtf8(rawName)) {
            name = rawName; // 많은 도구가 플래그 없이 UTF-8 을 쓴다
        } else {
            name = cp437ToUtf8(rawName);
        }

        const u16 host = madeBy >> 8;
        const u32 unixMode = external >> 16;
        if (!name.empty() && (name.back() == '/' || name.back() == '\\')) {
            info.type = EntryType::Directory;
        } else if (host == kHostUnix && (unixMode & kUnixTypeMask) == kUnixDir) {
            info.type = EntryType::Directory;
        } else if (host == kHostUnix && (unixMode & kUnixTypeMask) == kUnixLink) {
            info.type = EntryType::Symlink;
        } else if (host != kHostUnix && (external & 0x10) && usize_ == 0 && csize == 0) {
            info.type = EntryType::Directory;
        } else {
            info.type = EntryType::File;
        }
        if (host == kHostUnix && unixMode != 0) {
            info.permissions = unixMode & 07777;
        }
        info.uncompressedSize = usize_;
        info.compressedSize = csize;
        info.formatMethod = method;
        info.compression = method == kMethodDeflated ? ArchiveCompression::Deflate : ArchiveCompression::None;
        info.crc32 = crc;
        info.modifiedTime = extTime ? *extTime : dosToUnix(dosTime, dosDate);
        info.comment = comment;
        info.encrypted = (flags & (kFlagEncrypted | kFlagStrongEncryption)) != 0;
        info.hasDataDescriptor = (flags & kFlagDescriptor) != 0;
        info.utf8Flag = (flags & kFlagUtf8) != 0;
        info.zip64 = zip64Extra;
        info.supported = !info.encrypted && (method == kMethodStored || method == kMethodDeflated);
        if (info.type == EntryType::File && info.uncompressedSize > limits.maxEntrySize) {
            // 목록 · 조회는 허용하고 읽기 · 추출에서 거부한다 (EntryReadStream · Extract 가 다시 검사)
        }

        EntryLocation loc;
        loc.headerOffset = offset + prefix;
        loc.zipFlags = flags;
        loc.centralName = rawName;
        loc.centralNameLength = nameLen;
        if (loc.headerOffset < offset) {
            return makeError(ErrorCode::CorruptedArchive, "local header offset overflows", rawName);
        }
        if (auto s = assignEntryPath(info, loc, name, options); !s) {
            return std::unexpected(s.error());
        }
        r.entries.push_back(std::move(info));
        r.locations.push_back(std::move(loc));
        pos += kCentralSize + varLen;
    }

    // 겹침 검사 (중첩된 로컬 헤더를 이용한 zip bomb · 같은 데이터를 가리키는 엔트리)
    {
        std::vector<usize> order(r.entries.size());
        for (usize i = 0; i < order.size(); ++i) {
            order[i] = i;
        }
        std::sort(order.begin(), order.end(),
                  [&](usize a, usize b) { return r.locations[a].headerOffset < r.locations[b].headerOffset; });
        for (usize k = 0; k < order.size(); ++k) {
            const auto& loc = r.locations[order[k]];
            const auto& e = r.entries[order[k]];
            u64 end = 0;
            if (addOverflows(loc.headerOffset, kLocalSize + static_cast<u64>(loc.centralNameLength), end) ||
                addOverflows(end, e.compressedSize, end)) {
                return makeError(ErrorCode::CorruptedArchive, "entry extent overflows", e.rawPath);
            }
            const u64 limit = k + 1 < order.size() ? r.locations[order[k + 1]].headerOffset : cdStart;
            if (end > limit) {
                return makeError(ErrorCode::CorruptedArchive,
                                 k + 1 < order.size() ? "entries overlap (possible zip bomb)"
                                                      : "entry data extends into the central directory",
                                 e.rawPath);
            }
        }
    }

    auto backend = std::make_unique<ZipBackend>(src, cdStart);
    // 심볼릭 링크 대상 (작은 데이터) 을 미리 읽어 둔다 — 목록 표시용. 추출은 LinkPolicy 로만 처리한다
    for (usize i = 0; i < r.entries.size(); ++i) {
        auto& e = r.entries[i];
        if (e.type == EntryType::Symlink && e.supported && !r.locations[i].unsafeName && e.uncompressedSize <= 4096) {
            auto in = backend->openData(e, r.locations[i]);
            if (in) {
                auto data = readAll(**in, 4096);
                if (data) {
                    e.linkTarget.assign(reinterpret_cast<const char*>(data->data()), data->size());
                }
            }
        }
    }
    r.backend = std::move(backend);
    return r;
}

} // namespace archivoryta::detail
