/* Archivoryta C ABI — C · C# · Rust · Python · Nova 에서 부르는 안정 경계. docs/C_API.md
 *
 * 규칙
 *  - 모든 함수는 arct_status 를 돌려준다 (ARCT_OK = 0). 실패하면 스레드별 마지막 오류 (arct_last_error_message) 에 원인이 남는다.
 *  - C++ 예외 · STL 타입은 경계를 넘지 않는다 (내부에서 모두 잡아 ARCT_ERROR_INTERNAL 로 바꾼다).
 *  - 핸들 (arct_reader · arct_writer) 은 불투명하다. 만든 쪽 함수의 짝 (arct_reader_close · arct_writer_close) 으로만 해제한다.
 *  - 문자열은 UTF-8, NUL 종료. 입력 문자열은 호출 동안만 빌린다.
 *  - 라이브러리가 돌려준 버퍼 (arct_buffer) 는 arct_buffer_free 로 해제한다. arct_alloc 으로 받은 메모리는 arct_free 로.
 *  - arct_entry_info 의 문자열 포인터는 reader 가 소유한다 — arct_reader_close 전까지 유효하다.
 *  - 구조체 버전 관리: 첫 필드 struct_size 에 sizeof(구조체) 를 넣는다 (arct_*_init 이 채운다). 라이브러리는 struct_size 까지만
 *    읽고 쓴다 — 새 버전에서 구조체 끝에 필드가 늘어도 예전 바이너리가 동작한다. 최소 크기보다 작으면 ARCT_ERROR_INVALID_ARGUMENT.
 *  - 정수는 고정 폭 (uint32_t · uint64_t · int64_t). enum 값은 uint32_t 로 주고받는다 (값은 C++ enum 과 같다).
 *  - 스레드 안전: 서로 다른 핸들은 자유. reader 하나의 조회 · 읽기 · 추출 함수는 여러 스레드에서 동시에 불러도 된다.
 *    writer 하나는 한 스레드에서만. 마지막 오류는 스레드별이다.
 */
#ifndef ARCHIVORYTA_C_API_H
#define ARCHIVORYTA_C_API_H

#include <stddef.h>
#include <stdint.h>

#include <archivoryta/core/Version.hpp>

#if defined(ARCHIVORYTA_SHARED)
#  if defined(_WIN32)
#    if defined(ARCHIVORYTA_BUILDING)
#      define ARCT_API __declspec(dllexport)
#    else
#      define ARCT_API __declspec(dllimport)
#    endif
#  else
#    define ARCT_API __attribute__((visibility("default")))
#  endif
#else
#  define ARCT_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define ARCT_C_ABI_VERSION 1u

/* ---- 상태 코드 (C++ archivoryta::ErrorCode 와 같은 값) ---- */
typedef int32_t arct_status;
#define ARCT_OK 0
#define ARCT_ERROR_UNKNOWN 1
#define ARCT_ERROR_INVALID_ARGUMENT 2
#define ARCT_ERROR_INVALID_STATE 3
#define ARCT_ERROR_NOT_FOUND 4
#define ARCT_ERROR_ALREADY_EXISTS 5
#define ARCT_ERROR_IO 6
#define ARCT_ERROR_PERMISSION_DENIED 7
#define ARCT_ERROR_UNSUPPORTED_FORMAT 8
#define ARCT_ERROR_UNSUPPORTED_FEATURE 9
#define ARCT_ERROR_CORRUPTED_ARCHIVE 10
#define ARCT_ERROR_TRUNCATED_ARCHIVE 11
#define ARCT_ERROR_CHECKSUM_MISMATCH 12
#define ARCT_ERROR_LIMIT_EXCEEDED 13
#define ARCT_ERROR_UNSAFE_PATH 14
#define ARCT_ERROR_DUPLICATE_ENTRY 15
#define ARCT_ERROR_ENCODING 16
#define ARCT_ERROR_OUT_OF_MEMORY 17
#define ARCT_ERROR_CANCELLED 18
#define ARCT_ERROR_COMPRESSION 19
#define ARCT_ERROR_BUFFER_TOO_SMALL 20
#define ARCT_ERROR_INTERNAL 21

/* ---- enum 값 ---- */
#define ARCT_FORMAT_UNKNOWN 0u /* 읽기: 자동 감지 */
#define ARCT_FORMAT_ZIP 1u
#define ARCT_FORMAT_TAR 2u
#define ARCT_FORMAT_TAR_GZIP 3u
#define ARCT_FORMAT_TAR_ZSTD 4u
#define ARCT_FORMAT_TAR_LZ4 5u

#define ARCT_COMPRESSION_NONE 0u
#define ARCT_COMPRESSION_DEFLATE 1u
#define ARCT_COMPRESSION_GZIP 2u
#define ARCT_COMPRESSION_ZSTD 3u
#define ARCT_COMPRESSION_LZ4 4u

#define ARCT_ENTRY_FILE 0u
#define ARCT_ENTRY_DIRECTORY 1u
#define ARCT_ENTRY_SYMLINK 2u
#define ARCT_ENTRY_HARDLINK 3u
#define ARCT_ENTRY_OTHER 4u

#define ARCT_OVERWRITE_REJECT 0u
#define ARCT_OVERWRITE_SKIP 1u
#define ARCT_OVERWRITE_REPLACE 2u
#define ARCT_OVERWRITE_RENAME 3u

#define ARCT_LINKS_REJECT 0u
#define ARCT_LINKS_SKIP 1u

#define ARCT_DUPLICATES_REJECT 0u
#define ARCT_DUPLICATES_KEEP_LAST 1u

/* arct_entry_info.flags */
#define ARCT_ENTRY_FLAG_ENCRYPTED 0x1u
#define ARCT_ENTRY_FLAG_DATA_DESCRIPTOR 0x2u
#define ARCT_ENTRY_FLAG_UTF8 0x4u
#define ARCT_ENTRY_FLAG_ZIP64 0x8u

/* arct_extract_options.flags */
#define ARCT_EXTRACT_RESTORE_PERMISSIONS 0x1u
#define ARCT_EXTRACT_NO_MODIFIED_TIME 0x2u
#define ARCT_EXTRACT_ALLOW_CASE_COLLISIONS 0x4u
#define ARCT_EXTRACT_NO_CREATE_DESTINATION 0x8u
#define ARCT_EXTRACT_SKIP_CHECKSUMS 0x10u

/* arct_writer_options.flags */
#define ARCT_WRITER_DETERMINISTIC 0x1u
#define ARCT_WRITER_OVERWRITE 0x2u

/* ---- 불투명 핸들 ---- */
typedef struct arct_reader arct_reader;
typedef struct arct_writer arct_writer;

/* ---- 구조체 (첫 필드 struct_size) ---- */
typedef struct arct_buffer {
    void* data;  /* arct_buffer_free 로 해제 */
    size_t size;
} arct_buffer;

typedef struct arct_limits {
    uint32_t struct_size;
    uint32_t reserved0;
    uint64_t max_entry_count;
    uint64_t max_entry_size;
    uint64_t max_total_size;
    double max_compression_ratio; /* 0 = 끔 */
    uint64_t max_path_length;
    uint64_t max_path_depth;
    uint64_t max_metadata_size;
    uint64_t max_nesting_depth;
    uint64_t max_memory_usage;
} arct_limits;

typedef struct arct_open_options {
    uint32_t struct_size;
    uint32_t format;            /* ARCT_FORMAT_* (UNKNOWN = 자동 감지) */
    uint32_t duplicates;        /* ARCT_DUPLICATES_* */
    uint32_t reserved0;
    const arct_limits* limits;  /* NULL = 기본값 */
} arct_open_options;

typedef struct arct_entry_info {
    uint32_t struct_size;
    uint32_t type;              /* ARCT_ENTRY_* */
    uint64_t index;
    const char* path;           /* reader 소유 (UTF-8, 정규형) */
    const char* link_target;    /* reader 소유, 링크가 아니면 "" */
    uint64_t uncompressed_size;
    uint64_t compressed_size;
    uint32_t compression;       /* ARCT_COMPRESSION_* */
    uint32_t flags;             /* ARCT_ENTRY_FLAG_* */
    uint32_t has_crc32;
    uint32_t crc32;
    uint32_t has_modified_time;
    uint32_t has_permissions;
    int64_t modified_time;      /* Unix 초 */
    uint32_t permissions;
    uint32_t reserved0;
} arct_entry_info;

typedef struct arct_extract_options {
    uint32_t struct_size;
    uint32_t overwrite;         /* ARCT_OVERWRITE_* */
    uint32_t links;             /* ARCT_LINKS_* */
    uint32_t flags;             /* ARCT_EXTRACT_* */
} arct_extract_options;

typedef struct arct_extract_result {
    uint32_t struct_size;
    uint32_t reserved0;
    uint64_t files_written;
    uint64_t directories_created;
    uint64_t entries_skipped;
    uint64_t bytes_written;
} arct_extract_result;

typedef struct arct_verify_result {
    uint32_t struct_size;
    uint32_t ok;                /* 1 = 문제 없음 */
    uint64_t entries_checked;
    uint64_t bytes_checked;
    uint64_t issue_count;
    char first_issue[256];      /* 첫 문제 "entry: Code: message" (잘릴 수 있다, 항상 NUL 종료) */
} arct_verify_result;

typedef struct arct_writer_options {
    uint32_t struct_size;
    uint32_t compression;       /* ZIP 엔트리 기본: ARCT_COMPRESSION_NONE · DEFLATE */
    uint32_t has_level;
    int32_t level;
    uint32_t flags;             /* ARCT_WRITER_* */
    uint32_t reserved0;
    int64_t fixed_timestamp;    /* DETERMINISTIC 일 때 (0 = 기본 1980-01-01) */
} arct_writer_options;

typedef struct arct_entry_options {
    uint32_t struct_size;
    uint32_t has_compression;
    uint32_t compression;
    uint32_t has_level;
    int32_t level;
    uint32_t has_modified_time;
    int64_t modified_time;
    uint32_t has_permissions;
    uint32_t permissions;
} arct_entry_options;

/* ---- 버전 · 오류 ---- */
ARCT_API uint32_t arct_abi_version(void);
ARCT_API const char* arct_version_string(void);
ARCT_API const char* arct_status_name(arct_status status);
ARCT_API arct_status arct_last_error_code(void);
/* 이 스레드의 마지막 오류 설명 (없으면 ""). 이 스레드에서 다음 arct_ 호출 전까지 유효 */
ARCT_API const char* arct_last_error_message(void);
ARCT_API void arct_clear_error(void);

/* ---- 메모리 ---- */
ARCT_API void* arct_alloc(size_t size);
ARCT_API void arct_free(void* pointer);
ARCT_API void arct_buffer_free(arct_buffer* buffer); /* data 를 해제하고 {NULL, 0} 으로 */

/* ---- 구조체 초기화 (struct_size + 기본값) ---- */
ARCT_API void arct_limits_init(arct_limits* limits);
ARCT_API void arct_open_options_init(arct_open_options* options);
ARCT_API void arct_extract_options_init(arct_extract_options* options);
ARCT_API void arct_writer_options_init(arct_writer_options* options);
ARCT_API void arct_entry_options_init(arct_entry_options* options);

ARCT_API const char* arct_format_name(uint32_t format);
/* "zip" "tar" "tar.gz" ... → ARCT_FORMAT_* (모르면 ARCT_FORMAT_UNKNOWN) */
ARCT_API uint32_t arct_format_from_name(const char* name);

/* ---- 읽기 ---- */
ARCT_API arct_status arct_reader_open(const char* path, const arct_open_options* options, arct_reader** out_reader);
/* data 를 복사한다 (호출 뒤 data 를 해제해도 된다) */
ARCT_API arct_status arct_reader_open_memory(const void* data, size_t size, const arct_open_options* options,
                                             arct_reader** out_reader);
ARCT_API void arct_reader_close(arct_reader* reader); /* NULL 허용 */
ARCT_API arct_status arct_reader_format(const arct_reader* reader, uint32_t* out_format);
ARCT_API arct_status arct_reader_entry_count(const arct_reader* reader, uint64_t* out_count);
ARCT_API arct_status arct_reader_entry_info(const arct_reader* reader, uint64_t index, arct_entry_info* out_info);
/* 경로로 찾는다. 없으면 ARCT_ERROR_NOT_FOUND */
ARCT_API arct_status arct_reader_find(const arct_reader* reader, const char* path, uint64_t* out_index);
ARCT_API arct_status arct_reader_read_entry(const arct_reader* reader, const char* path, arct_buffer* out_buffer);
/* 사용자 버퍼로. out_written 에 쓴 크기. 엔트리가 더 크면 ARCT_ERROR_BUFFER_TOO_SMALL (out_written = 필요한 크기) */
ARCT_API arct_status arct_reader_read_entry_into(const arct_reader* reader, const char* path, void* buffer,
                                                 size_t capacity, uint64_t* out_written);
ARCT_API arct_status arct_reader_extract_entry(const arct_reader* reader, const char* path, const char* destination,
                                               const arct_extract_options* options, arct_extract_result* out_result);
ARCT_API arct_status arct_reader_extract_all(const arct_reader* reader, const char* destination,
                                             const arct_extract_options* options, arct_extract_result* out_result);
/* 손상은 ARCT_OK + out_result->ok == 0 으로 보고한다 (취소 · IO 오류만 실패 상태) */
ARCT_API arct_status arct_reader_verify(const arct_reader* reader, arct_verify_result* out_result);

/* ---- 쓰기 ---- */
ARCT_API arct_status arct_writer_create(const char* path, uint32_t format, const arct_writer_options* options,
                                        arct_writer** out_writer);
ARCT_API arct_status arct_writer_add_file(arct_writer* writer, const char* source_path, const char* archive_path,
                                          const arct_entry_options* options); /* archive_path NULL = 파일 이름 */
ARCT_API arct_status arct_writer_add_directory(arct_writer* writer, const char* source_directory,
                                               const char* archive_prefix, uint32_t recursive);
ARCT_API arct_status arct_writer_add_directory_entry(arct_writer* writer, const char* archive_path);
ARCT_API arct_status arct_writer_add_buffer(arct_writer* writer, const char* archive_path, const void* data,
                                            size_t size, const arct_entry_options* options);
ARCT_API arct_status arct_writer_finish(arct_writer* writer);
/* finish 하지 않았으면 버린다 (임시 파일 삭제). NULL 허용 */
ARCT_API void arct_writer_close(arct_writer* writer);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ARCHIVORYTA_C_API_H */
