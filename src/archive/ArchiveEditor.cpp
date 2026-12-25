// ArchiveEditor 구현 — 기존 아카이브 엔트리 추가 · 교체 · 삭제 후 원자적 재작성 (v0.2.0).

#include <archivoryta/archive/ArchiveEditor.hpp>
#include <archivoryta/path/ArchivePath.hpp>

#include "core/Internal.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

Result<ArchiveEditor> ArchiveEditor::open(const std::filesystem::path& archivePath, const ArchiveOptions& options) {
    auto reader = ArchiveReader::open(archivePath, options);
    if (!reader) {
        return std::unexpected(reader.error());
    }
    std::set<std::string> paths;
    for (const auto& e : reader->entries()) {
        if (!e.path.empty()) {
            paths.insert(e.path);
        }
    }
    return ArchiveEditor(archivePath, reader->format(), options, std::move(paths));
}

Status ArchiveEditor::addBuffer(std::string_view archivePath, ConstByteSpan data, const EntryOptions& options) {
    auto norm = ArchivePath::normalize(archivePath);
    if (!norm) {
        return std::unexpected(norm.error());
    }
    const std::string key = *norm;
    const bool existsInOrig = existingPaths_.contains(key) && !removedPaths_.contains(key);
    if (existsInOrig || upserted_.contains(key)) {
        return makeError(ErrorCode::DuplicateEntry, "entry already exists in archive", key);
    }
    removedPaths_.erase(key);
    upserted_[key] = PendingEntry{std::vector<std::byte>(data.begin(), data.end()), options};
    return {};
}

Status ArchiveEditor::upsertBuffer(std::string_view archivePath, ConstByteSpan data, const EntryOptions& options) {
    auto norm = ArchivePath::normalize(archivePath);
    if (!norm) {
        return std::unexpected(norm.error());
    }
    const std::string key = *norm;
    removedPaths_.erase(key);
    upserted_[key] = PendingEntry{std::vector<std::byte>(data.begin(), data.end()), options};
    return {};
}

Status ArchiveEditor::remove(std::string_view archivePath) {
    auto norm = ArchivePath::normalize(archivePath);
    if (!norm) {
        return std::unexpected(norm.error());
    }
    const std::string key = *norm;
    const bool inUpserted = upserted_.erase(key) > 0;
    const bool inOrig = existingPaths_.contains(key) && !removedPaths_.contains(key);
    if (!inUpserted && !inOrig) {
        return makeError(ErrorCode::NotFound, "entry not found in archive", key);
    }
    if (existingPaths_.contains(key)) {
        removedPaths_.insert(key);
    }
    return {};
}

Result<ArchiveWriteSummary> ArchiveEditor::commit(const WriterOptions& options) {
    WriterOptions wopt = options;
    wopt.overwrite = true;
    return commitTo(sourcePath_, wopt);
}

Result<ArchiveWriteSummary> ArchiveEditor::commitTo(const std::filesystem::path& outputPath,
                                                    const WriterOptions& options) {
    auto writer = ArchiveWriter::create(outputPath, format_, options);
    if (!writer) {
        return std::unexpected(writer.error());
    }

    std::set<std::string> written;
    {
        auto reader = ArchiveReader::open(sourcePath_, readOptions_);
        if (!reader) {
            return std::unexpected(reader.error());
        }

        for (const auto& e : reader->entries()) {
            if (e.path.empty() || removedPaths_.contains(e.path)) {
                continue;
            }
            auto it = upserted_.find(e.path);
            if (it != upserted_.end()) {
                if (auto s = writer->addBuffer(it->first, it->second.data, it->second.options); !s) {
                    return std::unexpected(s.error());
                }
                written.insert(it->first);
                continue;
            }

            if (e.isDirectory()) {
                if (auto s = writer->addDirectoryEntry(e.path); !s) {
                    return std::unexpected(s.error());
                }
            } else if (e.type == EntryType::Symlink) {
                if (auto s = writer->addSymlink(e.path, e.linkTarget); !s) {
                    return std::unexpected(s.error());
                }
            } else if (e.isFile()) {
                auto bytes = reader->readEntry(e.path);
                if (!bytes) {
                    return std::unexpected(bytes.error());
                }
                if (auto s = writer->addBuffer(e.path, *bytes); !s) {
                    return std::unexpected(s.error());
                }
            }
            written.insert(e.path);
        }
    } // reader 가 여기서 닫혀야 Windows 에서 outputPath == sourcePath_ 일 때 원자적 rename 이 성공한다

    for (const auto& [path, pending] : upserted_) {
        if (written.contains(path)) continue;
        if (auto s = writer->addBuffer(path, pending.data, pending.options); !s) {
            return std::unexpected(s.error());
        }
    }

    return writer->finish();
}

} // namespace archivoryta
