#pragma once
// ArchiveWriter — 새 아카이브 생성. docs/ArchiveWriter.md
//
//   auto writer = archivoryta::ArchiveWriter::create("package.zip", archivoryta::ArchiveFormat::Zip);
//   if (!writer) return 1;
//   if (auto s = writer->addFile("README.md"); !s) ...
//   if (auto s = writer->addDirectory("assets", "assets"); !s) ...
//   auto summary = writer->finish();          // 성공해야 package.zip 이 생긴다
//
// - 파일 대상: 같은 폴더의 임시 파일 ("<name>.arct-tmp-<random>") 에 쓰고 finish 에서 원자적으로 이름을 바꾼다.
//   finish 전에 소멸 · abort · 오류 → 임시 파일을 지운다 (대상 파일은 생기지 않거나 원래 내용 그대로).
// - 스트림 대상: seekable 이면 ZIP 로컬 헤더 · TAR 헤더를 나중에 고친다. 아니면 ZIP 은 Data Descriptor,
//   TAR 는 크기를 모르는 엔트리를 임시 저장소 (8 MiB 까지 메모리, 넘으면 임시 파일) 에 모았다가 쓴다.
// - 엔트리 경로는 ArchivePath::normalize (portable) 를 통과해야 한다 — 위험한 아카이브를 만들지 않는다. 중복은 DuplicateEntry.
// - 오류가 난 writer 는 Failed 상태가 되어 이후 호출이 InvalidState (finish 도) — 부분 아카이브를 완료로 만들지 않는다.
// - 0.1.0 은 새 아카이브만: 기존 아카이브 수정 · 삭제 · 추가는 0.2.0 [Planned] (안전한 재작성 방식).
// 스레드 안전: 한 스레드에서만. 이동 가능.

#include <filesystem>
#include <memory>
#include <string_view>

#include <archivoryta/archive/ArchiveOptions.hpp>
#include <archivoryta/stream/Stream.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

namespace detail {
struct WriterState;
}

// openEntry 로 연 엔트리 — 데이터를 쓰고 close() 로 닫는다. 열려 있는 동안 writer 의 다른 add* 는 InvalidState.
// close 없이 소멸하면 writer 가 Failed 상태가 된다 (불완전한 엔트리를 남기지 않는다).
class ARCHIVORYTA_API EntryWriteStream final : public OutputStream {
public:
    ~EntryWriteStream() override;
    EntryWriteStream(const EntryWriteStream&) = delete;
    EntryWriteStream& operator=(const EntryWriteStream&) = delete;

    [[nodiscard]] Status write(ConstByteSpan data) override;
    [[nodiscard]] u64 position() const noexcept override { return written_; }
    [[nodiscard]] Status close();

    EntryWriteStream(detail::WriterState* writer, u64 generation) noexcept;

private:
    detail::WriterState* writer_ = nullptr;
    u64 generation_ = 0;
    u64 written_ = 0;
    bool closed_ = false;
};

class ARCHIVORYTA_API ArchiveWriter {
public:
    [[nodiscard]] static Result<ArchiveWriter> create(const std::filesystem::path& path, ArchiveFormat format,
                                                      const WriterOptions& options = {});
    // 사용자 스트림 (빌린다 — writer 보다 오래 살아야 한다). finish 가 스트림을 flush 한다
    [[nodiscard]] static Result<ArchiveWriter> create(OutputStream& output, ArchiveFormat format,
                                                      const WriterOptions& options = {});

    ArchiveWriter(ArchiveWriter&&) noexcept;
    ArchiveWriter& operator=(ArchiveWriter&&) noexcept;
    ArchiveWriter(const ArchiveWriter&) = delete;
    ArchiveWriter& operator=(const ArchiveWriter&) = delete;
    ~ArchiveWriter(); // finish 하지 않았으면 abort

    [[nodiscard]] ArchiveFormat format() const noexcept;

    // 디스크 파일. archivePath 가 비면 원본 파일 이름
    [[nodiscard]] Status addFile(const std::filesystem::path& source, std::string_view archivePath = {},
                                 const EntryOptions& options = {});
    // 디렉터리 (recursive 면 하위 전체). 엔트리 순서는 경로 바이트 순 (결정론적). archivePrefix 가 비면 폴더 이름
    // 을 쓰지 않고 내용만 루트에 넣는다. 빈 폴더도 디렉터리 엔트리로 들어간다.
    [[nodiscard]] Status addDirectory(const std::filesystem::path& sourceDirectory, std::string_view archivePrefix = {},
                                      bool recursive = true);
    // 빈 디렉터리 엔트리
    [[nodiscard]] Status addDirectoryEntry(std::string_view archivePath, const EntryOptions& options = {});
    [[nodiscard]] Status addBuffer(std::string_view archivePath, ConstByteSpan data, const EntryOptions& options = {});
    // 외부 스트림 — EOF 까지 읽는다 (크기를 몰라도 된다)
    [[nodiscard]] Status addStream(std::string_view archivePath, InputStream& input, const EntryOptions& options = {});
    // 심볼릭 링크 엔트리 (대상 문자열 그대로 저장)
    [[nodiscard]] Status addSymlink(std::string_view archivePath, std::string_view target,
                                    const EntryOptions& options = {});
    // 엔트리를 열고 조각으로 쓴다 (EntryWriteStream::close 로 닫는다). 스트림은 writer 보다 먼저 사라져야 한다
    [[nodiscard]] Result<std::unique_ptr<EntryWriteStream>> openEntry(std::string_view archivePath,
                                                                      const EntryOptions& options = {});

    [[nodiscard]] u64 entryCount() const noexcept;
    // 아카이브를 완성한다 (중앙 디렉터리 · 끝 블록 · 압축 마무리 · 임시 파일 → 대상)
    [[nodiscard]] Result<ArchiveWriteSummary> finish();
    // 버린다 (임시 파일 삭제). 여러 번 불러도 된다
    void abort() noexcept;

private:
    explicit ArchiveWriter(std::unique_ptr<detail::WriterState> state) noexcept;
    std::unique_ptr<detail::WriterState> state_;
};

} // namespace archivoryta
