// archivoryta CLI — SDK 와 같은 보안 정책 (경로 검증 · 제한 · 덮어쓰기 Reject · 링크 Reject). docs/CLI.md
//
// 종료 코드: 0 성공 · 1 오류 · 2 사용법 오류 · 3 검증 실패 (verify 가 문제를 찾음)

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <archivoryta/Archivoryta.hpp>
#include <serivexa/datamodel/Value.hpp>
#include <serivexa/json/JsonWriter.hpp>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace arct = archivoryta;
namespace fs = std::filesystem;

namespace {

constexpr int kExitOk = 0;
constexpr int kExitError = 1;
constexpr int kExitUsage = 2;
constexpr int kExitVerifyFailed = 3;

const char* kUsage = R"(usage: archivoryta <command> [options]

commands:
  create  <archive> <input>...   create an archive from files and directories
  extract <archive> [output]     extract all entries (default output: current directory)
  list    <archive>              list entries
  info    <archive>              show archive metadata
  verify  <archive>              check structure, sizes, CRC-32 (and package manifest hashes)
  search  <archive> <pattern>    list entries matching a glob ("*.png", "textures/**.png")
  version                        show library and dependency versions

options:
  --format <zip|tar|tar.gz|tar.zst|tar.lz4>   create: archive format (default: from extension, else zip)
  --compression <store|deflate>               create: ZIP entry compression (default: deflate)
  --level <n>                                 create: compression level
  --deterministic                             create: fixed timestamps/permissions, sorted order
  --force                                     create: replace an existing archive file
  -o, --output <dir>                          extract: output directory
  --overwrite <reject|skip|replace|rename>    extract: existing files (default: reject)
  --skip-links                                extract: skip link entries instead of failing
  --include <glob>                            extract: only matching entries (repeatable)
  --max-size <bytes[K|M|G]>                   extract/verify: maximum total extracted size
  --max-entries <n>                           maximum number of entries
  --keep-last-duplicate                       accept duplicate names (last one wins)
  --structure-only                            verify: skip decompression
  --long                                      list: show sizes, method and time
  --json                                      machine-readable output on stdout
  -q, --quiet                                 no progress messages
)";

struct Args {
    std::string command;
    std::vector<std::string> positional;
    std::optional<std::string> format;
    std::optional<std::string> compression;
    std::optional<int> level;
    bool deterministic = false;
    bool force = false;
    std::optional<std::string> output;
    std::string overwrite = "reject";
    bool skipLinks = false;
    std::vector<std::string> include;
    std::optional<arct::u64> maxSize;
    std::optional<arct::u64> maxEntries;
    bool keepLast = false;
    bool structureOnly = false;
    bool longList = false;
    bool json = false;
    bool quiet = false;
};

struct UsageError {
    std::string message;
};

std::optional<arct::u64> parseSize(std::string_view s) {
    if (s.empty()) {
        return std::nullopt;
    }
    arct::u64 mult = 1;
    const char last = s.back();
    if (last == 'K' || last == 'k') {
        mult = arct::kKiB;
    } else if (last == 'M' || last == 'm') {
        mult = arct::kMiB;
    } else if (last == 'G' || last == 'g') {
        mult = arct::kGiB;
    }
    if (mult != 1) {
        s.remove_suffix(1);
    }
    if (s.empty()) {
        return std::nullopt;
    }
    arct::u64 v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        if (v > (~arct::u64{0} - 9) / 10) {
            return std::nullopt;
        }
        v = v * 10 + static_cast<arct::u64>(c - '0');
    }
    if (v > ~arct::u64{0} / mult) {
        return std::nullopt;
    }
    return v * mult;
}

std::optional<Args> parseArgs(const std::vector<std::string>& argv, std::string& error) {
    Args a;
    if (argv.size() < 2) {
        error = "missing command";
        return std::nullopt;
    }
    a.command = argv[1];
    for (size_t i = 2; i < argv.size(); ++i) {
        const std::string& s = argv[i];
        auto value = [&]() -> std::optional<std::string> {
            if (i + 1 >= argv.size()) {
                error = "option " + s + " needs a value";
                return std::nullopt;
            }
            return argv[++i];
        };
        if (s == "--format") {
            auto v = value();
            if (!v) return std::nullopt;
            a.format = *v;
        } else if (s == "--compression") {
            auto v = value();
            if (!v) return std::nullopt;
            a.compression = *v;
        } else if (s == "--level") {
            auto v = value();
            if (!v) return std::nullopt;
            try {
                size_t used = 0;
                a.level = std::stoi(*v, &used);
                if (used != v->size()) throw 0;
            } catch (...) {
                error = "invalid --level: " + *v;
                return std::nullopt;
            }
        } else if (s == "--deterministic") {
            a.deterministic = true;
        } else if (s == "--force") {
            a.force = true;
        } else if (s == "-o" || s == "--output") {
            auto v = value();
            if (!v) return std::nullopt;
            a.output = *v;
        } else if (s == "--overwrite") {
            auto v = value();
            if (!v) return std::nullopt;
            a.overwrite = *v;
            if (a.overwrite != "reject" && a.overwrite != "skip" && a.overwrite != "replace" &&
                a.overwrite != "rename") {
                error = "invalid --overwrite: " + *v;
                return std::nullopt;
            }
        } else if (s == "--skip-links") {
            a.skipLinks = true;
        } else if (s == "--include") {
            auto v = value();
            if (!v) return std::nullopt;
            a.include.push_back(*v);
        } else if (s == "--max-size") {
            auto v = value();
            if (!v) return std::nullopt;
            a.maxSize = parseSize(*v);
            if (!a.maxSize) {
                error = "invalid --max-size: " + *v;
                return std::nullopt;
            }
        } else if (s == "--max-entries") {
            auto v = value();
            if (!v) return std::nullopt;
            a.maxEntries = parseSize(*v);
            if (!a.maxEntries) {
                error = "invalid --max-entries: " + *v;
                return std::nullopt;
            }
        } else if (s == "--keep-last-duplicate") {
            a.keepLast = true;
        } else if (s == "--structure-only") {
            a.structureOnly = true;
        } else if (s == "--long" || s == "-l") {
            a.longList = true;
        } else if (s == "--json") {
            a.json = true;
        } else if (s == "-q" || s == "--quiet") {
            a.quiet = true;
        } else if (s == "--") {
            for (++i; i < argv.size(); ++i) {
                a.positional.push_back(argv[i]);
            }
        } else if (s.size() > 1 && s[0] == '-') {
            error = "unknown option: " + s;
            return std::nullopt;
        } else {
            a.positional.push_back(s);
        }
    }
    return a;
}

fs::path toPath(const std::string& utf8) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

std::string toUtf8(const fs::path& p) {
    const auto u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

void out(std::string_view s) {
    std::fwrite(s.data(), 1, s.size(), stdout);
}

int fail(const arct::Error& e, bool json) {
    if (json) {
        serivexa::Object o;
        o.set("ok", serivexa::Value(false));
        o.set("error", serivexa::Value(std::string(arct::errorCodeName(e.code))));
        o.set("message", serivexa::Value(e.message));
        o.set("context", serivexa::Value(e.context));
        if (auto t = serivexa::json::write(serivexa::Value(std::move(o))); t) {
            out(*t);
            out("\n");
        }
    }
    std::fprintf(stderr, "archivoryta: error: %s\n", e.describe().c_str());
    return kExitError;
}

int usage(const std::string& message) {
    if (!message.empty()) {
        std::fprintf(stderr, "archivoryta: %s\n\n", message.c_str());
    }
    std::fputs(kUsage, stderr);
    return kExitUsage;
}

void printJson(serivexa::Object o) {
    serivexa::json::WriteOptions wo;
    wo.indent = 2;
    if (auto t = serivexa::json::write(serivexa::Value(std::move(o)), wo); t) {
        out(*t);
        out("\n");
    } else {
        std::fprintf(stderr, "archivoryta: cannot write JSON: %s\n", t.error().describe().c_str());
    }
}

arct::ArchiveOptions openOptions(const Args& a) {
    arct::ArchiveOptions o;
    if (a.maxSize) {
        o.limits.maxTotalSize = *a.maxSize;
        o.limits.maxEntrySize = std::min(o.limits.maxEntrySize, *a.maxSize);
    }
    if (a.maxEntries) {
        o.limits.maxEntryCount = *a.maxEntries;
    }
    if (a.keepLast) {
        o.duplicates = arct::DuplicatePolicy::KeepLast;
    }
    return o;
}

serivexa::Value entryJson(const arct::ArchiveEntryInfo& e) {
    serivexa::Object o;
    o.set("path", serivexa::Value(e.path));
    o.set("type", serivexa::Value(std::string(arct::entryTypeName(e.type))));
    o.set("size", serivexa::Value(e.uncompressedSize));
    o.set("compressedSize", serivexa::Value(e.compressedSize));
    o.set("compression", serivexa::Value(std::string(arct::compressionName(e.compression))));
    if (e.crc32) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%08x", static_cast<unsigned>(*e.crc32));
        o.set("crc32", serivexa::Value(std::string(buf)));
    }
    if (e.modifiedTime) {
        o.set("modifiedTime", serivexa::Value(*e.modifiedTime));
    }
    if (e.permissions) {
        o.set("permissions", serivexa::Value(*e.permissions));
    }
    if (e.isLink()) {
        o.set("linkTarget", serivexa::Value(e.linkTarget));
    }
    if (!e.supported) {
        o.set("supported", serivexa::Value(false));
    }
    return serivexa::Value(std::move(o));
}

std::string formatTime(std::optional<arct::i64> t) {
    if (!t) {
        return "-                  ";
    }
    // UTC (civil-from-days)
    const arct::i64 secs = *t;
    arct::i64 days = secs / 86400;
    arct::i64 rem = secs % 86400;
    if (rem < 0) {
        rem += 86400;
        --days;
    }
    const arct::i64 z = days + 719468;
    const arct::i64 era = (z >= 0 ? z : z - 146096) / 146097;
    const arct::i64 doe = z - era * 146097;
    const arct::i64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const arct::i64 doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const arct::i64 mp = (5 * doy + 2) / 153;
    const arct::i64 d = doy - (153 * mp + 2) / 5 + 1;
    const arct::i64 m = mp < 10 ? mp + 3 : mp - 9;
    const arct::i64 y = yoe + era * 400 + (m <= 2 ? 1 : 0);
    char buf[128]; // 64 비트 값 6 개의 최대 자릿수까지 (GCC -Wformat-truncation)
    std::snprintf(buf, sizeof buf, "%04lld-%02lld-%02lld %02lld:%02lld:%02lld", static_cast<long long>(y),
                  static_cast<long long>(m), static_cast<long long>(d), static_cast<long long>(rem / 3600),
                  static_cast<long long>(rem % 3600 / 60), static_cast<long long>(rem % 60));
    return buf;
}

void printEntries(const std::vector<const arct::ArchiveEntryInfo*>& entries, const Args& a) {
    if (a.json) {
        serivexa::Array arr;
        for (const auto* e : entries) {
            arr.push_back(entryJson(*e));
        }
        serivexa::Object o;
        o.set("ok", serivexa::Value(true));
        o.set("entries", serivexa::Value(std::move(arr)));
        printJson(std::move(o));
        return;
    }
    for (const auto* e : entries) {
        std::string line;
        if (a.longList) {
            char buf[96];
            std::snprintf(buf, sizeof buf, "%-9s %14llu %14llu %-8s %s  ",
                          std::string(arct::entryTypeName(e->type)).c_str(),
                          static_cast<unsigned long long>(e->uncompressedSize),
                          static_cast<unsigned long long>(e->compressedSize),
                          std::string(arct::compressionName(e->compression)).c_str(), formatTime(e->modifiedTime).c_str());
            line = buf;
        }
        line += e->path;
        if (e->isDirectory()) {
            line += '/';
        }
        if (e->isLink()) {
            line += " -> " + e->linkTarget;
        }
        line += '\n';
        out(line);
    }
}

arct::Result<arct::ArchiveReader> openReader(const Args& a) {
    if (a.positional.empty()) {
        return arct::makeError(arct::ErrorCode::InvalidArgument, "missing <archive>");
    }
    return arct::ArchiveReader::open(toPath(a.positional[0]), openOptions(a));
}

// ---- 명령 -------------------------------------------------------------------------------

int cmdCreate(const Args& a) {
    if (a.positional.size() < 2) {
        return usage("create needs <archive> and at least one <input>");
    }
    const fs::path archive = toPath(a.positional[0]);
    arct::ArchiveFormat format = arct::ArchiveFormat::Zip;
    if (a.format) {
        auto f = arct::ArchiveFormatRegistry::fromName(*a.format);
        if (!f) {
            return usage("unknown --format: " + *a.format);
        }
        format = *f;
    } else if (auto f = arct::ArchiveFormatRegistry::fromExtension(toUtf8(archive.filename()))) {
        format = *f;
    }
    arct::WriterOptions wo;
    wo.deterministic = a.deterministic;
    wo.overwrite = a.force;
    wo.level = a.level;
    if (a.compression) {
        if (*a.compression == "store" || *a.compression == "none") {
            wo.compression = arct::ArchiveCompression::None;
        } else if (*a.compression == "deflate") {
            wo.compression = arct::ArchiveCompression::Deflate;
        } else {
            return usage("unknown --compression (ZIP supports store, deflate): " + *a.compression);
        }
        if (format != arct::ArchiveFormat::Zip) {
            return usage("--compression applies to zip only; choose tar.gz / tar.zst / tar.lz4 with --format");
        }
    }
    auto writer = arct::ArchiveWriter::create(archive, format, wo);
    if (!writer) {
        return fail(writer.error(), a.json);
    }
    for (size_t i = 1; i < a.positional.size(); ++i) {
        const fs::path input = toPath(a.positional[i]);
        std::error_code ec;
        const auto st = fs::symlink_status(input, ec);
        if (ec || !fs::exists(st)) {
            return fail(arct::Error{arct::ErrorCode::NotFound, "input not found", a.positional[i], 0}, a.json);
        }
        arct::Status s;
        if (fs::is_directory(st)) {
            // 폴더 이름을 접두사로 ("." · 루트는 내용만)
            fs::path norm = fs::absolute(input, ec).lexically_normal();
            if (!norm.has_filename()) {
                norm = norm.parent_path();
            }
            std::string prefix = (input.lexically_normal() == "." || !norm.has_filename()) ? std::string{}
                                                                                            : toUtf8(norm.filename());
            s = writer->addDirectory(input, prefix, true);
        } else if (fs::is_regular_file(st)) {
            s = writer->addFile(input);
        } else {
            return fail(arct::Error{arct::ErrorCode::InvalidArgument, "input is not a file or directory",
                                    a.positional[i], 0},
                        a.json);
        }
        if (!s) {
            return fail(s.error(), a.json);
        }
    }
    auto sum = writer->finish();
    if (!sum) {
        return fail(sum.error(), a.json);
    }
    if (a.json) {
        serivexa::Object o;
        o.set("ok", serivexa::Value(true));
        o.set("archive", serivexa::Value(a.positional[0]));
        o.set("format", serivexa::Value(std::string(arct::formatName(format))));
        o.set("entries", serivexa::Value(sum->entryCount));
        o.set("totalSize", serivexa::Value(sum->totalUncompressedSize));
        o.set("archiveSize", serivexa::Value(sum->archiveSize));
        o.set("skippedSymlinks", serivexa::Value(sum->skippedSymlinks));
        o.set("zip64", serivexa::Value(sum->zip64));
        printJson(std::move(o));
    } else if (!a.quiet) {
        std::fprintf(stderr, "created %s: %llu entries, %llu bytes -> %llu bytes%s\n", a.positional[0].c_str(),
                     static_cast<unsigned long long>(sum->entryCount),
                     static_cast<unsigned long long>(sum->totalUncompressedSize),
                     static_cast<unsigned long long>(sum->archiveSize),
                     sum->skippedSymlinks ? " (symlinks skipped)" : "");
    }
    return kExitOk;
}

int cmdExtract(const Args& a) {
    if (a.positional.empty() || a.positional.size() > 2) {
        return usage("extract needs <archive> [output]");
    }
    std::string output = a.output.value_or(a.positional.size() == 2 ? a.positional[1] : std::string("."));
    arct::ExtractOptions eo;
    if (a.overwrite == "skip") {
        eo.overwrite = arct::OverwritePolicy::Skip;
    } else if (a.overwrite == "replace") {
        eo.overwrite = arct::OverwritePolicy::Replace;
    } else if (a.overwrite == "rename") {
        eo.overwrite = arct::OverwritePolicy::Rename;
    }
    eo.links = a.skipLinks ? arct::LinkPolicy::Skip : arct::LinkPolicy::Reject;
    eo.includePatterns = a.include;
    auto reader = openReader(a);
    if (!reader) {
        return fail(reader.error(), a.json);
    }
    auto sum = reader->extractAll(toPath(output), eo);
    if (!sum) {
        return fail(sum.error(), a.json);
    }
    if (a.json) {
        serivexa::Object o;
        o.set("ok", serivexa::Value(true));
        o.set("output", serivexa::Value(output));
        o.set("filesWritten", serivexa::Value(sum->filesWritten));
        o.set("directoriesCreated", serivexa::Value(sum->directoriesCreated));
        o.set("entriesSkipped", serivexa::Value(sum->entriesSkipped));
        o.set("bytesWritten", serivexa::Value(sum->bytesWritten));
        serivexa::Array renamed;
        for (const auto& r : sum->renamed) {
            renamed.emplace_back(r);
        }
        o.set("renamed", serivexa::Value(std::move(renamed)));
        printJson(std::move(o));
    } else if (!a.quiet) {
        std::fprintf(stderr, "extracted %llu files, %llu directories, %llu bytes (%llu skipped)\n",
                     static_cast<unsigned long long>(sum->filesWritten),
                     static_cast<unsigned long long>(sum->directoriesCreated),
                     static_cast<unsigned long long>(sum->bytesWritten),
                     static_cast<unsigned long long>(sum->entriesSkipped));
        for (const auto& r : sum->renamed) {
            std::fprintf(stderr, "renamed: %s\n", r.c_str());
        }
    }
    return kExitOk;
}

int cmdList(const Args& a) {
    if (a.positional.size() != 1) {
        return usage("list needs <archive>");
    }
    auto reader = openReader(a);
    if (!reader) {
        return fail(reader.error(), a.json);
    }
    std::vector<const arct::ArchiveEntryInfo*> entries;
    for (const auto& e : reader->entries()) {
        entries.push_back(&e);
    }
    printEntries(entries, a);
    return kExitOk;
}

int cmdSearch(const Args& a) {
    if (a.positional.size() != 2) {
        return usage("search needs <archive> <pattern>");
    }
    auto reader = openReader(a);
    if (!reader) {
        return fail(reader.error(), a.json);
    }
    printEntries(reader->search(a.positional[1]), a);
    return kExitOk;
}

int cmdInfo(const Args& a) {
    if (a.positional.size() != 1) {
        return usage("info needs <archive>");
    }
    auto reader = openReader(a);
    if (!reader) {
        return fail(reader.error(), a.json);
    }
    const auto m = reader->metadata();
    std::optional<arct::PackageManifest> manifest;
    std::optional<arct::Error> manifestError;
    if (reader->find(arct::kPackageManifestPath)) {
        auto pm = arct::readPackageManifest(*reader);
        if (pm) {
            manifest = std::move(*pm);
        } else {
            manifestError = pm.error();
        }
    }
    if (a.json) {
        serivexa::Object o;
        o.set("ok", serivexa::Value(true));
        o.set("format", serivexa::Value(std::string(arct::formatName(reader->format()))));
        o.set("randomAccess", serivexa::Value(reader->randomAccess()));
        o.set("archiveSize", serivexa::Value(m.archiveSize));
        o.set("entries", serivexa::Value(m.entryCount));
        o.set("files", serivexa::Value(m.fileCount));
        o.set("directories", serivexa::Value(m.directoryCount));
        o.set("links", serivexa::Value(m.linkCount));
        o.set("totalSize", serivexa::Value(m.totalUncompressedSize));
        o.set("compressedSize", serivexa::Value(m.totalCompressedSize));
        o.set("zip64", serivexa::Value(m.zip64));
        o.set("prefixBytes", serivexa::Value(m.prefixBytes));
        o.set("comment", serivexa::Value(m.comment));
        if (manifest) {
            serivexa::Object p;
            p.set("id", serivexa::Value(manifest->id));
            p.set("name", serivexa::Value(manifest->name));
            p.set("version", serivexa::Value(manifest->version));
            p.set("files", serivexa::Value(static_cast<arct::u64>(manifest->files.size())));
            o.set("package", serivexa::Value(std::move(p)));
        } else if (manifestError) {
            o.set("packageError", serivexa::Value(manifestError->describe()));
        }
        printJson(std::move(o));
        return kExitOk;
    }
    std::string s;
    auto line = [&](const char* k, const std::string& v) { s += std::string(k) + ": " + v + "\n"; };
    line("format", std::string(arct::formatName(reader->format())));
    line("access", reader->randomAccess() ? "random (indexed)" : "sequential (compressed tar)");
    line("archive size", std::to_string(m.archiveSize));
    line("entries", std::to_string(m.entryCount) + " (" + std::to_string(m.fileCount) + " files, " +
                        std::to_string(m.directoryCount) + " directories, " + std::to_string(m.linkCount) + " links)");
    line("total size", std::to_string(m.totalUncompressedSize));
    line("stored size", std::to_string(m.totalCompressedSize));
    if (m.zip64) {
        line("zip64", "yes");
    }
    if (m.prefixBytes) {
        line("prefix bytes", std::to_string(m.prefixBytes));
    }
    if (!m.comment.empty()) {
        line("comment", m.comment);
    }
    if (manifest) {
        line("package", manifest->id + " " + manifest->version + " (" + manifest->name + ", " +
                            std::to_string(manifest->files.size()) + " files)");
    } else if (manifestError) {
        line("package", "invalid manifest: " + manifestError->describe());
    }
    out(s);
    return kExitOk;
}

int cmdVerify(const Args& a) {
    if (a.positional.size() != 1) {
        return usage("verify needs <archive>");
    }
    auto reader = openReader(a);
    if (!reader) {
        // 열 수 없을 만큼 손상 — 검증 실패로 본다 (IO 오류 · 형식 미지원은 일반 오류)
        const auto c = reader.error().code;
        const bool damaged = c == arct::ErrorCode::CorruptedArchive || c == arct::ErrorCode::TruncatedArchive ||
                             c == arct::ErrorCode::ChecksumMismatch || c == arct::ErrorCode::UnsafePath ||
                             c == arct::ErrorCode::DuplicateEntry || c == arct::ErrorCode::LimitExceeded ||
                             c == arct::ErrorCode::EncodingError;
        fail(reader.error(), a.json);
        return damaged ? kExitVerifyFailed : kExitError;
    }
    arct::VerifyOptions vo;
    vo.checkData = !a.structureOnly;
    auto rep = reader->verify(vo);
    if (!rep) {
        return fail(rep.error(), a.json);
    }
    std::vector<arct::VerifyIssue> issues = rep->issues;
    std::optional<arct::PackageVerifyReport> pkg;
    if (reader->find(arct::kPackageManifestPath)) {
        auto m = arct::readPackageManifest(*reader);
        if (!m) {
            issues.push_back({std::string(arct::kPackageManifestPath), m.error().code, m.error().message});
        } else {
            auto p = arct::verifyPackage(*reader, *m, vo);
            if (!p) {
                return fail(p.error(), a.json);
            }
            for (const auto& i : p->issues) {
                issues.push_back(i);
            }
            pkg = std::move(*p);
        }
    }
    const bool good = issues.empty();
    if (a.json) {
        serivexa::Object o;
        o.set("ok", serivexa::Value(good));
        o.set("entriesChecked", serivexa::Value(rep->entriesChecked));
        o.set("bytesChecked", serivexa::Value(rep->bytesChecked));
        serivexa::Array arr;
        for (const auto& i : issues) {
            serivexa::Object io;
            io.set("entry", serivexa::Value(i.entry));
            io.set("code", serivexa::Value(std::string(arct::errorCodeName(i.code))));
            io.set("message", serivexa::Value(i.message));
            arr.emplace_back(std::move(io));
        }
        o.set("issues", serivexa::Value(std::move(arr)));
        if (pkg) {
            o.set("packageFilesChecked", serivexa::Value(pkg->filesChecked));
            serivexa::Array un;
            for (const auto& u : pkg->unlisted) {
                un.emplace_back(u);
            }
            o.set("packageUnlisted", serivexa::Value(std::move(un)));
        }
        printJson(std::move(o));
    } else {
        for (const auto& i : issues) {
            std::fprintf(stderr, "%s: %s: %s\n", i.entry.c_str(), std::string(arct::errorCodeName(i.code)).c_str(),
                         i.message.c_str());
        }
        if (!a.quiet) {
            std::fprintf(stderr, "%s: %llu entries, %llu bytes checked%s\n", good ? "OK" : "FAILED",
                         static_cast<unsigned long long>(rep->entriesChecked),
                         static_cast<unsigned long long>(rep->bytesChecked),
                         pkg ? (", package manifest " + std::to_string(pkg->filesChecked) + " files").c_str() : "");
        }
    }
    return good ? kExitOk : kExitVerifyFailed;
}

int cmdVersion(const Args& a) {
    const auto v = arct::versionInfo();
    if (a.json) {
        serivexa::Object o;
        o.set("version", serivexa::Value(std::string(v.version)));
        o.set("gitCommit", serivexa::Value(std::string(v.gitCommit)));
        o.set("cAbiVersion", serivexa::Value(v.cAbiVersion));
        o.set("axiontela", serivexa::Value(std::string(v.axiontelaVersion)));
        o.set("compressoryta", serivexa::Value(std::string(v.compressorytaVersion)));
        o.set("serivexa", serivexa::Value(std::string(v.serivexaVersion)));
        printJson(std::move(o));
        return kExitOk;
    }
    std::string s = "archivoryta " + std::string(v.version) + " (" + std::string(v.gitCommit) + ")\n";
    s += "  Axiontela " + std::string(v.axiontelaVersion) + "\n";
    s += "  Compressoryta " + std::string(v.compressorytaVersion) + "\n";
    if (!v.serivexaVersion.empty()) {
        s += "  Serivexa " + std::string(v.serivexaVersion) + "\n";
    }
    out(s);
    return kExitOk;
}

int run(const std::vector<std::string>& argv) {
    std::string error;
    auto args = parseArgs(argv, error);
    if (!args) {
        return usage(error);
    }
    const auto& c = args->command;
    if (c == "create") return cmdCreate(*args);
    if (c == "extract") return cmdExtract(*args);
    if (c == "list" || c == "ls") return cmdList(*args);
    if (c == "info") return cmdInfo(*args);
    if (c == "verify") return cmdVerify(*args);
    if (c == "search") return cmdSearch(*args);
    if (c == "version" || c == "--version") return cmdVersion(*args);
    if (c == "help" || c == "--help" || c == "-h") {
        std::fputs(kUsage, stdout);
        return kExitOk;
    }
    return usage("unknown command: " + c);
}

int guardedRun(const std::vector<std::string>& argv) {
    try {
        return run(argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "archivoryta: internal error: %s\n", e.what());
    } catch (...) {
        std::fprintf(stderr, "archivoryta: internal error\n");
    }
    return kExitError;
}

} // namespace

#if defined(_WIN32)
int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::string> args;
    for (int i = 0; i < argc; ++i) {
        args.push_back(toUtf8(fs::path(argv[i])));
    }
    return guardedRun(args);
}
#else
int main(int argc, char** argv) {
    return guardedRun(std::vector<std::string>(argv, argv + argc));
}
#endif
