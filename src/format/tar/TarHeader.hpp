#pragma once
// TAR 헤더 (POSIX USTAR + 읽기: GNU · pax 확장 일부). 블록 512 바이트.

#include <map>
#include <optional>
#include <string>

#include <archivoryta/archive/ArchiveEntry.hpp>
#include <archivoryta/archive/ArchiveOptions.hpp>
#include <archivoryta/stream/Stream.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

class RangeInput;

inline constexpr usize kTarBlock = 512;
inline constexpr usize kTarRecord = 10240; // 기본 레코드 (블록 20 개) — 쓰기 시 끝을 이 배수로 채운다

struct TarHeader {
    std::string name;      // prefix + '/' + name (USTAR)
    std::string linkName;
    char typeFlag = '0';
    u32 mode = 0;
    u32 uid = 0;
    u32 gid = 0;
    u64 size = 0;
    i64 mtime = 0;
    std::string userName;
    std::string groupName;
    bool ustar = false;    // "ustar" magic (POSIX 또는 GNU)
    bool gnu = false;      // "ustar  " GNU magic
};

[[nodiscard]] bool isZeroBlock(const std::byte* block) noexcept;
// 헤더 체크섬 검사 (부호 없는 합 · 옛 구현의 부호 있는 합 모두 허용)
[[nodiscard]] bool tarChecksumValid(const std::byte* block) noexcept;
// 블록 하나를 해석한다. 체크섬 · 숫자 필드 오류는 CorruptedArchive
[[nodiscard]] Result<TarHeader> parseTarHeader(const std::byte* block);
// 형식 감지용: 그럴듯한 TAR 헤더인가 (체크섬 + 숫자 필드)
[[nodiscard]] bool looksLikeTarHeader(const std::byte* block) noexcept;

// pax 확장 헤더 레코드 ("<len> <key>=<value>\n"...) — 잘못된 레코드는 CorruptedArchive
[[nodiscard]] Result<std::map<std::string, std::string>> parsePaxRecords(std::string_view data);

// 쓰기: USTAR 헤더 블록을 만든다. name 이 USTAR 에 맞지 않으면 nullopt (호출자가 pax 를 쓴다)
struct TarWriteFields {
    std::string name;
    std::string linkName;
    char typeFlag = '0';
    u32 mode = 0644;
    u32 uid = 0;
    u32 gid = 0;
    u64 size = 0;
    i64 mtime = 0;
    std::string userName;
    std::string groupName;
};
// name · linkName 이 USTAR 필드에 들어가면 true (pax 가 필요 없다)
[[nodiscard]] bool fitsUstar(const TarWriteFields& fields) noexcept;
// 블록을 만든다. fitsUstar 가 아니면 이름을 잘라 넣는다 (pax 헤더가 앞에 있다고 가정)
void buildTarHeader(const TarWriteFields& fields, std::byte* block) noexcept;
// pax 레코드 하나 ("<len> key=value\n")
[[nodiscard]] std::string paxRecord(std::string_view key, std::string_view value);

// 순차 TAR 파서: 헤더 · 확장 헤더를 읽고, 현재 엔트리 데이터를 읽게 해 준다
class TarParser {
public:
    // fastSkip: 탐색 가능한 원본 (압축 없는 TAR) 이면 데이터를 읽지 않고 건너뛴다
    TarParser(InputStream& input, const ArchiveOptions& options, RangeInput* fastSkip = nullptr) noexcept
        : in_(input), options_(options), fastSkip_(fastSkip) {}

    struct Entry {
        ArchiveEntryInfo info;
        u64 headerOffset = 0;
        u64 dataOffset = 0;
        bool unsafeName = false;
        std::string nameError;
    };
    // 다음 엔트리. 끝이면 nullopt. 현재 엔트리의 남은 데이터 · 채움은 건너뛴다
    [[nodiscard]] Result<std::optional<Entry>> next();
    // 현재 엔트리 데이터 (헤더의 크기만큼)
    [[nodiscard]] Result<usize> readData(ByteSpan out);
    [[nodiscard]] u64 dataRemaining() const noexcept { return dataRemaining_; }
    [[nodiscard]] u64 position() const noexcept { return position_; }
    [[nodiscard]] u64 entryCount() const noexcept { return count_; }

private:
    [[nodiscard]] Status skip(u64 bytes);
    [[nodiscard]] Status readBlock(std::byte* block);
    [[nodiscard]] Result<std::string> readMetaData(u64 size, u64& metaTotal);

    InputStream& in_;
    const ArchiveOptions& options_;
    RangeInput* fastSkip_ = nullptr;
    u64 position_ = 0;       // TAR 스트림 안 위치
    u64 dataRemaining_ = 0;  // 현재 엔트리의 읽지 않은 데이터
    u64 padding_ = 0;        // 데이터 뒤 채움
    u64 count_ = 0;
    bool ended_ = false;
    std::map<std::string, std::string> globalPax_;
};

} // namespace archivoryta::detail
