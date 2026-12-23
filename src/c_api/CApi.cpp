// C ABI — 예외 · STL 을 경계 밖으로 내보내지 않는다. 스레드별 마지막 오류.
#include <archivoryta/c_api/archivoryta.h>

#include <cstdlib>
#include <cstddef>
#include <cstring>
#include <new>
#include <string>

#include <archivoryta/Archivoryta.hpp>

#include "core/Internal.hpp"

using namespace archivoryta;

struct arct_reader {
    explicit arct_reader(ArchiveReader r) : reader(std::move(r)) {}
    ArchiveReader reader;
};

struct arct_writer {
    explicit arct_writer(ArchiveWriter w) : writer(std::move(w)) {}
    ArchiveWriter writer;
};

namespace {

thread_local arct_status tlsCode = ARCT_OK;
thread_local std::string tlsMessage;

static_assert(static_cast<int>(ErrorCode::InternalError) == ARCT_ERROR_INTERNAL);
static_assert(static_cast<int>(ErrorCode::BufferTooSmall) == ARCT_ERROR_BUFFER_TOO_SMALL);
static_assert(static_cast<u32>(ArchiveFormat::TarLz4) == ARCT_FORMAT_TAR_LZ4);
static_assert(static_cast<u32>(EntryType::Other) == ARCT_ENTRY_OTHER);
static_assert(static_cast<u32>(OverwritePolicy::Rename) == ARCT_OVERWRITE_RENAME);

arct_status setError(arct_status code, std::string message) noexcept {
    tlsCode = code;
    try {
        tlsMessage = std::move(message);
    } catch (...) {
        tlsMessage.clear();
    }
    return code;
}

arct_status setError(const Error& e) noexcept {
    try {
        return setError(static_cast<arct_status>(e.code), e.describe());
    } catch (...) {
        return setError(static_cast<arct_status>(e.code), std::string{});
    }
}

arct_status ok() noexcept {
    tlsCode = ARCT_OK;
    tlsMessage.clear();
    return ARCT_OK;
}

template <class F>
arct_status guarded(F&& f) noexcept {
    try {
        return f();
    } catch (const std::bad_alloc&) {
        return setError(ARCT_ERROR_OUT_OF_MEMORY, "out of memory");
    } catch (const std::exception& e) {
        return setError(ARCT_ERROR_INTERNAL, std::string("internal error: ") + e.what());
    } catch (...) {
        return setError(ARCT_ERROR_INTERNAL, "internal error");
    }
}

arct_status invalid(const char* message) noexcept {
    return setError(ARCT_ERROR_INVALID_ARGUMENT, message);
}

// 구조체 버전 관리: 각 구조체의 v1 (0.1.0) 최소 크기 = 0.1.0 마지막 필드의 끝.
// 앞으로 필드는 끝에만 더하므로 이 값은 바뀌지 않는다 — 예전 헤더로 빌드한 호출자 (작은 struct_size) 도 계속 받는다.
// 필드를 더할 때: 그 필드를 읽기 전에 struct_size 가 그 필드 끝을 덮는지 확인한다 (fieldPresent).
template <class T>
struct V1Size;
#define ARCT_V1_SIZE(type, lastField)                                                                                  \
    template <>                                                                                                        \
    struct V1Size<type> {                                                                                              \
        static constexpr usize value = offsetof(type, lastField) + sizeof(type::lastField);                            \
    }
ARCT_V1_SIZE(arct_limits, max_memory_usage);
ARCT_V1_SIZE(arct_open_options, limits);
ARCT_V1_SIZE(arct_entry_info, reserved0);
ARCT_V1_SIZE(arct_extract_options, flags);
ARCT_V1_SIZE(arct_extract_result, bytes_written);
ARCT_V1_SIZE(arct_verify_result, first_issue);
ARCT_V1_SIZE(arct_writer_options, fixed_timestamp);
ARCT_V1_SIZE(arct_entry_options, permissions);
#undef ARCT_V1_SIZE

template <class T>
bool sizeOk(const T* s) noexcept {
    return s && s->struct_size >= V1Size<T>::value;
}

// 출력 구조체: struct_size 만큼만 쓴다 (struct_size 는 호출자 값 유지)
template <class T>
void writeOut(T* dst, const T& src) noexcept {
    const u32 size = dst->struct_size;
    std::memcpy(dst, &src, std::min<usize>(size, sizeof(T)));
    dst->struct_size = size;
}

Result<ArchiveOptions> toOptions(const arct_open_options* o) {
    ArchiveOptions options;
    if (!o) {
        return options;
    }
    if (!sizeOk(o)) {
        return makeError(ErrorCode::InvalidArgument, "arct_open_options.struct_size is too small");
    }
    if (o->format > ARCT_FORMAT_TAR_LZ4) {
        return makeError(ErrorCode::InvalidArgument, "unknown format value");
    }
    if (o->duplicates > ARCT_DUPLICATES_KEEP_LAST) {
        return makeError(ErrorCode::InvalidArgument, "unknown duplicates policy");
    }
    options.format = static_cast<ArchiveFormat>(o->format);
    options.duplicates = static_cast<DuplicatePolicy>(o->duplicates);
    if (o->limits) {
        const arct_limits* l = o->limits;
        if (!sizeOk(l)) {
            return makeError(ErrorCode::InvalidArgument, "arct_limits.struct_size is too small");
        }
        if (!(l->max_compression_ratio >= 0.0)) {
            return makeError(ErrorCode::InvalidArgument, "max_compression_ratio must be >= 0");
        }
        auto& t = options.limits;
        t.maxEntryCount = l->max_entry_count;
        t.maxEntrySize = l->max_entry_size;
        t.maxTotalSize = l->max_total_size;
        t.maxCompressionRatio = l->max_compression_ratio;
        t.maxPathLength = l->max_path_length;
        t.maxPathDepth = l->max_path_depth;
        t.maxMetadataSize = l->max_metadata_size;
        t.maxNestingDepth = l->max_nesting_depth;
        t.maxMemoryUsage = l->max_memory_usage;
    }
    return options;
}

Result<ExtractOptions> toExtract(const arct_extract_options* o) {
    ExtractOptions e;
    if (!o) {
        return e;
    }
    if (!sizeOk(o)) {
        return makeError(ErrorCode::InvalidArgument, "arct_extract_options.struct_size is too small");
    }
    if (o->overwrite > ARCT_OVERWRITE_RENAME || o->links > ARCT_LINKS_SKIP) {
        return makeError(ErrorCode::InvalidArgument, "unknown overwrite or link policy");
    }
    e.overwrite = static_cast<OverwritePolicy>(o->overwrite);
    e.links = static_cast<LinkPolicy>(o->links);
    e.restorePermissions = (o->flags & ARCT_EXTRACT_RESTORE_PERMISSIONS) != 0;
    e.restoreModifiedTime = (o->flags & ARCT_EXTRACT_NO_MODIFIED_TIME) == 0;
    e.rejectCaseCollisions = (o->flags & ARCT_EXTRACT_ALLOW_CASE_COLLISIONS) == 0;
    e.createDestination = (o->flags & ARCT_EXTRACT_NO_CREATE_DESTINATION) == 0;
    e.verifyChecksums = (o->flags & ARCT_EXTRACT_SKIP_CHECKSUMS) == 0;
    return e;
}

Result<EntryOptions> toEntry(const arct_entry_options* o) {
    EntryOptions e;
    if (!o) {
        return e;
    }
    if (!sizeOk(o)) {
        return makeError(ErrorCode::InvalidArgument, "arct_entry_options.struct_size is too small");
    }
    if (o->has_compression) {
        if (o->compression > ARCT_COMPRESSION_LZ4) {
            return makeError(ErrorCode::InvalidArgument, "unknown compression value");
        }
        e.compression = static_cast<ArchiveCompression>(o->compression);
    }
    if (o->has_level) {
        e.level = o->level;
    }
    if (o->has_modified_time) {
        e.modifiedTime = o->modified_time;
    }
    if (o->has_permissions) {
        e.permissions = o->permissions;
    }
    return e;
}

void fillResult(arct_extract_result* out, const ExtractSummary& s) noexcept {
    if (!out) {
        return;
    }
    arct_extract_result r{};
    r.struct_size = sizeof(arct_extract_result);
    r.files_written = s.filesWritten;
    r.directories_created = s.directoriesCreated;
    r.entries_skipped = s.entriesSkipped;
    r.bytes_written = s.bytesWritten;
    writeOut(out, r);
}

void copyTruncated(char* dst, usize capacity, std::string_view text) noexcept {
    usize n = std::min(text.size(), capacity - 1);
    // UTF-8 문자를 반으로 자르지 않는다
    if (n < text.size()) {
        while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0u) == 0x80u) {
            --n;
        }
    }
    if (n != 0) {
        std::memcpy(dst, text.data(), n);
    }
    dst[n] = '\0';
}

} // namespace

extern "C" {

uint32_t arct_abi_version(void) {
    return ARCT_C_ABI_VERSION;
}

const char* arct_version_string(void) {
    return ARCHIVORYTA_VERSION_STRING;
}

const char* arct_status_name(arct_status status) {
    if (status == ARCT_OK) {
        return "Ok";
    }
    if (status < ARCT_ERROR_UNKNOWN || status > ARCT_ERROR_INTERNAL) {
        return "Unknown";
    }
    return errorCodeName(static_cast<ErrorCode>(status)).data(); // 정적 NUL 종료 문자열
}

arct_status arct_last_error_code(void) {
    return tlsCode;
}

const char* arct_last_error_message(void) {
    return tlsMessage.c_str();
}

void arct_clear_error(void) {
    tlsCode = ARCT_OK;
    tlsMessage.clear();
}

void* arct_alloc(size_t size) {
    return std::malloc(size == 0 ? 1 : size);
}

void arct_free(void* pointer) {
    std::free(pointer);
}

void arct_buffer_free(arct_buffer* buffer) {
    if (buffer) {
        std::free(buffer->data);
        buffer->data = nullptr;
        buffer->size = 0;
    }
}

void arct_limits_init(arct_limits* limits) {
    if (!limits) {
        return;
    }
    const ArchiveLimits d = ArchiveLimits::defaults();
    *limits = arct_limits{};
    limits->struct_size = sizeof(arct_limits);
    limits->max_entry_count = d.maxEntryCount;
    limits->max_entry_size = d.maxEntrySize;
    limits->max_total_size = d.maxTotalSize;
    limits->max_compression_ratio = d.maxCompressionRatio;
    limits->max_path_length = d.maxPathLength;
    limits->max_path_depth = d.maxPathDepth;
    limits->max_metadata_size = d.maxMetadataSize;
    limits->max_nesting_depth = d.maxNestingDepth;
    limits->max_memory_usage = d.maxMemoryUsage;
}

void arct_open_options_init(arct_open_options* options) {
    if (options) {
        *options = arct_open_options{};
        options->struct_size = sizeof(arct_open_options);
    }
}

void arct_extract_options_init(arct_extract_options* options) {
    if (options) {
        *options = arct_extract_options{};
        options->struct_size = sizeof(arct_extract_options);
    }
}

void arct_writer_options_init(arct_writer_options* options) {
    if (options) {
        *options = arct_writer_options{};
        options->struct_size = sizeof(arct_writer_options);
        options->compression = ARCT_COMPRESSION_DEFLATE;
    }
}

void arct_entry_options_init(arct_entry_options* options) {
    if (options) {
        *options = arct_entry_options{};
        options->struct_size = sizeof(arct_entry_options);
    }
}

const char* arct_format_name(uint32_t format) {
    if (format > ARCT_FORMAT_TAR_LZ4) {
        return "unknown";
    }
    return formatName(static_cast<ArchiveFormat>(format)).data();
}

uint32_t arct_format_from_name(const char* name) {
    if (!name) {
        return ARCT_FORMAT_UNKNOWN;
    }
    return static_cast<uint32_t>(ArchiveFormatRegistry::fromName(name).value_or(ArchiveFormat::Unknown));
}

// ---- reader ---------------------------------------------------------------------------

arct_status arct_reader_open(const char* path, const arct_open_options* options, arct_reader** out_reader) {
    return guarded([&]() -> arct_status {
        if (!path || !out_reader) {
            return invalid("path and out_reader are required");
        }
        *out_reader = nullptr;
        auto o = toOptions(options);
        if (!o) {
            return setError(o.error());
        }
        auto r = ArchiveReader::open(detail::utf8ToPath(path), *o);
        if (!r) {
            return setError(r.error());
        }
        *out_reader = new arct_reader(std::move(*r));
        return ok();
    });
}

arct_status arct_reader_open_memory(const void* data, size_t size, const arct_open_options* options,
                                    arct_reader** out_reader) {
    return guarded([&]() -> arct_status {
        if ((!data && size != 0) || !out_reader) {
            return invalid("data and out_reader are required");
        }
        *out_reader = nullptr;
        auto o = toOptions(options);
        if (!o) {
            return setError(o.error());
        }
        const auto* p = static_cast<const std::byte*>(data);
        auto r = ArchiveReader::openMemory(std::vector<std::byte>(p, p + size), *o);
        if (!r) {
            return setError(r.error());
        }
        *out_reader = new arct_reader(std::move(*r));
        return ok();
    });
}

void arct_reader_close(arct_reader* reader) {
    delete reader; // ArchiveReader 소멸자는 예외를 던지지 않는다
}

arct_status arct_reader_format(const arct_reader* reader, uint32_t* out_format) {
    if (!reader || !out_format) {
        return invalid("reader and out_format are required");
    }
    *out_format = static_cast<uint32_t>(reader->reader.format());
    return ok();
}

arct_status arct_reader_entry_count(const arct_reader* reader, uint64_t* out_count) {
    if (!reader || !out_count) {
        return invalid("reader and out_count are required");
    }
    *out_count = reader->reader.entries().size();
    return ok();
}

arct_status arct_reader_entry_info(const arct_reader* reader, uint64_t index, arct_entry_info* out_info) {
    if (!reader || !out_info) {
        return invalid("reader and out_info are required");
    }
    if (!sizeOk(out_info)) {
        return invalid("arct_entry_info.struct_size is too small");
    }
    const auto& entries = reader->reader.entries();
    if (index >= entries.size()) {
        return setError(ARCT_ERROR_NOT_FOUND, "entry index out of range");
    }
    const ArchiveEntryInfo& e = entries[static_cast<usize>(index)];
    arct_entry_info i{};
    i.struct_size = sizeof(arct_entry_info);
    i.type = static_cast<uint32_t>(e.type);
    i.index = e.index;
    i.path = e.path.c_str();
    i.link_target = e.linkTarget.c_str();
    i.uncompressed_size = e.uncompressedSize;
    i.compressed_size = e.compressedSize;
    i.compression = static_cast<uint32_t>(e.compression);
    i.flags = (e.encrypted ? ARCT_ENTRY_FLAG_ENCRYPTED : 0u) | (e.hasDataDescriptor ? ARCT_ENTRY_FLAG_DATA_DESCRIPTOR : 0u) |
              (e.utf8Flag ? ARCT_ENTRY_FLAG_UTF8 : 0u) | (e.zip64 ? ARCT_ENTRY_FLAG_ZIP64 : 0u);
    i.has_crc32 = e.crc32 ? 1u : 0u;
    i.crc32 = e.crc32.value_or(0);
    i.has_modified_time = e.modifiedTime ? 1u : 0u;
    i.modified_time = e.modifiedTime.value_or(0);
    i.has_permissions = e.permissions ? 1u : 0u;
    i.permissions = e.permissions.value_or(0);
    writeOut(out_info, i);
    return ok();
}

arct_status arct_reader_find(const arct_reader* reader, const char* path, uint64_t* out_index) {
    return guarded([&]() -> arct_status {
        if (!reader || !path || !out_index) {
            return invalid("reader, path and out_index are required");
        }
        const ArchiveEntryInfo* e = reader->reader.find(path);
        if (!e) {
            return setError(ARCT_ERROR_NOT_FOUND, std::string("entry not found: ") + path);
        }
        *out_index = static_cast<uint64_t>(e - reader->reader.entries().data());
        return ok();
    });
}

arct_status arct_reader_read_entry(const arct_reader* reader, const char* path, arct_buffer* out_buffer) {
    return guarded([&]() -> arct_status {
        if (!reader || !path || !out_buffer) {
            return invalid("reader, path and out_buffer are required");
        }
        out_buffer->data = nullptr;
        out_buffer->size = 0;
        auto data = reader->reader.readEntry(path);
        if (!data) {
            return setError(data.error());
        }
        void* p = std::malloc(data->empty() ? 1 : data->size());
        if (!p) {
            return setError(ARCT_ERROR_OUT_OF_MEMORY, "out of memory");
        }
        if (!data->empty()) {
            std::memcpy(p, data->data(), data->size());
        }
        out_buffer->data = p;
        out_buffer->size = data->size();
        return ok();
    });
}

arct_status arct_reader_read_entry_into(const arct_reader* reader, const char* path, void* buffer, size_t capacity,
                                        uint64_t* out_written) {
    return guarded([&]() -> arct_status {
        if (!reader || !path || (!buffer && capacity != 0)) {
            return invalid("reader, path and buffer are required");
        }
        if (out_written) {
            *out_written = 0;
        }
        const ArchiveEntryInfo* e = reader->reader.find(path);
        if (e && e->uncompressedSize > capacity) {
            if (out_written) {
                *out_written = e->uncompressedSize;
            }
            return setError(ARCT_ERROR_BUFFER_TOO_SMALL,
                            "entry needs " + std::to_string(e->uncompressedSize) + " bytes: " + path);
        }
        auto n = reader->reader.readEntryInto(path, ByteSpan(static_cast<std::byte*>(buffer), capacity));
        if (!n) {
            return setError(n.error());
        }
        if (out_written) {
            *out_written = *n;
        }
        return ok();
    });
}

arct_status arct_reader_extract_entry(const arct_reader* reader, const char* path, const char* destination,
                                      const arct_extract_options* options, arct_extract_result* out_result) {
    return guarded([&]() -> arct_status {
        if (!reader || !path || !destination) {
            return invalid("reader, path and destination are required");
        }
        if (out_result && !sizeOk(out_result)) {
            return invalid("arct_extract_result.struct_size is too small");
        }
        auto o = toExtract(options);
        if (!o) {
            return setError(o.error());
        }
        auto s = reader->reader.extractEntry(path, detail::utf8ToPath(destination), *o);
        if (!s) {
            return setError(s.error());
        }
        fillResult(out_result, *s);
        return ok();
    });
}

arct_status arct_reader_extract_all(const arct_reader* reader, const char* destination,
                                    const arct_extract_options* options, arct_extract_result* out_result) {
    return guarded([&]() -> arct_status {
        if (!reader || !destination) {
            return invalid("reader and destination are required");
        }
        if (out_result && !sizeOk(out_result)) {
            return invalid("arct_extract_result.struct_size is too small");
        }
        auto o = toExtract(options);
        if (!o) {
            return setError(o.error());
        }
        auto s = reader->reader.extractAll(detail::utf8ToPath(destination), *o);
        if (!s) {
            return setError(s.error());
        }
        fillResult(out_result, *s);
        return ok();
    });
}

arct_status arct_reader_verify(const arct_reader* reader, arct_verify_result* out_result) {
    return guarded([&]() -> arct_status {
        if (!reader || !out_result) {
            return invalid("reader and out_result are required");
        }
        if (!sizeOk(out_result)) {
            return invalid("arct_verify_result.struct_size is too small");
        }
        auto rep = reader->reader.verify();
        if (!rep) {
            return setError(rep.error());
        }
        arct_verify_result r{};
        r.struct_size = sizeof(arct_verify_result);
        r.ok = rep->ok() ? 1u : 0u;
        r.entries_checked = rep->entriesChecked;
        r.bytes_checked = rep->bytesChecked;
        r.issue_count = rep->issues.size();
        if (!rep->issues.empty()) {
            const auto& i = rep->issues.front();
            const std::string text = i.entry + ": " + std::string(errorCodeName(i.code)) + ": " + i.message;
            copyTruncated(r.first_issue, sizeof(r.first_issue), text);
        }
        writeOut(out_result, r);
        return ok();
    });
}

// ---- writer ---------------------------------------------------------------------------

arct_status arct_writer_create(const char* path, uint32_t format, const arct_writer_options* options,
                               arct_writer** out_writer) {
    return guarded([&]() -> arct_status {
        if (!path || !out_writer) {
            return invalid("path and out_writer are required");
        }
        *out_writer = nullptr;
        if (format == ARCT_FORMAT_UNKNOWN || format > ARCT_FORMAT_TAR_LZ4) {
            return invalid("a concrete ARCT_FORMAT_* is required");
        }
        WriterOptions wo;
        if (options) {
            if (!sizeOk(options)) {
                return invalid("arct_writer_options.struct_size is too small");
            }
            if (options->compression > ARCT_COMPRESSION_LZ4) {
                return invalid("unknown compression value");
            }
            wo.compression = static_cast<ArchiveCompression>(options->compression);
            if (options->has_level) {
                wo.level = options->level;
            }
            wo.deterministic = (options->flags & ARCT_WRITER_DETERMINISTIC) != 0;
            wo.overwrite = (options->flags & ARCT_WRITER_OVERWRITE) != 0;
            if (options->fixed_timestamp != 0) {
                wo.fixedTimestamp = options->fixed_timestamp;
            }
        }
        auto w = ArchiveWriter::create(detail::utf8ToPath(path), static_cast<ArchiveFormat>(format), wo);
        if (!w) {
            return setError(w.error());
        }
        *out_writer = new arct_writer(std::move(*w));
        return ok();
    });
}

arct_status arct_writer_add_file(arct_writer* writer, const char* source_path, const char* archive_path,
                                 const arct_entry_options* options) {
    return guarded([&]() -> arct_status {
        if (!writer || !source_path) {
            return invalid("writer and source_path are required");
        }
        auto o = toEntry(options);
        if (!o) {
            return setError(o.error());
        }
        auto s = writer->writer.addFile(detail::utf8ToPath(source_path), archive_path ? archive_path : "", *o);
        return s ? ok() : setError(s.error());
    });
}

arct_status arct_writer_add_directory(arct_writer* writer, const char* source_directory, const char* archive_prefix,
                                      uint32_t recursive) {
    return guarded([&]() -> arct_status {
        if (!writer || !source_directory) {
            return invalid("writer and source_directory are required");
        }
        auto s = writer->writer.addDirectory(detail::utf8ToPath(source_directory), archive_prefix ? archive_prefix : "",
                                             recursive != 0);
        return s ? ok() : setError(s.error());
    });
}

arct_status arct_writer_add_directory_entry(arct_writer* writer, const char* archive_path) {
    return guarded([&]() -> arct_status {
        if (!writer || !archive_path) {
            return invalid("writer and archive_path are required");
        }
        auto s = writer->writer.addDirectoryEntry(archive_path);
        return s ? ok() : setError(s.error());
    });
}

arct_status arct_writer_add_buffer(arct_writer* writer, const char* archive_path, const void* data, size_t size,
                                   const arct_entry_options* options) {
    return guarded([&]() -> arct_status {
        if (!writer || !archive_path || (!data && size != 0)) {
            return invalid("writer, archive_path and data are required");
        }
        auto o = toEntry(options);
        if (!o) {
            return setError(o.error());
        }
        auto s = writer->writer.addBuffer(archive_path, ConstByteSpan(static_cast<const std::byte*>(data), size), *o);
        return s ? ok() : setError(s.error());
    });
}

arct_status arct_writer_finish(arct_writer* writer) {
    return guarded([&]() -> arct_status {
        if (!writer) {
            return invalid("writer is required");
        }
        auto s = writer->writer.finish();
        return s ? ok() : setError(s.error());
    });
}

void arct_writer_close(arct_writer* writer) {
    delete writer; // finish 하지 않았으면 ~ArchiveWriter 가 abort (임시 파일 삭제)
}

} // extern "C"
