#pragma once
// 읽기 전용 Archive FileSystem — 아카이브 안 파일을 디스크에 추출하지 않고 경로로 읽는다. docs/VirtualFileSystem.md
//
//   auto fs = archivoryta::ArchiveFileSystem::mount("assets.zip");
//   if (fs->exists("textures/player.png")) { auto bytes = fs->readFile("textures/player.png"); }
//   for (const auto& e : *fs->enumerate("textures")) { /* e.path, e.isDirectory, e.size */ }
//   auto file = fs->openFile("data/level1.bin");      // VirtualFile (InputStream)
//
// - 디렉터리 트리는 엔트리 경로로 만든다 (명시적 디렉터리 엔트리가 없어도 중간 디렉터리가 생긴다).
// - 경로 질의는 정규화한다 ("./a\\b" == "a/b"). "" · "/" = 루트. ".." 는 InvalidArgument (루트를 벗어나지 않는다).
// - ReadOnlyFileSystem 은 여러 아카이브 마운트 · 우선순위 · Overlay (0.4.0 [Planned]) 와 Thesoryta · Sandbox 어댑터가
//   구현할 공통 인터페이스다. 0.1.0 의 구현은 ArchiveFileSystem 하나다.
// 스레드 안전: 마운트 뒤 모든 멤버 함수는 여러 스레드에서 동시에 불러도 된다 (트리 불변, 데이터 읽기는 ArchiveReader 규칙).

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <archivoryta/archive/ArchiveReader.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

struct VirtualEntry {
    std::string path;            // 정규형 (루트 = "")
    std::string name;            // 마지막 구성 요소
    bool isDirectory = false;
    bool implicitDirectory = false; // 엔트리 없이 하위 경로로만 생긴 디렉터리
    u64 size = 0;                // 파일 원본 크기
    std::optional<i64> modifiedTime;
    const ArchiveEntryInfo* entry = nullptr; // 원본 엔트리 (암시적 디렉터리 · 링크 대상은 nullptr) — 파일 시스템 수명 동안 유효
};

// 열린 파일 — InputStream (EOF 에서 CRC 검증)
class ARCHIVORYTA_API VirtualFile final : public InputStream {
public:
    explicit VirtualFile(std::unique_ptr<EntryReadStream> stream) noexcept : stream_(std::move(stream)) {}
    [[nodiscard]] Result<usize> read(ByteSpan out) override { return stream_->read(out); }
    [[nodiscard]] std::optional<u64> remaining() const noexcept override { return stream_->remaining(); }
    [[nodiscard]] u64 size() const noexcept { return stream_->entry().uncompressedSize; }
    [[nodiscard]] const ArchiveEntryInfo& entry() const noexcept { return stream_->entry(); }

private:
    std::unique_ptr<EntryReadStream> stream_;
};

// 디렉터리 핸들 (나열 결과의 묶음)
struct VirtualDirectory {
    VirtualEntry self;
    std::vector<VirtualEntry> children; // 이름 바이트 순
};

class ARCHIVORYTA_API ReadOnlyFileSystem {
public:
    virtual ~ReadOnlyFileSystem() = default;
    [[nodiscard]] virtual bool exists(std::string_view path) const = 0;
    [[nodiscard]] virtual Result<VirtualEntry> stat(std::string_view path) const = 0;
    [[nodiscard]] virtual Result<std::vector<std::byte>> readFile(std::string_view path) const = 0;
    [[nodiscard]] virtual Result<std::unique_ptr<InputStream>> openStream(std::string_view path) const = 0;
    [[nodiscard]] virtual Result<std::vector<VirtualEntry>> enumerate(std::string_view directory,
                                                                      bool recursive = false) const = 0;
};

class ARCHIVORYTA_API ArchiveFileSystem final : public ReadOnlyFileSystem {
public:
    [[nodiscard]] static Result<std::shared_ptr<ArchiveFileSystem>> mount(const std::filesystem::path& archive,
                                                                          const ArchiveOptions& options = {});
    [[nodiscard]] static Result<std::shared_ptr<ArchiveFileSystem>> mount(ArchiveReader reader);

    ~ArchiveFileSystem() override;

    [[nodiscard]] bool exists(std::string_view path) const override;
    [[nodiscard]] bool isDirectory(std::string_view path) const;
    [[nodiscard]] bool isFile(std::string_view path) const;
    [[nodiscard]] Result<VirtualEntry> stat(std::string_view path) const override;
    [[nodiscard]] Result<std::vector<std::byte>> readFile(std::string_view path) const override;
    [[nodiscard]] Result<std::unique_ptr<VirtualFile>> openFile(std::string_view path) const;
    [[nodiscard]] Result<std::unique_ptr<InputStream>> openStream(std::string_view path) const override;
    // 디렉터리 내용. recursive 면 하위 전체 (깊이 우선, 이름 순)
    [[nodiscard]] Result<std::vector<VirtualEntry>> enumerate(std::string_view directory,
                                                              bool recursive = false) const override;
    [[nodiscard]] Result<VirtualDirectory> openDirectory(std::string_view directory) const;
    [[nodiscard]] const ArchiveReader& reader() const noexcept;
    [[nodiscard]] u64 fileCount() const noexcept;
    [[nodiscard]] u64 directoryCount() const noexcept;

    struct Impl;

private:
    explicit ArchiveFileSystem(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

} // namespace archivoryta
