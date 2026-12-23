#include "format/tar/TarHeader.hpp"

#include <algorithm>

#include <array>
#include <charconv>
#include <cstring>
#include <limits>

#include "core/Internal.hpp"
#include "format/Backend.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

namespace {

// 필드 오프셋 (POSIX ustar)
constexpr usize kName = 0, kNameLen = 100;
constexpr usize kMode = 100, kUid = 108, kGid = 116;
constexpr usize kSize = 124, kSizeLen = 12;
constexpr usize kMtime = 136, kMtimeLen = 12;
constexpr usize kChksum = 148;
constexpr usize kType = 156;
constexpr usize kLink = 157, kLinkLen = 100;
constexpr usize kMagic = 257;
constexpr usize kUname = 265, kGname = 297, kOwnerLen = 32;
constexpr usize kPrefix = 345, kPrefixLen = 155;

std::string cstr(const std::byte* p, usize len) {
    usize n = 0;
    while (n < len && p[n] != std::byte{0}) {
        ++n;
    }
    return std::string(reinterpret_cast<const char*>(p), n);
}

// 8 진 (앞뒤 공백 · NUL 허용) 또는 base-256 (GNU: 첫 바이트 최상위 비트)
bool parseNumber(const std::byte* p, usize len, i64& out) noexcept {
    const auto first = static_cast<u8>(p[0]);
    if (first & 0x80) {
        // base-256 (GNU 확장): 0x80 표시 + 빅 엔디언. 음수 (0xFF 시작) 는 지원하지 않는다
        if (first & 0x40) {
            return false;
        }
        u64 v = first & 0x3F;
        for (usize i = 1; i < len; ++i) {
            if ((v >> 55) != 0) {
                return false;
            }
            v = (v << 8) | static_cast<u8>(p[i]);
        }
        if (v > static_cast<u64>(std::numeric_limits<i64>::max())) {
            return false;
        }
        out = static_cast<i64>(v);
        return true;
    }
    usize i = 0;
    while (i < len && (p[i] == std::byte{' '} || p[i] == std::byte{0})) {
        ++i;
    }
    u64 v = 0;
    bool any = false;
    for (; i < len; ++i) {
        const char c = static_cast<char>(p[i]);
        if (c == ' ' || c == '\0') {
            break;
        }
        if (c < '0' || c > '7') {
            return false;
        }
        if ((v >> 60) != 0) {
            return false;
        }
        v = v * 8 + static_cast<u64>(c - '0');
        any = true;
    }
    // 나머지는 공백 · NUL 이어야 한다
    for (; i < len; ++i) {
        if (p[i] != std::byte{' '} && p[i] != std::byte{0}) {
            return false;
        }
    }
    (void)any; // 빈 필드는 0
    out = static_cast<i64>(v);
    return true;
}

void writeOctal(std::byte* p, usize len, u64 value) noexcept {
    // len-1 자리 8 진 + NUL. 맞지 않으면 base-256
    u64 limit = 1;
    for (usize i = 0; i + 1 < len && limit != 0; ++i) {
        limit = (limit << 3);
    }
    if (len - 1 < 21 && value >= limit) {
        // base-256 (GNU): 0x80 표시 + 빅 엔디언
        std::memset(p, 0, len);
        p[0] = std::byte{0x80};
        for (usize i = len - 1; i >= 1; --i) {
            p[i] = static_cast<std::byte>(value & 0xFF);
            value >>= 8;
            if (i == 1) {
                break;
            }
        }
        return;
    }
    p[len - 1] = std::byte{0};
    for (usize i = len - 1; i-- > 0;) {
        p[i] = static_cast<std::byte>('0' + (value & 7));
        value >>= 3;
    }
}

u32 sumUnsigned(const std::byte* block) noexcept {
    u32 s = 0;
    for (usize i = 0; i < kTarBlock; ++i) {
        s += (i >= kChksum && i < kChksum + 8) ? 0x20u : static_cast<u8>(block[i]);
    }
    return s;
}

i32 sumSigned(const std::byte* block) noexcept {
    i32 s = 0;
    for (usize i = 0; i < kTarBlock; ++i) {
        s += (i >= kChksum && i < kChksum + 8) ? 0x20 : static_cast<i32>(static_cast<signed char>(block[i]));
    }
    return s;
}

} // namespace

bool isZeroBlock(const std::byte* block) noexcept {
    for (usize i = 0; i < kTarBlock; ++i) {
        if (block[i] != std::byte{0}) {
            return false;
        }
    }
    return true;
}

bool tarChecksumValid(const std::byte* block) noexcept {
    i64 stored = 0;
    if (!parseNumber(block + kChksum, 8, stored)) {
        return false;
    }
    return stored == static_cast<i64>(sumUnsigned(block)) || stored == static_cast<i64>(sumSigned(block));
}

bool looksLikeTarHeader(const std::byte* block) noexcept {
    if (isZeroBlock(block) || !tarChecksumValid(block)) {
        return false;
    }
    i64 v = 0;
    return parseNumber(block + kSize, kSizeLen, v) && parseNumber(block + kMode, 8, v);
}

Result<TarHeader> parseTarHeader(const std::byte* block) {
    if (!tarChecksumValid(block)) {
        return makeError(ErrorCode::ChecksumMismatch, "tar header checksum mismatch");
    }
    TarHeader h;
    const std::string magic = cstr(block + kMagic, 6);
    h.ustar = magic == "ustar" || magic.starts_with("ustar");
    h.gnu = std::memcmp(block + kMagic, "ustar  ", 7) == 0;
    i64 v = 0;
    if (!parseNumber(block + kMode, 8, v)) {
        return makeError(ErrorCode::CorruptedArchive, "bad tar mode field");
    }
    h.mode = static_cast<u32>(v & 07777);
    if (!parseNumber(block + kUid, 8, v)) {
        return makeError(ErrorCode::CorruptedArchive, "bad tar uid field");
    }
    h.uid = static_cast<u32>(v);
    if (!parseNumber(block + kGid, 8, v)) {
        return makeError(ErrorCode::CorruptedArchive, "bad tar gid field");
    }
    h.gid = static_cast<u32>(v);
    if (!parseNumber(block + kSize, kSizeLen, v) || v < 0) {
        return makeError(ErrorCode::CorruptedArchive, "bad tar size field");
    }
    h.size = static_cast<u64>(v);
    if (!parseNumber(block + kMtime, kMtimeLen, v)) {
        return makeError(ErrorCode::CorruptedArchive, "bad tar mtime field");
    }
    h.mtime = v;
    h.typeFlag = static_cast<char>(block[kType]);
    h.linkName = cstr(block + kLink, kLinkLen);
    std::string name = cstr(block + kName, kNameLen);
    if (h.ustar && !h.gnu) {
        const std::string prefix = cstr(block + kPrefix, kPrefixLen);
        if (!prefix.empty()) {
            name = prefix + "/" + name;
        }
    }
    h.name = std::move(name);
    if (h.ustar) {
        h.userName = cstr(block + kUname, kOwnerLen);
        h.groupName = cstr(block + kGname, kOwnerLen);
    }
    return h;
}

Result<std::map<std::string, std::string>> parsePaxRecords(std::string_view data) {
    std::map<std::string, std::string> records;
    usize pos = 0;
    while (pos < data.size()) {
        if (data[pos] == '\0') {
            break; // 일부 구현이 NUL 로 채운다
        }
        const usize space = data.find(' ', pos);
        if (space == std::string_view::npos) {
            return makeError(ErrorCode::CorruptedArchive, "bad pax record length");
        }
        u64 len = 0;
        const auto [ptr, ec] = std::from_chars(data.data() + pos, data.data() + space, len);
        if (ec != std::errc{} || ptr != data.data() + space || len < 5 || len > data.size() - pos) {
            return makeError(ErrorCode::CorruptedArchive, "bad pax record length");
        }
        const std::string_view rec = data.substr(pos, static_cast<usize>(len));
        if (rec.back() != '\n') {
            return makeError(ErrorCode::CorruptedArchive, "pax record does not end with newline");
        }
        const std::string_view kv = rec.substr(space - pos + 1, rec.size() - (space - pos + 1) - 1);
        const usize eq = kv.find('=');
        if (eq == std::string_view::npos || eq == 0) {
            return makeError(ErrorCode::CorruptedArchive, "bad pax record");
        }
        records[std::string(kv.substr(0, eq))] = std::string(kv.substr(eq + 1));
        pos += static_cast<usize>(len);
    }
    return records;
}

bool fitsUstar(const TarWriteFields& f) noexcept {
    // USTAR 이름 필드에는 인코딩 정보가 없다 — ASCII 가 아니면 pax path/linkpath (UTF-8 로 정의됨) 를 쓴다.
    // (Windows bsdtar 등은 USTAR 의 비 ASCII 바이트를 지역 코드 페이지로 해석한다)
    const auto ascii = [](std::string_view s) {
        return std::ranges::all_of(s, [](char c) { return static_cast<unsigned char>(c) < 0x80; });
    };
    if (!ascii(f.name) || !ascii(f.linkName)) {
        return false;
    }
    if (f.linkName.size() > kLinkLen) {
        return false;
    }
    if (f.name.size() <= kNameLen) {
        return true;
    }
    // prefix (≤155) + '/' + name (≤100) 로 나눌 수 있는가
    for (usize slash = f.name.rfind('/'); slash != std::string::npos && slash > 0;
         slash = f.name.rfind('/', slash - 1)) {
        if (slash <= kPrefixLen && f.name.size() - slash - 1 <= kNameLen && f.name.size() - slash - 1 > 0) {
            return true;
        }
        if (slash == 0) {
            break;
        }
    }
    return false;
}

void buildTarHeader(const TarWriteFields& f, std::byte* block) noexcept {
    std::memset(block, 0, kTarBlock);
    auto put = [&](usize off, usize len, std::string_view s) {
        if (!s.empty()) { // 빈 string_view 의 data() 는 nullptr 일 수 있다 (memcpy 에 넘기면 UB)
            std::memcpy(block + off, s.data(), std::min(len, s.size()));
        }
    };
    std::string_view name = f.name;
    std::string_view prefix;
    if (name.size() > kNameLen) {
        for (usize slash = f.name.rfind('/'); slash != std::string::npos && slash > 0;
             slash = f.name.rfind('/', slash - 1)) {
            if (slash <= kPrefixLen && f.name.size() - slash - 1 <= kNameLen && f.name.size() - slash - 1 > 0) {
                prefix = std::string_view(f.name).substr(0, slash);
                name = std::string_view(f.name).substr(slash + 1);
                break;
            }
            if (slash == 0) {
                break;
            }
        }
    }
    put(kName, kNameLen, name);
    writeOctal(block + kMode, 8, f.mode & 07777);
    writeOctal(block + kUid, 8, f.uid);
    writeOctal(block + kGid, 8, f.gid);
    writeOctal(block + kSize, kSizeLen, f.size);
    writeOctal(block + kMtime, kMtimeLen, f.mtime < 0 ? 0 : static_cast<u64>(f.mtime));
    block[kType] = static_cast<std::byte>(f.typeFlag);
    put(kLink, kLinkLen, f.linkName);
    std::memcpy(block + kMagic, "ustar\0" "00", 8);
    put(kUname, kOwnerLen, f.userName);
    put(kGname, kOwnerLen, f.groupName);
    put(kPrefix, kPrefixLen, prefix);
    // 체크섬: 6 자리 8 진 + NUL + 공백
    const u32 sum = sumUnsigned(block);
    std::byte chk[8];
    writeOctal(chk, 7, sum);
    std::memcpy(block + kChksum, chk, 7);
    block[kChksum + 7] = std::byte{' '};
}

std::string paxRecord(std::string_view key, std::string_view value) {
    // 길이는 자기 자신의 자릿수를 포함한다
    const usize body = 1 + key.size() + 1 + value.size() + 1; // ' ' key '=' value '\n'
    usize len = body + 1;
    for (;;) {
        const usize digits = std::to_string(len).size();
        if (body + digits == len) {
            break;
        }
        len = body + digits;
    }
    std::string r = std::to_string(len);
    r.push_back(' ');
    r.append(key);
    r.push_back('=');
    r.append(value);
    r.push_back('\n');
    return r;
}

// ---- TarParser ------------------------------------------------------------------

Status TarParser::readBlock(std::byte* block) {
    if (auto s = readExact(in_, ByteSpan(block, kTarBlock)); !s) {
        return s;
    }
    position_ += kTarBlock;
    return {};
}

Status TarParser::skip(u64 bytes) {
    if (fastSkip_ != nullptr && bytes > 0) {
        if (auto s = fastSkip_->skip(bytes); !s) {
            return s;
        }
        position_ += bytes;
        return {};
    }
    std::array<std::byte, 16 * 1024> buf{};
    while (bytes > 0) {
        const usize want = static_cast<usize>(std::min<u64>(bytes, buf.size()));
        auto n = in_.read(ByteSpan(buf.data(), want));
        if (!n) {
            return std::unexpected(n.error());
        }
        if (*n == 0) {
            return makeError(ErrorCode::TruncatedArchive, "tar archive ends inside an entry");
        }
        bytes -= *n;
        position_ += *n;
    }
    return {};
}

Result<std::string> TarParser::readMetaData(u64 size, u64& metaTotal) {
    if (size > options_.limits.maxMetadataSize || metaTotal + size > options_.limits.maxMetadataSize) {
        return makeError(ErrorCode::LimitExceeded, "tar extended header too large", "maxMetadataSize");
    }
    metaTotal += size;
    std::string data(static_cast<usize>(size), '\0');
    if (auto s = readExact(in_, ByteSpan(reinterpret_cast<std::byte*>(data.data()), data.size())); !s) {
        return std::unexpected(s.error());
    }
    position_ += size;
    const u64 pad = (kTarBlock - size % kTarBlock) % kTarBlock;
    if (auto s = skip(pad); !s) {
        return std::unexpected(s.error());
    }
    return data;
}

Result<usize> TarParser::readData(ByteSpan out) {
    if (dataRemaining_ == 0 || out.empty()) {
        return usize{0};
    }
    const usize want = static_cast<usize>(std::min<u64>(out.size(), dataRemaining_));
    auto n = in_.read(out.first(want));
    if (!n) {
        return n;
    }
    if (*n == 0) {
        return makeError(ErrorCode::TruncatedArchive, "tar archive ends inside entry data");
    }
    dataRemaining_ -= *n;
    position_ += *n;
    return n;
}

Result<std::optional<TarParser::Entry>> TarParser::next() {
    if (ended_) {
        return std::optional<Entry>{};
    }
    if (auto s = skip(dataRemaining_ + padding_); !s) {
        return std::unexpected(s.error());
    }
    dataRemaining_ = 0;
    padding_ = 0;

    std::map<std::string, std::string> pax;
    std::optional<std::string> longName, longLink;
    u64 metaTotal = 0;
    std::array<std::byte, kTarBlock> block{};
    for (;;) {
        const u64 headerOffset = position_;
        // 끝: 블록 경계에서의 EOF 도 끝으로 받아 준다 (끝 블록을 빠뜨린 구현)
        auto n = in_.read(ByteSpan(block.data(), block.size()));
        if (!n) {
            return std::unexpected(n.error());
        }
        if (*n == 0) {
            if (!pax.empty() || longName || longLink) {
                return makeError(ErrorCode::TruncatedArchive, "tar archive ends after an extended header");
            }
            ended_ = true;
            return std::optional<Entry>{};
        }
        if (*n < block.size()) {
            if (auto s = readExact(in_, ByteSpan(block.data() + *n, block.size() - *n)); !s) {
                return std::unexpected(s.error());
            }
        }
        position_ += kTarBlock;
        if (isZeroBlock(block.data())) {
            if (!pax.empty() || longName || longLink) {
                return makeError(ErrorCode::CorruptedArchive, "extended header without an entry");
            }
            ended_ = true; // 두 번째 0 블록과 그 뒤 채움은 읽지 않는다
            return std::optional<Entry>{};
        }
        auto h = parseTarHeader(block.data());
        if (!h) {
            return std::unexpected(h.error());
        }
        const char t = h->typeFlag;
        if (t == 'x' || t == 'g' || t == 'L' || t == 'K') {
            auto data = readMetaData(h->size, metaTotal);
            if (!data) {
                return std::unexpected(data.error());
            }
            if (t == 'L' || t == 'K') {
                std::string s = std::move(*data);
                while (!s.empty() && s.back() == '\0') {
                    s.pop_back();
                }
                (t == 'L' ? longName : longLink) = std::move(s);
            } else {
                auto recs = parsePaxRecords(*data);
                if (!recs) {
                    return std::unexpected(recs.error());
                }
                for (auto& [k, v] : *recs) {
                    (t == 'x' ? pax : globalPax_)[k] = v;
                }
            }
            continue;
        }

        // 일반 엔트리
        Entry e;
        e.headerOffset = headerOffset;
        auto& info = e.info;
        info.index = count_;
        std::string name = h->name;
        std::string link = h->linkName;
        u64 size = h->size;
        i64 mtime = h->mtime;
        u32 uid = h->uid, gid = h->gid;
        std::string uname = h->userName, gname = h->groupName;
        auto applyPax = [&](const std::map<std::string, std::string>& m) -> Status {
            for (const auto& [k, v] : m) {
                if (k == "path") {
                    name = v;
                } else if (k == "linkpath") {
                    link = v;
                } else if (k == "size") {
                    u64 s = 0;
                    auto [p, ec] = std::from_chars(v.data(), v.data() + v.size(), s);
                    if (ec != std::errc{} || p != v.data() + v.size()) {
                        return makeError(ErrorCode::CorruptedArchive, "bad pax size");
                    }
                    size = s;
                } else if (k == "mtime") {
                    i64 s = 0;
                    const usize dot = v.find('.');
                    const std::string_view whole = std::string_view(v).substr(0, dot);
                    auto [p, ec] = std::from_chars(whole.data(), whole.data() + whole.size(), s);
                    if (ec == std::errc{} && p == whole.data() + whole.size()) {
                        mtime = s;
                    }
                } else if (k == "uid" || k == "gid") {
                    u32 s = 0;
                    auto [p, ec] = std::from_chars(v.data(), v.data() + v.size(), s);
                    if (ec == std::errc{}) {
                        (k == "uid" ? uid : gid) = s;
                    }
                } else if (k == "uname") {
                    uname = v;
                } else if (k == "gname") {
                    gname = v;
                }
            }
            return {};
        };
        if (auto s = applyPax(globalPax_); !s) {
            return std::unexpected(s.error());
        }
        if (auto s = applyPax(pax); !s) {
            return std::unexpected(s.error());
        }
        if (longName) {
            name = *longName;
        }
        if (longLink) {
            link = *longLink;
        }

        bool dataless = false;
        switch (t) {
        case '0':
        case '\0':
        case '7':
            info.type = EntryType::File;
            break;
        case '1':
            info.type = EntryType::Hardlink;
            dataless = true;
            break;
        case '2':
            info.type = EntryType::Symlink;
            dataless = true;
            break;
        case '5':
            info.type = EntryType::Directory;
            dataless = true;
            break;
        case 'D': // GNU dumpdir — 데이터는 목록 (건너뛴다)
            info.type = EntryType::Directory;
            break;
        case '3':
        case '4':
        case '6':
            info.type = EntryType::Other;
            dataless = true;
            break;
        default:
            info.type = EntryType::Other; // 알 수 없는 형식 · GNU sparse ('S') 등은 추출하지 않는다
            info.supported = false;
            break;
        }
        if (info.type == EntryType::File && !name.empty() && name.back() == '/') {
            info.type = EntryType::Directory; // 옛 tar: 끝 '/' 디렉터리
        }
        info.formatMethod = static_cast<u8>(t);
        // 데이터 크기: 링크 · 디렉터리 · 장치는 헤더 크기를 데이터로 갖지 않는다 (POSIX: 링크는 0 이어야 한다)
        const u64 stored = dataless ? 0 : size;
        if (stored > options_.limits.maxEntrySize && info.type == EntryType::File) {
            return makeError(ErrorCode::LimitExceeded, "entry larger than maxEntrySize", name);
        }
        info.uncompressedSize = info.type == EntryType::File ? stored : 0;
        info.compressedSize = info.uncompressedSize;
        info.modifiedTime = mtime;
        info.permissions = h->mode & 07777;
        info.uid = uid;
        info.gid = gid;
        info.userName = std::move(uname);
        info.groupName = std::move(gname);
        info.linkTarget = info.isLink() ? link : std::string{};
        info.compression = ArchiveCompression::None;

        EntryLocation loc;
        if (auto s = assignEntryPath(info, loc, name, options_); !s) {
            return std::unexpected(s.error());
        }
        e.unsafeName = loc.unsafeName;
        e.nameError = loc.nameError;
        e.dataOffset = position_;
        dataRemaining_ = stored;
        padding_ = (kTarBlock - stored % kTarBlock) % kTarBlock;
        if (info.type != EntryType::File) {
            // 파일이 아닌 엔트리의 데이터 (dumpdir · 알 수 없는 형식) 는 건너뛴다
        }
        ++count_;
        if (count_ > options_.limits.maxEntryCount) {
            return makeError(ErrorCode::LimitExceeded, "too many entries", "maxEntryCount");
        }
        return std::optional<Entry>{std::move(e)};
    }
}

} // namespace archivoryta::detail
