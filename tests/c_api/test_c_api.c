/* C ABI 테스트 — 순수 C11 로 컴파일한다 (C++ 타입 · 예외가 헤더에 새지 않는지도 확인). */
#include <archivoryta/c_api/archivoryta.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

#define CHECK(cond)                                                                                         \
    do {                                                                                                    \
        if (!(cond)) {                                                                                      \
            fprintf(stderr, "%s:%d: CHECK failed: %s (last error: %s)\n", __FILE__, __LINE__, #cond,       \
                    arct_last_error_message());                                                             \
            ++failures;                                                                                     \
        }                                                                                                   \
    } while (0)

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: test_c_api <work-dir>\n");
        return 2;
    }
    const char* dir = argv[1];
    char zipPath[1024];
    char outDir[1024];
    char srcFile[1024];
    snprintf(zipPath, sizeof zipPath, "%s/c_api_test.zip", dir);
    snprintf(outDir, sizeof outDir, "%s/c_api_out", dir);
    snprintf(srcFile, sizeof srcFile, "%s/c_api_source.txt", dir);
    remove(zipPath);
    {
        FILE* f = fopen(srcFile, "wb");
        CHECK(f != NULL);
        if (f) {
            fputs("file from disk", f);
            fclose(f);
        }
    }

    CHECK(arct_abi_version() == ARCT_C_ABI_VERSION);
    CHECK(strcmp(arct_version_string(), ARCHIVORYTA_VERSION_STRING) == 0);
    CHECK(strcmp(arct_status_name(ARCT_ERROR_UNSAFE_PATH), "UnsafePath") == 0);
    CHECK(strcmp(arct_format_name(ARCT_FORMAT_TAR_ZSTD), "tar.zst") == 0);
    CHECK(arct_format_from_name("tgz") == ARCT_FORMAT_TAR_GZIP);

    /* 잘못된 인자 → 오류 코드 + 스레드별 메시지 */
    arct_reader* none = NULL;
    CHECK(arct_reader_open(NULL, NULL, &none) == ARCT_ERROR_INVALID_ARGUMENT);
    CHECK(arct_last_error_code() == ARCT_ERROR_INVALID_ARGUMENT);
    CHECK(strlen(arct_last_error_message()) > 0);
    arct_clear_error();
    CHECK(arct_last_error_code() == ARCT_OK);

    /* 쓰기 */
    arct_writer_options wo;
    arct_writer_options_init(&wo);
    wo.flags = ARCT_WRITER_DETERMINISTIC;
    arct_writer* w = NULL;
    CHECK(arct_writer_create(zipPath, ARCT_FORMAT_ZIP, &wo, &w) == ARCT_OK);
    const char hello[] = "hello from C";
    arct_entry_options eo;
    arct_entry_options_init(&eo);
    eo.has_compression = 1;
    eo.compression = ARCT_COMPRESSION_NONE;
    CHECK(arct_writer_add_buffer(w, "docs/hello.txt", hello, strlen(hello), &eo) == ARCT_OK);
    CHECK(arct_writer_add_buffer(w, "../evil.txt", hello, strlen(hello), NULL) == ARCT_ERROR_UNSAFE_PATH);
    CHECK(arct_writer_add_file(w, srcFile, "disk.txt", NULL) == ARCT_OK);
    CHECK(arct_writer_add_directory_entry(w, "empty") == ARCT_OK);
    CHECK(arct_writer_finish(w) == ARCT_OK);
    CHECK(arct_writer_finish(w) == ARCT_ERROR_INVALID_STATE);
    arct_writer_close(w);

    /* 읽기 */
    arct_limits limits;
    arct_limits_init(&limits);
    limits.max_entry_count = 100;
    arct_open_options oo;
    arct_open_options_init(&oo);
    oo.limits = &limits;
    arct_reader* r = NULL;
    CHECK(arct_reader_open(zipPath, &oo, &r) == ARCT_OK);
    uint32_t format = 0;
    CHECK(arct_reader_format(r, &format) == ARCT_OK && format == ARCT_FORMAT_ZIP);
    uint64_t count = 0;
    CHECK(arct_reader_entry_count(r, &count) == ARCT_OK && count == 3);
    for (uint64_t i = 0; i < count; ++i) {
        arct_entry_info info;
        memset(&info, 0, sizeof info);
        info.struct_size = sizeof info;
        CHECK(arct_reader_entry_info(r, i, &info) == ARCT_OK);
        CHECK(info.path != NULL && info.path[0] != '\0');
    }
    arct_entry_info small;
    small.struct_size = 4; /* 너무 작다 */
    CHECK(arct_reader_entry_info(r, 0, &small) == ARCT_ERROR_INVALID_ARGUMENT);
    {
        /* 더 새 헤더로 빌드한 호출자: 구조체가 더 크다 → 받아들이고, 모르는 뒤쪽 바이트는 건드리지 않는다 */
        struct {
            arct_entry_info info;
            unsigned char future[32];
        } bigger;
        memset(&bigger, 0xAB, sizeof bigger);
        bigger.info.struct_size = (uint32_t)sizeof bigger;
        CHECK(arct_reader_entry_info(r, 0, &bigger.info) == ARCT_OK);
        CHECK(bigger.info.struct_size == (uint32_t)sizeof bigger);
        CHECK(bigger.future[0] == 0xAB && bigger.future[31] == 0xAB);
    }

    uint64_t index = 99;
    CHECK(arct_reader_find(r, "docs\\hello.txt", &index) == ARCT_OK && index == 0);
    CHECK(arct_reader_find(r, "nope", &index) == ARCT_ERROR_NOT_FOUND);

    arct_buffer buf = {NULL, 0};
    CHECK(arct_reader_read_entry(r, "docs/hello.txt", &buf) == ARCT_OK);
    CHECK(buf.size == strlen(hello) && memcmp(buf.data, hello, buf.size) == 0);
    arct_buffer_free(&buf);
    CHECK(buf.data == NULL && buf.size == 0);

    char tiny[4];
    uint64_t written = 0;
    CHECK(arct_reader_read_entry_into(r, "docs/hello.txt", tiny, sizeof tiny, &written) == ARCT_ERROR_BUFFER_TOO_SMALL);
    CHECK(written == strlen(hello));
    char roomy[64];
    CHECK(arct_reader_read_entry_into(r, "disk.txt", roomy, sizeof roomy, &written) == ARCT_OK);
    CHECK(written == 14 && memcmp(roomy, "file from disk", 14) == 0);

    arct_verify_result vr;
    memset(&vr, 0, sizeof vr);
    vr.struct_size = sizeof vr;
    CHECK(arct_reader_verify(r, &vr) == ARCT_OK);
    CHECK(vr.ok == 1 && vr.entries_checked == 3);

    arct_extract_options xo;
    arct_extract_options_init(&xo);
    arct_extract_result xr;
    memset(&xr, 0, sizeof xr);
    xr.struct_size = sizeof xr;
    CHECK(arct_reader_extract_all(r, outDir, &xo, &xr) == ARCT_OK);
    CHECK(xr.files_written == 2);
    /* 다시 추출 — 기본 Reject */
    CHECK(arct_reader_extract_all(r, outDir, &xo, &xr) == ARCT_ERROR_ALREADY_EXISTS);
    xo.overwrite = ARCT_OVERWRITE_SKIP;
    CHECK(arct_reader_extract_all(r, outDir, &xo, &xr) == ARCT_OK);
    CHECK(xr.entries_skipped == 2);
    arct_reader_close(r);
    arct_reader_close(NULL);

    /* 메모리에서 · 손상 데이터 */
    {
        FILE* f = fopen(zipPath, "rb");
        CHECK(f != NULL);
        if (f) {
            fseek(f, 0, SEEK_END);
            long size = ftell(f);
            fseek(f, 0, SEEK_SET);
            unsigned char* data = (unsigned char*)arct_alloc((size_t)size);
            CHECK(fread(data, 1, (size_t)size, f) == (size_t)size);
            fclose(f);
            arct_reader* m = NULL;
            CHECK(arct_reader_open_memory(data, (size_t)size, NULL, &m) == ARCT_OK);
            arct_reader_close(m);
            /* 첫 중앙 디렉터리 엔트리 (파일) 를 깨뜨린다 */
            for (long i = 0; i + 46 < size; ++i) {
                if (data[i] == 0x50 && data[i + 1] == 0x4b && data[i + 2] == 0x01 && data[i + 3] == 0x02) {
                    data[i + 46] ^= 0xFF; /* 이름 첫 글자 */
                    data[i + 16] ^= 0x55; /* CRC */
                    break;
                }
            }
            arct_reader* bad = NULL;
            arct_status st = arct_reader_open_memory(data, (size_t)size, NULL, &bad);
            if (st == ARCT_OK) {
                arct_verify_result v2;
                memset(&v2, 0, sizeof v2);
                v2.struct_size = sizeof v2;
                CHECK(arct_reader_verify(bad, &v2) == ARCT_OK);
                CHECK(v2.ok == 0 && v2.first_issue[0] != '\0');
                arct_reader_close(bad);
            } else {
                CHECK(bad == NULL);
            }
            CHECK(arct_reader_open_memory("garbage", 7, NULL, &bad) == ARCT_ERROR_UNSUPPORTED_FORMAT);
            arct_free(data);
        }
    }

    if (failures) {
        fprintf(stderr, "%d C API check(s) failed\n", failures);
        return 1;
    }
    printf("C API: all checks passed\n");
    return 0;
}
