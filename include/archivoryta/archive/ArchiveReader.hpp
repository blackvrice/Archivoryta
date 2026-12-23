#pragma once
// ArchiveReader — 색인 기반 아카이브 읽기 (탐색 가능한 소스: 파일 · 메모리 · RandomAccessInput). docs/ArchiveReader.md
//
//   auto reader = archivoryta::ArchiveReader::open("assets.zip");
//   if (!reader) return 1;
//   for (const auto& e : reader->entries()) { /* e.path, e.uncompressedSize ... */ }
//   auto png = reader->readEntry("textures/player.png");           // Result<std::vector<std::byte>>
//   auto sum = reader->extractAll("./output");                       // Result<ExtractSummary>
//
// 형식별 접근 특성 (randomAccess()):
//   ZIP — 중앙 디렉터리로 색인, 엔트리를 바로 연다.
//   TAR (압축 없음) — 열 때 헤더를 한 번 훑어 색인, 엔트리를 바로 연다.
//   TAR.GZ · TAR.ZST · TAR.LZ4 — 열 때 전체를 한 번 해제하며 색인한다. openEntry 는 처음부터 다시 해제한다 (O(아카이브 크기)).
//     여러 엔트리를 읽을 때는 extractAll · verify (한 번에 순차 처리) 또는 ArchiveStreamReader 를 쓴다.
//
// 보안: 모든 엔트리 경로는 열 때 정규화 · 검증된다 (ArchivePath). 읽기는 실제 해제 바이트 수로 크기 · 압축률 · CRC 를 검증한다.
// 추출은 ExtractOptions 의 정책 (덮어쓰기 Reject · 링크 Reject 기본) 으로, 대상 폴더 밖에 아무것도 쓰지 않는다 (docs/Security.md).
//
// 스레드 안전: 열린 뒤 const 멤버 함수는 여러 스레드에서 동시에 불러도 된다 (읽기 전용 색인 · 소스 읽기는 내부에서 직렬화하거나
// concurrentReads 소스는 동시에). 이동 가능, 복사 불가. openEntry 가 돌려준 스트림은 reader 보다 오래 살아도 된다 (상태를 공유한다).

#include <filesystem>
#include <memory>
#include <string_view>
#include <vector>

#include <archivoryta/archive/ArchiveEntry.hpp>
#include <archivoryta/archive/ArchiveOptions.hpp>
#include <archivoryta/stream/Stream.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

namespace detail {
struct ReaderState;
struct EntryStreamState;
struct ReaderAccess;
} // namespace detail

// 엔트리 데이터 스트림 (해제된 원본). EOF 에서 크기 · CRC32 를 검증한다 — 불일치면 마지막 read 가 오류
// (ChecksumMismatch · CorruptedArchive). 검증 전에 받은 데이터는 아직 믿을 수 없다: 끝까지 읽어 EOF (0) 를 받아야 완료다.
class ARCHIVORYTA_API EntryReadStream final : public InputStream {
public:
    ~EntryReadStream() override;
    EntryReadStream(const EntryReadStream&) = delete;
    EntryReadStream& operator=(const EntryReadStream&) = delete;

    [[nodiscard]] Result<usize> read(ByteSpan out) override;
    [[nodiscard]] std::optional<u64> remaining() const noexcept override;
    [[nodiscard]] const ArchiveEntryInfo& entry() const noexcept;
    [[nodiscard]] u64 bytesRead() const noexcept;

    explicit EntryReadStream(std::unique_ptr<detail::EntryStreamState> state) noexcept;

private:
    std::unique_ptr<detail::EntryStreamState> state_;
};

class ARCHIVORYTA_API ArchiveReader {
public:
    [[nodiscard]] static Result<ArchiveReader> open(const std::filesystem::path& path,
                                                    const ArchiveOptions& options = {});
    // 메모리 (빌린다 — reader 와 reader 가 만든 모든 스트림보다 오래 살아야 한다)
    [[nodiscard]] static Result<ArchiveReader> openMemory(ConstByteSpan data, const ArchiveOptions& options = {});
    // 메모리 (소유한다). 크기가 limits.maxMemoryUsage 를 넘으면 LimitExceeded
    [[nodiscard]] static Result<ArchiveReader> openMemory(std::vector<std::byte> data,
                                                          const ArchiveOptions& options = {});
    // 사용자 소스 (공유 소유)
    [[nodiscard]] static Result<ArchiveReader> open(std::shared_ptr<RandomAccessInput> input,
                                                    const ArchiveOptions& options = {});

    ArchiveReader(ArchiveReader&&) noexcept;
    ArchiveReader& operator=(ArchiveReader&&) noexcept;
    ArchiveReader(const ArchiveReader&) = delete;
    ArchiveReader& operator=(const ArchiveReader&) = delete;
    ~ArchiveReader();

    [[nodiscard]] ArchiveFormat format() const noexcept;
    [[nodiscard]] bool randomAccess() const noexcept;
    [[nodiscard]] const ArchiveOptions& options() const noexcept;
    [[nodiscard]] ArchiveMetadata metadata() const;

    // 전체 엔트리 (아카이브 순서). 이름이 안전하지 않은 엔트리는 tolerateUnsafeNames 일 때만 있고 path 가 비어 있다
    [[nodiscard]] const std::vector<ArchiveEntryInfo>& entries() const noexcept;
    // 경로로 찾는다 (질의도 정규화한다: "./a\\b" == "a/b"). 디렉터리는 끝 '/' 가 있어도 된다. 없으면 nullptr
    [[nodiscard]] const ArchiveEntryInfo* find(std::string_view path) const;
    // 파일 · 디렉터리 존재 (명시적 디렉터리 엔트리가 없어도 하위 엔트리가 있으면 디렉터리로 본다)
    [[nodiscard]] bool exists(std::string_view path) const;
    [[nodiscard]] bool isDirectory(std::string_view path) const;
    // directory ("" = 루트) 아래 엔트리. recursive=false 면 바로 아래만 (암시적 디렉터리는 포함하지 않는다 — VFS 를 쓴다)
    [[nodiscard]] std::vector<const ArchiveEntryInfo*> list(std::string_view directory, bool recursive = false) const;
    // globMatch 패턴 ("*.png", "textures/**.png")
    [[nodiscard]] std::vector<const ArchiveEntryInfo*> search(std::string_view pattern) const;

    [[nodiscard]] Result<std::unique_ptr<EntryReadStream>> openEntry(std::string_view path) const;
    [[nodiscard]] Result<std::unique_ptr<EntryReadStream>> openEntry(const ArchiveEntryInfo& entry) const;
    // 엔트리 전체를 메모리로 (limits.maxMemoryUsage · maxEntrySize 이하만)
    [[nodiscard]] Result<std::vector<std::byte>> readEntry(std::string_view path) const;
    // 사용자 버퍼로. 엔트리가 더 크면 BufferTooSmall (버퍼 내용은 정의되지 않음). 쓴 바이트 수
    [[nodiscard]] Result<u64> readEntryInto(std::string_view path, ByteSpan out) const;

    // 엔트리 하나를 destination 아래 (엔트리 경로 그대로) 에 추출한다
    [[nodiscard]] Result<ExtractSummary> extractEntry(std::string_view path, const std::filesystem::path& destination,
                                                      const ExtractOptions& options = {}) const;
    [[nodiscard]] Result<ExtractSummary> extractAll(const std::filesystem::path& destination,
                                                    const ExtractOptions& options = {}) const;
    // 무결성 검증 — 구조 + (checkData) 모든 엔트리의 해제 · CRC · 크기. 손상은 오류가 아니라 보고서의 issues 로
    // (취소 · 소스 IO 오류만 Result 오류)
    [[nodiscard]] Result<VerifyReport> verify(const VerifyOptions& options = {}) const;

    // 엔트리를 아카이브로 연다 (메모리로 읽는다 — maxMemoryUsage). 깊이는 limits.maxNestingDepth 까지
    [[nodiscard]] Result<ArchiveReader> openNested(std::string_view path, const ArchiveOptions& options = {}) const;
    [[nodiscard]] u64 nestingDepth() const noexcept;

private:
    friend struct detail::ReaderAccess;
    explicit ArchiveReader(std::shared_ptr<detail::ReaderState> state) noexcept;
    std::shared_ptr<detail::ReaderState> state_;
};

} // namespace archivoryta
