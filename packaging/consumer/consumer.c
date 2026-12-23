/* 패키지 소비자 (순수 C11) — C ABI 만으로 쓰기 → 읽기 → 검증 → 추출 */
#include <stdio.h>
#include <string.h>

#include <archivoryta/c_api/archivoryta.h>

#define EXPECT(cond)                                                                                                   \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "FAILED: %s (line %d): %s\n", #cond, __LINE__, arct_last_error_message());                 \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

int main(int argc, char** argv) {
    const char* work = argc > 1 ? argv[1] : "consumer-c-work";
    char archive[1024];
    char out[1024];
    snprintf(archive, sizeof archive, "%s.zip", work);
    snprintf(out, sizeof out, "%s-out", work);

    printf("Archivoryta %s (C ABI %u)\n", arct_version_string(), (unsigned)arct_abi_version());
    EXPECT(arct_abi_version() >= 1);

    arct_writer* writer = NULL;
    arct_writer_options wo;
    arct_writer_options_init(&wo);
    wo.flags |= ARCT_WRITER_OVERWRITE; /* 다시 실행해도 되게 */
    EXPECT(arct_writer_create(archive, ARCT_FORMAT_ZIP, &wo, &writer) == ARCT_OK);
    static const char hello[] = "hello from C";
    EXPECT(arct_writer_add_buffer(writer, "c/hello.txt", hello, sizeof hello - 1, NULL) == ARCT_OK);
    EXPECT(arct_writer_add_directory_entry(writer, "c/empty") == ARCT_OK);
    /* 경로 이탈은 거부 */
    EXPECT(arct_writer_add_buffer(writer, "../evil.txt", hello, 1, NULL) == ARCT_ERROR_UNSAFE_PATH);
    EXPECT(arct_writer_finish(writer) == ARCT_OK);
    arct_writer_close(writer);

    arct_reader* reader = NULL;
    EXPECT(arct_reader_open(archive, NULL, &reader) == ARCT_OK);
    uint64_t count = 0;
    EXPECT(arct_reader_entry_count(reader, &count) == ARCT_OK && count >= 2); /* c/hello.txt · c/empty (+ 부모 디렉터리) */
    uint64_t index = 0;
    EXPECT(arct_reader_find(reader, "c/empty", &index) == ARCT_OK);

    arct_buffer buffer = {0};
    EXPECT(arct_reader_read_entry(reader, "c/hello.txt", &buffer) == ARCT_OK);
    EXPECT(buffer.size == sizeof hello - 1 && memcmp(buffer.data, hello, buffer.size) == 0);
    arct_buffer_free(&buffer);
    EXPECT(buffer.data == NULL);

    arct_verify_result verify;
    memset(&verify, 0, sizeof verify);
    verify.struct_size = sizeof verify;
    EXPECT(arct_reader_verify(reader, &verify) == ARCT_OK && verify.ok == 1);

    arct_extract_options eo;
    arct_extract_options_init(&eo);
    eo.overwrite = ARCT_OVERWRITE_REPLACE;
    arct_extract_result er;
    memset(&er, 0, sizeof er);
    er.struct_size = sizeof er;
    EXPECT(arct_reader_extract_all(reader, out, &eo, &er) == ARCT_OK && er.files_written == 1);
    arct_reader_close(reader);
    printf("consumer_c OK\n");
    return 0;
}
