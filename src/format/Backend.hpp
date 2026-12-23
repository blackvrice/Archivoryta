#pragma once
// 형식 백엔드 내부 인터페이스 — 새 형식은 index*/FormatWriter 를 구현해 FormatRegistry 에 연결한다.

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <archivoryta/archive/ArchiveEntry.hpp>
#include <archivoryta/archive/ArchiveOptions.hpp>
#include <archivoryta/stream/Stream.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

// 소스 접근 — concurrentReads 가 아니면 readAt 을 직렬화한다
class SharedSource {
public:
    explicit SharedSource(std::shared_ptr<RandomAccessInput> input) noexcept
        : input_(std::move(input)), concurrent_(input_->concurrentReads()) {}
    [[nodiscard]] u64 size() const noexcept { return input_->size(); }
    [[nodiscard]] Result<usize> readAt(u64 offset, ByteSpan out) {
        if (concurrent_) {
            return input_->readAt(offset, out);
        }
        std::lock_guard lock(mutex_);
        return input_->readAt(offset, out);
    }
    [[nodiscard]] Status readExactAt(u64 offset, ByteSpan out);

private:
    std::shared_ptr<RandomAccessInput> input_;
    bool concurrent_;
    std::mutex mutex_;
};

// [offset, offset + length) 범위를 순차로 읽는 스트림 (버퍼링). 범위 끝 전에 소스가 끝나면 TruncatedArchive
class RangeInput final : public InputStream {
public:
    RangeInput(std::shared_ptr<SharedSource> source, u64 offset, u64 length);
    [[nodiscard]] Result<usize> read(ByteSpan out) override;
    [[nodiscard]] std::optional<u64> remaining() const noexcept override { return length_ - pos_; }
    // 읽지 않고 건너뛴다. 범위를 넘으면 TruncatedArchive
    [[nodiscard]] Status skip(u64 bytes);

private:
    std::shared_ptr<SharedSource> source_;
    u64 offset_;
    u64 length_;
    u64 pos_ = 0;
    std::vector<std::byte> buffer_;
    usize bufPos_ = 0;
    usize bufLen_ = 0;
};

// 읽은 바이트를 센다 (압축 TAR 외곽 압축률 검사)
class CountingInput final : public InputStream {
public:
    explicit CountingInput(InputStream& inner) noexcept : inner_(inner) {}
    [[nodiscard]] Result<usize> read(ByteSpan out) override {
        auto n = inner_.read(out);
        if (n) {
            count_ += *n;
        }
        return n;
    }
    [[nodiscard]] u64 count() const noexcept { return count_; }

private:
    InputStream& inner_;
    u64 count_ = 0;
};

// 해제 출력 / 압축 입력 비율과 총량을 검사한다 (TAR.* 외곽 압축 — zip bomb 방어)
class RatioGuardInput final : public InputStream {
public:
    RatioGuardInput(std::unique_ptr<InputStream> decoded, std::shared_ptr<CountingInput> compressed,
                    const ArchiveLimits& limits) noexcept
        : decoded_(std::move(decoded)), compressed_(std::move(compressed)), limits_(limits) {}
    [[nodiscard]] Result<usize> read(ByteSpan out) override;

private:
    std::unique_ptr<InputStream> decoded_;
    std::shared_ptr<CountingInput> compressed_;
    ArchiveLimits limits_;
    u64 produced_ = 0;
};

// 엔트리 위치 (형식별)
struct EntryLocation {
    u64 headerOffset = 0;  // ZIP: 로컬 헤더 오프셋 (prefix 포함 절대값). TAR: 헤더 블록 오프셋 (해제된 TAR 스트림 기준)
    u64 dataOffset = 0;    // TAR: 데이터 시작. ZIP: 0 (로컬 헤더를 읽어 정한다)
    u16 zipFlags = 0;
    u16 centralNameLength = 0;
    std::string centralName; // ZIP: 원본 이름 바이트 (로컬 헤더와 비교)
    bool unsafeName = false;
    std::string nameError;
};

class ReaderBackend {
public:
    virtual ~ReaderBackend() = default;
    [[nodiscard]] virtual bool randomAccess() const noexcept = 0;
    // 엔트리 원본 데이터 스트림 (ZIP: 해제까지, 검증 없음 — EntryReadStream 이 크기 · CRC 를 검증한다)
    [[nodiscard]] virtual Result<std::unique_ptr<InputStream>> openData(const ArchiveEntryInfo& entry,
                                                                        const EntryLocation& location) = 0;
    // 모든 엔트리를 아카이브 순서로 한 번 훑는다 (추출 · 검증). data 는 파일 엔트리에만 (그 밖은 nullptr).
    // 기본 구현: openData 반복. 압축 TAR 는 한 번의 해제로.
    using ScanCallback = std::function<Status(usize index, InputStream* data)>;
    [[nodiscard]] virtual Status scan(const std::vector<ArchiveEntryInfo>& entries,
                                      const std::vector<EntryLocation>& locations, const ScanCallback& callback);
    // 형식별 추가 검증 (ZIP Data Descriptor 대조 등). 문제 없으면 성공
    [[nodiscard]] virtual Status verifyEntryStructure(const ArchiveEntryInfo& entry, const EntryLocation& location) {
        (void)entry;
        (void)location;
        return {};
    }
};

struct IndexResult {
    std::vector<ArchiveEntryInfo> entries;
    std::vector<EntryLocation> locations;
    ArchiveMetadata metadata;
    std::unique_ptr<ReaderBackend> backend;
};

// 엔트리 이름을 정규화해 넣는다. 실패: tolerateUnsafeNames 면 unsafeName 표시, 아니면 오류 (context = 원래 이름)
[[nodiscard]] Status assignEntryPath(ArchiveEntryInfo& entry, EntryLocation& location, std::string_view rawUtf8,
                                     const ArchiveOptions& options);

[[nodiscard]] Result<IndexResult> indexZip(std::shared_ptr<SharedSource> source, const ArchiveOptions& options);
[[nodiscard]] Result<IndexResult> indexTar(std::shared_ptr<SharedSource> source, ArchiveCompression outer,
                                           const ArchiveOptions& options);

// ---- 쓰기 -------------------------------------------------------------------------------------

struct PendingEntry {
    std::string path;            // 정규형
    EntryType type = EntryType::File;
    std::optional<u64> size;     // 알면 (Directory · Symlink 는 0)
    std::string linkTarget;
    ArchiveCompression compression = ArchiveCompression::None;
    std::optional<int> level;
    i64 modifiedTime = 0;
    u32 permissions = 0644;
    std::string comment;
};

class FormatWriter {
public:
    virtual ~FormatWriter() = default;
    [[nodiscard]] virtual Status beginEntry(const PendingEntry& entry) = 0;
    [[nodiscard]] virtual Status writeData(ConstByteSpan data) = 0;
    [[nodiscard]] virtual Status endEntry() = 0;
    // 미리 압축한 데이터로 엔트리 하나를 쓴다 (ZIP 작은 엔트리). 지원하지 않으면 UnsupportedFeature
    [[nodiscard]] virtual Status writePrecompressed(const PendingEntry& entry, ConstByteSpan stored, u32 crc,
                                                    u64 uncompressedSize) {
        (void)entry;
        (void)stored;
        (void)crc;
        (void)uncompressedSize;
        return makeError(ErrorCode::UnsupportedFeature, "precompressed entries not supported");
    }
    [[nodiscard]] virtual bool supportsPrecompressed() const noexcept { return false; }
    [[nodiscard]] virtual Status finish(std::string_view archiveComment) = 0;
    [[nodiscard]] virtual bool usedZip64() const noexcept { return false; }
};

struct WriterContext {
    bool deterministic = false;
};

[[nodiscard]] Result<std::unique_ptr<FormatWriter>> makeZipWriter(OutputStream& out, const WriterContext& context);
// out 은 TAR 바이트를 받는다 (외곽 압축은 호출자가 감싼다). seekable 이면 크기를 모르는 엔트리 헤더를 나중에 고친다
[[nodiscard]] Result<std::unique_ptr<FormatWriter>> makeTarWriter(OutputStream& out, const WriterContext& context);

} // namespace archivoryta::detail
