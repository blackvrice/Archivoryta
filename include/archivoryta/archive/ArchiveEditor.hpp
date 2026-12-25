#pragma once
// ArchiveEditor — 기존 아카이브 수정(추가 · 교체 · 삭제) 및 안전한 원자적 재작성 (v0.2.0).
//
// - 기존 아카이브(ZIP, TAR, TAR.GZ, TAR.ZST, TAR.LZ4)를 열어 엔트리를 추가·교체·삭제한 뒤
//   ArchiveWriter 의 임시 파일 + 원자적 rename 경로로 안전하게 저장한다.
// - commit() 이 실패하면 원본 아카이브는 손상되지 않고 그대로 유지된다.

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <archivoryta/archive/ArchiveOptions.hpp>
#include <archivoryta/archive/ArchiveReader.hpp>
#include <archivoryta/archive/ArchiveWriter.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

class ARCHIVORYTA_API ArchiveEditor {
public:
    // 기존 아카이브 파일을 열어 편집 세션을 시작한다.
    [[nodiscard]] static Result<ArchiveEditor> open(const std::filesystem::path& archivePath,
                                                    const ArchiveOptions& options = {});

    ArchiveEditor(ArchiveEditor&&) noexcept = default;
    ArchiveEditor& operator=(ArchiveEditor&&) noexcept = default;
    ArchiveEditor(const ArchiveEditor&) = delete;
    ArchiveEditor& operator=(const ArchiveEditor&) = delete;
    ~ArchiveEditor() = default;

    [[nodiscard]] ArchiveFormat format() const noexcept { return format_; }
    [[nodiscard]] const std::filesystem::path& sourcePath() const noexcept { return sourcePath_; }

    // 새 엔트리 추가 (이미 존재하고 삭제 표시되지 않았으면 DuplicateEntry)
    [[nodiscard]] Status addBuffer(std::string_view archivePath, ConstByteSpan data, const EntryOptions& options = {});
    // 기존 엔트리 교체 또는 없으면 추가
    [[nodiscard]] Status upsertBuffer(std::string_view archivePath, ConstByteSpan data, const EntryOptions& options = {});
    // 기존 또는 추가 예정 엔트리 삭제 (존재하지 않으면 EntryNotFound)
    [[nodiscard]] Status remove(std::string_view archivePath);

    // 변경 사항을 원본 파일에 원자적으로 반영한다.
    [[nodiscard]] Result<ArchiveWriteSummary> commit(const WriterOptions& options = {});
    // 변경 사항을 다른 경로에 새 아카이브로 저장한다 (원본 유지).
    [[nodiscard]] Result<ArchiveWriteSummary> commitTo(const std::filesystem::path& outputPath,
                                                       const WriterOptions& options = {});

private:
    struct PendingEntry {
        std::vector<std::byte> data;
        EntryOptions options;
    };

    ArchiveEditor(std::filesystem::path sourcePath, ArchiveFormat format, ArchiveOptions readOptions,
                  std::set<std::string> existingPaths) noexcept
        : sourcePath_(std::move(sourcePath)), format_(format), readOptions_(std::move(readOptions)),
          existingPaths_(std::move(existingPaths)) {}

    std::filesystem::path sourcePath_;
    ArchiveFormat format_ = ArchiveFormat::Unknown;
    ArchiveOptions readOptions_;
    std::set<std::string> existingPaths_;
    std::set<std::string> removedPaths_;
    std::map<std::string, PendingEntry> upserted_;
};

} // namespace archivoryta
