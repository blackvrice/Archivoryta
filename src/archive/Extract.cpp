// 추출 엔진 — 정책 (덮어쓰기 · 링크 · 대소문자 충돌 · 패턴) + 제한 + SafeRoot 를 묶는다.

#include <algorithm>

#include "archive/Internal.hpp"
#include "core/Internal.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

namespace {
constexpr usize kCopyBuffer = 256 * 1024;

Error withContext(Error e, std::string_view context) {
    if (e.context.empty()) {
        e.context = std::string(context);
    }
    return e;
}
} // namespace

Result<std::unique_ptr<Extractor>> Extractor::create(const std::filesystem::path& destination,
                                                     const ExtractOptions& options,
                                                     const ArchiveOptions& archiveOptions) {
    if (destination.empty()) {
        return makeError(ErrorCode::InvalidArgument, "empty extraction destination");
    }
    auto root = SafeRoot::open(destination, options.createDestination);
    if (!root) {
        return std::unexpected(root.error());
    }
    std::unique_ptr<Extractor> ex(new Extractor());
    ex->root_ = std::move(*root);
    ex->options_ = options;
    ex->archiveOptions_ = archiveOptions;
    return ex;
}

bool Extractor::selected(const ArchiveEntryInfo& entry) const {
    if (options_.includePatterns.empty()) {
        return true;
    }
    return std::ranges::any_of(options_.includePatterns,
                               [&](const std::string& p) { return globMatch(p, entry.path); });
}

Status Extractor::precheck(const std::vector<const ArchiveEntryInfo*>& entries) {
    const auto& limits = archiveOptions_.limits;
    if (entries.size() > limits.maxEntryCount) {
        return makeError(ErrorCode::LimitExceeded, "entry count exceeds maxEntryCount", "maxEntryCount");
    }
    u64 declared = 0;
    std::unordered_map<std::string, std::string> folded;
    for (const ArchiveEntryInfo* e : entries) {
        if (e->isFile()) {
            if (addOverflows(declared, e->uncompressedSize) || declared + e->uncompressedSize > limits.maxTotalSize) {
                return makeError(ErrorCode::LimitExceeded, "declared total size exceeds maxTotalSize", e->path);
            }
            declared += e->uncompressedSize;
        }
        if (options_.rejectCaseCollisions && !e->path.empty()) {
            auto [it, inserted] = folded.try_emplace(ArchivePath::foldCase(e->path), e->path);
            if (!inserted && it->second != e->path) {
                return makeError(ErrorCode::DuplicateEntry, "paths differ only by case: " + it->second, e->path);
            }
        }
    }
    return {};
}

Status Extractor::checkCancel(std::string_view entry) {
    if (options_.cancel && options_.cancel->isCancelled()) {
        return makeError(ErrorCode::Cancelled, "extraction cancelled", std::string(entry));
    }
    if (options_.progress) {
        Progress p{entry, entriesDone_, entriesTotal_, totalBytes_, 0};
        if (!options_.progress(p)) {
            return makeError(ErrorCode::Cancelled, "extraction cancelled by progress callback", std::string(entry));
        }
    }
    return {};
}

Status Extractor::extract(const ArchiveEntryInfo& entry, InputStream* data, const EntryLocation* location,
                          u64 entriesTotal) {
    entriesTotal_ = entriesTotal;
    const std::string_view name = entry.path.empty() ? std::string_view(entry.rawPath) : std::string_view(entry.path);
    if (auto s = checkCancel(name); !s) {
        return s;
    }
    if (location && location->unsafeName) {
        return makeError(ErrorCode::UnsafePath, "entry has an unsafe name: " + location->nameError, entry.rawPath);
    }
    if (entry.path.empty()) {
        // 루트 자신 ("./") — 만들 것이 없다
        ++summary_.entriesSkipped;
        return {};
    }
    if (!selected(entry)) {
        ++summary_.entriesSkipped;
        return {};
    }
    ++entriesDone_;
    if (entriesDone_ > archiveOptions_.limits.maxEntryCount) {
        return makeError(ErrorCode::LimitExceeded, "entry count exceeds maxEntryCount", entry.path);
    }
    // 순차 스트림 (precheck 없음) 에서도 대소문자 충돌을 잡는다
    if (options_.rejectCaseCollisions) {
        auto [it, inserted] = folded_.try_emplace(ArchivePath::foldCase(entry.path), entry.path);
        if (!inserted && it->second != entry.path) {
            return makeError(ErrorCode::DuplicateEntry, "paths differ only by case: " + it->second, entry.path);
        }
    }

    switch (entry.type) {
    case EntryType::Directory: {
        auto made = root_->ensureDirectory(entry.path);
        if (!made) {
            return std::unexpected(withContext(made.error(), entry.path));
        }
        summary_.directoriesCreated += *made;
        if (options_.restoreModifiedTime && entry.modifiedTime) {
            directoryTimes_.emplace_back(entry.path, *entry.modifiedTime);
        }
        return {};
    }
    case EntryType::Symlink:
    case EntryType::Hardlink:
        if (options_.links == LinkPolicy::Skip) {
            ++summary_.entriesSkipped;
            return {};
        }
        return makeError(ErrorCode::UnsafePath,
                         "link entries are not extracted (" + std::string(entryTypeName(entry.type)) + " -> " +
                             entry.linkTarget + "); use LinkPolicy::Skip",
                         entry.path);
    case EntryType::Other: ++summary_.entriesSkipped; return {};
    case EntryType::File: break;
    }

    if (!entry.supported) {
        return makeError(ErrorCode::UnsupportedFeature,
                         entry.encrypted ? "encrypted entries are not supported" : "unsupported compression method",
                         entry.path);
    }
    if (!data) {
        return makeError(ErrorCode::InternalError, "file entry without data stream", entry.path);
    }
    return extractFile(entry, *data);
}

Status Extractor::extractFile(const ArchiveEntryInfo& entry, InputStream& data) {
    const auto& limits = archiveOptions_.limits;
    if (entry.uncompressedSize > limits.maxEntrySize) {
        return makeError(ErrorCode::LimitExceeded, "entry exceeds maxEntrySize", entry.path);
    }
    if (addOverflows(totalBytes_, entry.uncompressedSize) || totalBytes_ + entry.uncompressedSize > limits.maxTotalSize) {
        return makeError(ErrorCode::LimitExceeded, "extraction exceeds maxTotalSize", entry.path);
    }
    if (writtenFiles_.contains(entry.path)) {
        return makeError(ErrorCode::DuplicateEntry, "entry path extracted twice", entry.path);
    }

    const std::string parent(ArchivePath::parent(entry.path));
    auto made = root_->ensureDirectory(parent);
    if (!made) {
        return std::unexpected(withContext(made.error(), entry.path));
    }
    summary_.directoriesCreated += *made;

    // 대상 상태 확인 — 결정은 commit 에서 다시 원자적으로 확인된다 (replace=false 는 경쟁에도 AlreadyExists)
    auto existing = root_->lookup(entry.path);
    if (!existing) {
        return std::unexpected(withContext(existing.error(), entry.path));
    }
    std::string target = entry.path;
    bool replace = false;
    if (*existing == NodeKind::Directory) {
        return makeError(ErrorCode::AlreadyExists, "a directory exists where the file would be written", entry.path);
    }
    if (*existing == NodeKind::Other) {
        return makeError(ErrorCode::UnsafePath, "destination is a link or special file", entry.path);
    }
    if (*existing == NodeKind::File) {
        switch (options_.overwrite) {
        case OverwritePolicy::Reject:
            return makeError(ErrorCode::AlreadyExists, "destination file exists (OverwritePolicy::Reject)", entry.path);
        case OverwritePolicy::Skip: ++summary_.entriesSkipped; return {};
        case OverwritePolicy::Replace: replace = true; break;
        case OverwritePolicy::Rename: break; // 아래에서 이름을 고른다
        }
    }

    // 데이터 → 임시 파일 (검증 완료 전에는 최종 이름에 나타나지 않는다)
    auto temp = root_->createTemp(parent);
    if (!temp) {
        return std::unexpected(withContext(temp.error(), entry.path));
    }
    std::vector<std::byte> buffer(kCopyBuffer);
    u64 written = 0;
    for (;;) {
        auto n = data.read(buffer);
        if (!n) {
            // CRC 는 마지막 read (모든 데이터를 받은 뒤) 에서만 확인된다 — 검사를 끈 경우 이미 다 쓴 상태다
            if (!(n.error().code == ErrorCode::ChecksumMismatch && !options_.verifyChecksums)) {
                (*temp)->discard();
                return std::unexpected(withContext(n.error(), entry.path));
            }
            break;
        }
        if (*n == 0) {
            break;
        }
        written += *n;
        if (totalBytes_ + written > limits.maxTotalSize) {
            (*temp)->discard();
            return makeError(ErrorCode::LimitExceeded, "extraction exceeds maxTotalSize", entry.path);
        }
        if (auto s = (*temp)->write(ConstByteSpan(buffer).first(*n)); !s) {
            (*temp)->discard();
            return std::unexpected(withContext(s.error(), entry.path));
        }
        if (options_.cancel && options_.cancel->isCancelled()) {
            (*temp)->discard();
            return makeError(ErrorCode::Cancelled, "extraction cancelled", entry.path);
        }
    }
    if (options_.restorePermissions && entry.permissions) {
        if (auto s = (*temp)->setPermissions(*entry.permissions & 0777u); !s) {
            (*temp)->discard();
            return std::unexpected(withContext(s.error(), entry.path));
        }
    }
    if (options_.restoreModifiedTime && entry.modifiedTime) {
        if (auto s = (*temp)->setModifiedTime(*entry.modifiedTime); !s) {
            (*temp)->discard();
            return std::unexpected(withContext(s.error(), entry.path));
        }
    }

    if (*existing == NodeKind::File && options_.overwrite == OverwritePolicy::Rename) {
        const std::string base(ArchivePath::fileName(entry.path));
        Status committed = makeError(ErrorCode::AlreadyExists, "no free name");
        for (u64 n = 1; n <= 10000; ++n) {
            const std::string candidate = ArchivePath::join(parent, numberedName(base, n));
            auto k = root_->lookup(candidate);
            if (!k) {
                (*temp)->discard();
                return std::unexpected(withContext(k.error(), entry.path));
            }
            if (*k != NodeKind::None || writtenFiles_.contains(candidate)) {
                continue;
            }
            committed = root_->commit(**temp, candidate, false);
            if (committed) {
                target = candidate;
                break;
            }
            if (committed.error().code != ErrorCode::AlreadyExists) {
                break;
            }
        }
        if (!committed) {
            (*temp)->discard();
            return std::unexpected(withContext(committed.error(), entry.path));
        }
        summary_.renamed.push_back(entry.path + " -> " + target);
    } else if (auto s = root_->commit(**temp, target, replace); !s) {
        (*temp)->discard();
        return std::unexpected(withContext(s.error(), entry.path));
    }

    writtenFiles_.insert(target);
    totalBytes_ += written;
    summary_.bytesWritten += written;
    ++summary_.filesWritten;
    return {};
}

Status Extractor::finish() {
    // 디렉터리 시각은 마지막에 (안쪽부터) — 파일을 만들면 부모 시각이 바뀌므로
    std::ranges::sort(directoryTimes_, [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
    for (const auto& [dir, time] : directoryTimes_) {
        // 시각 복원 실패는 데이터 손상이 아니다 — 무시하지 않고 오류로 알린다
        if (auto s = root_->setDirectoryModifiedTime(dir, time); !s) {
            return std::unexpected(withContext(s.error(), dir));
        }
    }
    directoryTimes_.clear();
    return {};
}

} // namespace archivoryta::detail
