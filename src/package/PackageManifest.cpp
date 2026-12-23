// 패키지 매니페스트 — Serivexa JSON 으로 읽고 쓰고, Axiontela SemVer · SHA-256 으로 검증한다.
#include <archivoryta/package/PackageManifest.hpp>

#include <algorithm>
#include <chrono>
#include <tuple>
#include <unordered_set>

#include <axiontela/utility/SemVer.hpp>
#include <axiontela/utility/Sha256.hpp>
#include <serivexa/datamodel/Value.hpp>
#include <serivexa/json/JsonReader.hpp>
#include <serivexa/json/JsonWriter.hpp>

#include "archive/Internal.hpp"
#include "core/Internal.hpp"

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

namespace {

namespace sj = serivexa::json;

bool validId(std::string_view id) {
    if (id.empty() || id.size() > 256) {
        return false;
    }
    return std::ranges::all_of(id, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    });
}

bool validSha256(std::string_view h) {
    return h.size() == 64 &&
           std::ranges::all_of(h, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

Error invalid(std::string message, std::string context = {}) {
    return Error{ErrorCode::InvalidArgument, std::move(message), std::move(context), 0};
}

Error fromSerivexa(const serivexa::SerializationError& e) {
    return Error{ErrorCode::InvalidArgument, "invalid package manifest JSON: " + e.describe(), {}, 0};
}

// 필드 읽기 (없으면 기본값, 타입이 다르면 오류)
Status readString(const serivexa::Value& obj, std::string_view key, std::string& out, bool required) {
    const serivexa::Value& v = obj[key];
    if (v.isNull()) {
        if (required) {
            return std::unexpected(invalid("package manifest is missing \"" + std::string(key) + "\""));
        }
        return {};
    }
    const std::string* s = v.getString();
    if (!s) {
        return std::unexpected(invalid("package manifest field \"" + std::string(key) + "\" must be a string"));
    }
    out = *s;
    return {};
}

// SHA-256 을 계산하며 통과시키는 입력
class HashingInput final : public InputStream {
public:
    explicit HashingInput(InputStream& inner) noexcept : inner_(inner) {}
    Result<usize> read(ByteSpan out) override {
        auto n = inner_.read(out);
        if (n && *n > 0) {
            hash_.update(std::span<const u8>(reinterpret_cast<const u8*>(out.data()), *n));
            size_ += *n;
        }
        return n;
    }
    std::optional<u64> remaining() const noexcept override { return inner_.remaining(); }
    [[nodiscard]] std::string hex() { return axiontela::toHex(hash_.finish()); }
    [[nodiscard]] u64 size() const noexcept { return size_; }

private:
    InputStream& inner_;
    axiontela::Sha256 hash_;
    u64 size_ = 0;
};

} // namespace

Status PackageManifest::validate() const {
    if (format != kPackageManifestFormat) {
        return makeError(ErrorCode::UnsupportedFeature, "unsupported package manifest format " + std::to_string(format));
    }
    if (!validId(id)) {
        return std::unexpected(invalid("package id must match [a-z0-9._-]+", id));
    }
    if (name.empty()) {
        return std::unexpected(invalid("package name is required"));
    }
    if (!axiontela::parseSemVer(version)) {
        return std::unexpected(invalid("package version is not SemVer 2.0", version));
    }
    for (const auto& d : dependencies) {
        if (!validId(d.id)) {
            return std::unexpected(invalid("dependency id must match [a-z0-9._-]+", d.id));
        }
    }
    std::unordered_set<std::string_view> seen;
    for (const auto& f : files) {
        if (f.path.empty() || !ArchivePath::isNormalized(f.path)) {
            return std::unexpected(invalid("package file path is not a normalized archive path", f.path));
        }
        if (f.path == kPackageManifestPath) {
            return std::unexpected(invalid("package files must not list the manifest itself", f.path));
        }
        if (!validSha256(f.sha256)) {
            return std::unexpected(invalid("package file sha256 must be 64 lowercase hex digits", f.path));
        }
        if (!seen.insert(f.path).second) {
            return makeError(ErrorCode::DuplicateEntry, "package file listed twice", f.path);
        }
    }
    for (const std::string* s : {&id, &name, &version, &description, &author, &license, &platform, &architecture,
                                 &createdUtc, &generator}) {
        if (!detail::isValidUtf8(*s)) {
            return makeError(ErrorCode::EncodingError, "package manifest text is not valid UTF-8");
        }
    }
    return {};
}

Result<std::string> PackageManifest::toJson() const {
    if (auto s = validate(); !s) {
        return std::unexpected(s.error());
    }
    return detail::guard([&]() -> Result<std::string> {
        serivexa::Object root;
        root.set("format", serivexa::Value(format));
        root.set("id", serivexa::Value(id));
        root.set("name", serivexa::Value(name));
        root.set("version", serivexa::Value(version));
        root.set("description", serivexa::Value(description));
        root.set("author", serivexa::Value(author));
        root.set("license", serivexa::Value(license));
        root.set("platform", serivexa::Value(platform));
        root.set("architecture", serivexa::Value(architecture));
        serivexa::Array deps;
        for (const auto& d : dependencies) {
            serivexa::Object o;
            o.set("id", serivexa::Value(d.id));
            o.set("versionRange", serivexa::Value(d.versionRange));
            o.set("optional", serivexa::Value(d.optional));
            deps.emplace_back(std::move(o));
        }
        root.set("dependencies", serivexa::Value(std::move(deps)));
        serivexa::Array fileArray;
        for (const auto& f : files) {
            serivexa::Object o;
            o.set("path", serivexa::Value(f.path));
            o.set("size", serivexa::Value(f.size));
            o.set("sha256", serivexa::Value(f.sha256));
            fileArray.emplace_back(std::move(o));
        }
        root.set("files", serivexa::Value(std::move(fileArray)));
        root.set("createdUtc", serivexa::Value(createdUtc));
        root.set("generator", serivexa::Value(generator));
        sj::WriteOptions wo;
        wo.indent = 2;
        auto text = sj::write(serivexa::Value(std::move(root)), wo);
        if (!text) {
            return std::unexpected(fromSerivexa(text.error()));
        }
        *text += '\n';
        return std::move(*text);
    });
}

Result<PackageManifest> PackageManifest::fromJson(std::string_view json, u64 maxSize) {
    if (json.size() > maxSize) {
        return makeError(ErrorCode::LimitExceeded, "package manifest exceeds the metadata size limit");
    }
    return detail::guard([&]() -> Result<PackageManifest> {
        auto doc = sj::parse(json);
        if (!doc) {
            return std::unexpected(fromSerivexa(doc.error()));
        }
        const serivexa::Value& v = *doc;
        if (!v.isObject()) {
            return std::unexpected(invalid("package manifest must be a JSON object"));
        }
        PackageManifest m;
        const serivexa::Value& fmt = v["format"];
        auto f = fmt.as<u32>();
        if (!f) {
            return std::unexpected(invalid("package manifest \"format\" must be an unsigned integer"));
        }
        m.format = *f;
        if (m.format != kPackageManifestFormat) {
            return makeError(ErrorCode::UnsupportedFeature,
                             "unsupported package manifest format " + std::to_string(m.format));
        }
        for (auto [key, out, required] : {std::tuple{"id", &m.id, true}, std::tuple{"name", &m.name, true},
                                          std::tuple{"version", &m.version, true},
                                          std::tuple{"description", &m.description, false},
                                          std::tuple{"author", &m.author, false},
                                          std::tuple{"license", &m.license, false},
                                          std::tuple{"platform", &m.platform, false},
                                          std::tuple{"architecture", &m.architecture, false},
                                          std::tuple{"createdUtc", &m.createdUtc, false},
                                          std::tuple{"generator", &m.generator, false}}) {
            if (auto s = readString(v, key, *out, required); !s) {
                return std::unexpected(s.error());
            }
        }
        if (const serivexa::Value& deps = v["dependencies"]; !deps.isNull()) {
            const serivexa::Array* arr = deps.getArray();
            if (!arr) {
                return std::unexpected(invalid("\"dependencies\" must be an array"));
            }
            for (const auto& d : *arr) {
                if (!d.isObject()) {
                    return std::unexpected(invalid("dependency must be an object"));
                }
                PackageDependency dep;
                if (auto s = readString(d, "id", dep.id, true); !s) {
                    return std::unexpected(s.error());
                }
                if (auto s = readString(d, "versionRange", dep.versionRange, false); !s) {
                    return std::unexpected(s.error());
                }
                if (const serivexa::Value& o = d["optional"]; !o.isNull()) {
                    const bool* b = o.getBool();
                    if (!b) {
                        return std::unexpected(invalid("dependency \"optional\" must be a boolean"));
                    }
                    dep.optional = *b;
                }
                m.dependencies.push_back(std::move(dep));
            }
        }
        if (const serivexa::Value& files = v["files"]; !files.isNull()) {
            const serivexa::Array* arr = files.getArray();
            if (!arr) {
                return std::unexpected(invalid("\"files\" must be an array"));
            }
            for (const auto& e : *arr) {
                if (!e.isObject()) {
                    return std::unexpected(invalid("file entry must be an object"));
                }
                PackageFileEntry fe;
                if (auto s = readString(e, "path", fe.path, true); !s) {
                    return std::unexpected(s.error());
                }
                if (auto s = readString(e, "sha256", fe.sha256, true); !s) {
                    return std::unexpected(s.error());
                }
                auto size = e["size"].as<u64>();
                if (!size) {
                    return std::unexpected(invalid("file \"size\" must be an unsigned integer", fe.path));
                }
                fe.size = *size;
                m.files.push_back(std::move(fe));
            }
        }
        if (auto s = m.validate(); !s) {
            return std::unexpected(s.error());
        }
        return m;
    });
}

Result<PackageManifest> readPackageManifest(const ArchiveReader& reader) {
    const ArchiveEntryInfo* e = reader.find(kPackageManifestPath);
    if (!e) {
        return makeError(ErrorCode::NotFound, "archive has no package manifest", std::string(kPackageManifestPath));
    }
    const u64 limit = reader.options().limits.maxMetadataSize;
    if (e->uncompressedSize > limit) {
        return makeError(ErrorCode::LimitExceeded, "package manifest exceeds maxMetadataSize",
                         std::string(kPackageManifestPath));
    }
    auto data = reader.readEntry(kPackageManifestPath);
    if (!data) {
        return std::unexpected(data.error());
    }
    auto m = PackageManifest::fromJson(detail::asString(*data), limit);
    if (!m) {
        Error err = m.error();
        if (err.context.empty()) {
            err.context = std::string(kPackageManifestPath);
        }
        return std::unexpected(std::move(err));
    }
    return m;
}

Result<PackageVerifyReport> verifyPackage(const ArchiveReader& reader, const PackageManifest& manifest,
                                          const VerifyOptions& options) {
    if (auto s = manifest.validate(); !s) {
        return std::unexpected(s.error());
    }
    return detail::guard([&]() -> Result<PackageVerifyReport> {
        PackageVerifyReport report;
        std::unordered_set<std::string_view> listed;
        std::vector<std::byte> buffer(256 * 1024);
        u64 done = 0;
        for (const auto& f : manifest.files) {
            listed.insert(f.path);
            if (options.cancel && options.cancel->isCancelled()) {
                return makeError(ErrorCode::Cancelled, "package verification cancelled");
            }
            if (options.progress) {
                Progress p{f.path, done, manifest.files.size(), 0, 0};
                if (!options.progress(p)) {
                    return makeError(ErrorCode::Cancelled, "package verification cancelled by progress callback");
                }
            }
            ++done;
            ++report.filesChecked;
            const ArchiveEntryInfo* e = reader.find(f.path);
            if (!e || !e->isFile()) {
                report.issues.push_back({f.path, ErrorCode::NotFound, "file listed in the manifest is missing"});
                continue;
            }
            if (e->uncompressedSize != f.size) {
                report.issues.push_back({f.path, ErrorCode::ChecksumMismatch,
                                         "size " + std::to_string(e->uncompressedSize) + " differs from manifest " +
                                             std::to_string(f.size)});
                continue;
            }
            if (!options.checkData) {
                continue;
            }
            auto s = reader.openEntry(*e);
            if (!s) {
                if (!detail::isIntegrityIssue(s.error().code)) {
                    return std::unexpected(s.error());
                }
                report.issues.push_back({f.path, s.error().code, s.error().message});
                continue;
            }
            axiontela::Sha256 hash;
            bool failed = false;
            for (;;) {
                auto n = (*s)->read(buffer);
                if (!n) {
                    if (!detail::isIntegrityIssue(n.error().code)) {
                        return std::unexpected(n.error());
                    }
                    report.issues.push_back({f.path, n.error().code, n.error().message});
                    failed = true;
                    break;
                }
                if (*n == 0) {
                    break;
                }
                hash.update(std::span<const u8>(reinterpret_cast<const u8*>(buffer.data()), *n));
            }
            if (!failed && axiontela::toHex(hash.finish()) != f.sha256) {
                report.issues.push_back({f.path, ErrorCode::ChecksumMismatch, "SHA-256 differs from the manifest"});
            }
        }
        for (const auto* e : reader.list("", true)) {
            if (e->isFile() && e->path != kPackageManifestPath && !listed.contains(e->path)) {
                report.unlisted.push_back(e->path);
            }
        }
        return report;
    });
}

// ---- PackageBuilder ---------------------------------------------------------------------

PackageBuilder::PackageBuilder(ArchiveWriter& writer, PackageManifest manifest) noexcept
    : writer_(&writer), manifest_(std::move(manifest)) {}

Status PackageBuilder::addFile(std::string_view archivePath, const std::filesystem::path& source,
                               const EntryOptions& options) {
    return detail::guard([&]() -> Status {
        auto path = ArchivePath::normalize(archivePath);
        if (!path) {
            return std::unexpected(path.error());
        }
        if (*path == kPackageManifestPath) {
            return makeError(ErrorCode::InvalidArgument, "the manifest path is reserved", *path);
        }
        auto in = FileInput::open(source);
        if (!in) {
            return std::unexpected(in.error());
        }
        EntryOptions eo = options;
        eo.sizeHint = (*in)->size();
        if (!eo.modifiedTime) {
            std::error_code ec;
            const auto t = std::filesystem::last_write_time(source, ec);
            if (!ec) {
                try {
                    eo.modifiedTime = std::chrono::duration_cast<std::chrono::seconds>(
                                          std::chrono::clock_cast<std::chrono::system_clock>(t).time_since_epoch())
                                          .count();
                } catch (...) {
                }
            }
        }
        // 실제로 아카이브에 들어간 바이트의 해시 (읽는 동안 파일이 바뀌어도 매니페스트와 엔트리가 일치한다)
        HashingInput hashing(**in);
        if (auto s = writer_->addStream(*path, hashing, eo); !s) {
            return s;
        }
        manifest_.files.push_back({*path, hashing.size(), hashing.hex()});
        return {};
    });
}

Status PackageBuilder::addBuffer(std::string_view archivePath, ConstByteSpan data, const EntryOptions& options) {
    return detail::guard([&]() -> Status {
        auto path = ArchivePath::normalize(archivePath);
        if (!path) {
            return std::unexpected(path.error());
        }
        if (*path == kPackageManifestPath) {
            return makeError(ErrorCode::InvalidArgument, "the manifest path is reserved", *path);
        }
        if (auto s = writer_->addBuffer(*path, data, options); !s) {
            return s;
        }
        manifest_.files.push_back({*path, data.size(), sha256Hex(data)});
        return {};
    });
}

Status PackageBuilder::addDirectory(const std::filesystem::path& sourceDirectory, std::string_view archivePrefix) {
    return detail::guard([&]() -> Status {
        std::error_code ec;
        if (!std::filesystem::is_directory(sourceDirectory, ec)) {
            return makeError(ErrorCode::InvalidArgument, "source is not a directory",
                             detail::pathToUtf8(sourceDirectory));
        }
        std::string prefix;
        if (!archivePrefix.empty()) {
            auto p = ArchivePath::normalize(archivePrefix);
            if (!p) {
                return std::unexpected(p.error());
            }
            prefix = std::move(*p);
        }
        struct Item {
            std::string archivePath;
            std::filesystem::path source;
            bool directory;
        };
        std::vector<Item> items;
        std::filesystem::recursive_directory_iterator it(sourceDirectory,
                                                         std::filesystem::directory_options::none, ec);
        if (ec) {
            return std::unexpected(detail::errorFromStd(ec, "cannot list directory",
                                                        detail::pathToUtf8(sourceDirectory)));
        }
        for (auto end = std::filesystem::recursive_directory_iterator(); it != end; it.increment(ec)) {
            if (ec) {
                return std::unexpected(detail::errorFromStd(ec, "cannot list directory",
                                                            detail::pathToUtf8(sourceDirectory)));
            }
            const auto sst = it->symlink_status(ec);
            if (ec || std::filesystem::is_symlink(sst)) {
                if (std::filesystem::is_symlink(sst)) {
                    it.disable_recursion_pending();
                }
                continue; // 패키지는 링크를 따라가지 않는다
            }
            std::string rel = detail::pathToUtf8(std::filesystem::relative(it->path(), sourceDirectory, ec));
            std::ranges::replace(rel, '\\', '/');
            const std::string arch = prefix.empty() ? rel : prefix + "/" + rel;
            if (std::filesystem::is_directory(sst)) {
                items.push_back({arch, it->path(), true});
            } else if (std::filesystem::is_regular_file(sst)) {
                items.push_back({arch, it->path(), false});
            }
        }
        std::ranges::sort(items, [](const Item& a, const Item& b) { return a.archivePath < b.archivePath; });
        for (const auto& item : items) {
            Status s = item.directory ? writer_->addDirectoryEntry(item.archivePath) : addFile(item.archivePath, item.source);
            if (!s) {
                return s;
            }
        }
        return {};
    });
}

Result<ArchiveWriteSummary> PackageBuilder::finish() {
    // 목록은 경로 순으로 (매니페스트 바이트가 추가 순서에 덜 의존하게)
    std::ranges::sort(manifest_.files, [](const auto& a, const auto& b) { return a.path < b.path; });
    auto json = manifest_.toJson();
    if (!json) {
        writer_->abort();
        return std::unexpected(json.error());
    }
    if (auto s = writer_->addBuffer(kPackageManifestPath, detail::asBytes(*json)); !s) {
        return std::unexpected(s.error());
    }
    return writer_->finish();
}

} // namespace archivoryta
