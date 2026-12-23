#pragma once
// 테스트 도우미 — 임시 폴더, 원시 ZIP · TAR 바이트 생성기 (악성 · 손상 아카이브를 직접 만든다).

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include <archivoryta/Archivoryta.hpp>

namespace testsupport {

namespace fs = std::filesystem;
using archivoryta::u16;
using archivoryta::u32;
using archivoryta::u64;
using Bytes = std::vector<std::byte>;

inline Bytes bytes(std::string_view s) {
    Bytes b(s.size());
    if (!s.empty()) {
        std::memcpy(b.data(), s.data(), s.size());
    }
    return b;
}

inline std::string str(const Bytes& b) {
    return std::string(reinterpret_cast<const char*>(b.data()), b.size());
}

inline Bytes randomBytes(size_t n, u32 seed = 1234) {
    std::mt19937 rng(seed);
    Bytes b(n);
    for (auto& x : b) {
        x = static_cast<std::byte>(rng() & 0xFF);
    }
    return b;
}

inline Bytes compressibleBytes(size_t n) {
    Bytes b(n);
    const std::string_view text = "Archivoryta compressible test data. ";
    for (size_t i = 0; i < n; ++i) {
        b[i] = static_cast<std::byte>(text[i % text.size()]);
    }
    return b;
}

// 테스트마다 고유한 빈 폴더 (소멸 시 삭제)
class TempDir {
public:
    TempDir() {
        static std::atomic<u32> counter{0};
        std::random_device rd;
        path_ = fs::temp_directory_path() /
                ("arct-test-" + std::to_string(rd()) + "-" + std::to_string(counter.fetch_add(1)));
        fs::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    [[nodiscard]] const fs::path& path() const noexcept { return path_; }
    [[nodiscard]] fs::path operator/(std::string_view rel) const { return path_ / fs::path(std::u8string(
                                                                            reinterpret_cast<const char8_t*>(rel.data()), rel.size())); }

private:
    fs::path path_;
};

inline void writeFile(const fs::path& p, const Bytes& data) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

inline void writeFile(const fs::path& p, std::string_view text) {
    writeFile(p, bytes(text));
}

inline Bytes loadFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    const auto size = static_cast<size_t>(f.tellg());
    f.seekg(0);
    Bytes b(size);
    f.read(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>(size));
    return b;
}

// 결과의 오류 코드 (성공이면 0) — 성공을 기대하지 않은 곳에서 .error() 를 부르지 않도록
template <class R>
archivoryta::ErrorCode codeOf(const R& r) {
    return r ? static_cast<archivoryta::ErrorCode>(0) : r.error().code;
}

// ---- 원시 ZIP -------------------------------------------------------------------------------

inline void put16(Bytes& b, u16 v) {
    b.push_back(static_cast<std::byte>(v & 0xFF));
    b.push_back(static_cast<std::byte>(v >> 8));
}
inline void put32(Bytes& b, u32 v) {
    for (int i = 0; i < 4; ++i) {
        b.push_back(static_cast<std::byte>((v >> (8 * i)) & 0xFF));
    }
}
inline void put64(Bytes& b, u64 v) {
    for (int i = 0; i < 8; ++i) {
        b.push_back(static_cast<std::byte>((v >> (8 * i)) & 0xFF));
    }
}
inline void append(Bytes& b, std::string_view s) {
    for (char c : s) {
        b.push_back(static_cast<std::byte>(c));
    }
}
inline void append(Bytes& b, const Bytes& s) {
    b.insert(b.end(), s.begin(), s.end());
}

struct RawZipEntry {
    std::string name;
    Bytes stored;            // 저장된 (압축된) 바이트
    u16 method = 0;          // 0 Stored, 8 Deflated
    u32 crc = 0;
    u64 uncompressedSize = 0;
    u16 flags = 0x0800;      // UTF-8
    u16 madeBy = 0x031E;     // UNIX
    u32 externalAttributes = 0100644u << 16;
    std::string localName;   // 비면 name
    bool dataDescriptor = false;
    // 중앙 디렉터리에 적을 값 덮어쓰기 (손상 테스트)
    std::optional<u32> centralOffsetOverride;
    std::optional<u32> centralCompressedOverride;
    std::optional<u32> centralUncompressedOverride;
};

inline RawZipEntry storedEntry(std::string name, const Bytes& data) {
    RawZipEntry e;
    e.name = std::move(name);
    e.stored = data;
    e.crc = archivoryta::crc32(data);
    e.uncompressedSize = data.size();
    return e;
}

inline Bytes buildZip(const std::vector<RawZipEntry>& entries, std::string_view comment = {}) {
    Bytes out;
    std::vector<u32> offsets;
    for (const auto& e : entries) {
        offsets.push_back(static_cast<u32>(out.size()));
        const std::string& ln = e.localName.empty() ? e.name : e.localName;
        put32(out, 0x04034b50);
        put16(out, 20);
        put16(out, static_cast<u16>(e.flags | (e.dataDescriptor ? 0x08 : 0)));
        put16(out, e.method);
        put16(out, 0);
        put16(out, 0x21);
        put32(out, e.dataDescriptor ? 0 : e.crc);
        put32(out, e.dataDescriptor ? 0 : static_cast<u32>(e.stored.size()));
        put32(out, e.dataDescriptor ? 0 : static_cast<u32>(e.uncompressedSize));
        put16(out, static_cast<u16>(ln.size()));
        put16(out, 0);
        append(out, ln);
        append(out, e.stored);
        if (e.dataDescriptor) {
            put32(out, 0x08074b50);
            put32(out, e.crc);
            put32(out, static_cast<u32>(e.stored.size()));
            put32(out, static_cast<u32>(e.uncompressedSize));
        }
    }
    const u32 cdStart = static_cast<u32>(out.size());
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        put32(out, 0x02014b50);
        put16(out, e.madeBy);
        put16(out, 20);
        put16(out, static_cast<u16>(e.flags | (e.dataDescriptor ? 0x08 : 0)));
        put16(out, e.method);
        put16(out, 0);
        put16(out, 0x21);
        put32(out, e.crc);
        put32(out, e.centralCompressedOverride.value_or(static_cast<u32>(e.stored.size())));
        put32(out, e.centralUncompressedOverride.value_or(static_cast<u32>(e.uncompressedSize)));
        put16(out, static_cast<u16>(e.name.size()));
        put16(out, 0);
        put16(out, 0);
        put16(out, 0);
        put16(out, 0);
        put32(out, e.externalAttributes);
        put32(out, e.centralOffsetOverride.value_or(offsets[i]));
        append(out, e.name);
    }
    const u32 cdSize = static_cast<u32>(out.size()) - cdStart;
    put32(out, 0x06054b50);
    put16(out, 0);
    put16(out, 0);
    put16(out, static_cast<u16>(entries.size()));
    put16(out, static_cast<u16>(entries.size()));
    put32(out, cdSize);
    put32(out, cdStart);
    put16(out, static_cast<u16>(comment.size()));
    append(out, comment);
    return out;
}

// ---- 원시 TAR -------------------------------------------------------------------------------

struct RawTarEntry {
    std::string name;
    Bytes data;
    char type = '0';
    std::string linkName;
    u32 mode = 0644;
    u64 mtime = 1700000000;
    std::optional<u64> sizeOverride;
    bool corruptChecksum = false;
};

inline void putOctal(std::byte* field, size_t width, u64 value) {
    std::string s(width - 1, '0');
    for (size_t i = width - 1; i-- > 0 && value; value >>= 3) {
        s[i] = static_cast<char>('0' + (value & 7));
    }
    std::memcpy(field, s.data(), width - 1);
    field[width - 1] = std::byte{0};
}

inline Bytes tarHeader(const RawTarEntry& e) {
    Bytes h(512, std::byte{0});
    std::memcpy(h.data(), e.name.data(), std::min<size_t>(e.name.size(), 100));
    putOctal(h.data() + 100, 8, e.mode);
    putOctal(h.data() + 108, 8, 0);
    putOctal(h.data() + 116, 8, 0);
    putOctal(h.data() + 124, 12, e.sizeOverride.value_or(e.data.size()));
    putOctal(h.data() + 136, 12, e.mtime);
    std::memset(h.data() + 148, ' ', 8);
    h[156] = static_cast<std::byte>(e.type);
    std::memcpy(h.data() + 157, e.linkName.data(), std::min<size_t>(e.linkName.size(), 100));
    std::memcpy(h.data() + 257, "ustar", 6);
    std::memcpy(h.data() + 263, "00", 2);
    u32 sum = 0;
    for (auto b : h) {
        sum += static_cast<u32>(b);
    }
    if (e.corruptChecksum) {
        sum += 1;
    }
    std::string chk(7, '0');
    for (size_t i = 6; i-- > 0 && sum; sum >>= 3) {
        chk[i] = static_cast<char>('0' + (sum & 7));
    }
    std::memcpy(h.data() + 148, chk.data(), 6);
    h[154] = std::byte{0};
    h[155] = std::byte{' '};
    return h;
}

inline Bytes buildTar(const std::vector<RawTarEntry>& entries, bool endBlocks = true) {
    Bytes out;
    for (const auto& e : entries) {
        append(out, tarHeader(e));
        append(out, e.data);
        out.resize(out.size() + (512 - out.size() % 512) % 512, std::byte{0});
    }
    if (endBlocks) {
        out.resize(out.size() + 1024, std::byte{0});
    }
    return out;
}

// 메모리에 아카이브를 만든다
inline Bytes makeArchive(archivoryta::ArchiveFormat format,
                         const std::vector<std::pair<std::string, Bytes>>& files,
                         archivoryta::WriterOptions options = {}) {
    archivoryta::MemoryOutput out;
    auto w = archivoryta::ArchiveWriter::create(out, format, options);
    if (!w) {
        return {};
    }
    for (const auto& [name, data] : files) {
        if (!name.empty() && name.back() == '/') {
            if (!w->addDirectoryEntry(name)) {
                return {};
            }
        } else if (!w->addBuffer(name, data)) {
            return {};
        }
    }
    if (!w->finish()) {
        return {};
    }
    return out.take();
}

} // namespace testsupport
