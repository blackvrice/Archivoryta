/* C ABI 예제: example_c_api <archive> */
#include <stdio.h>

#include <archivoryta/c_api/archivoryta.h>

int main(int argc, char** argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s <archive>\n", argv[0]);
        return 2;
    }
    arct_reader* reader = NULL;
    if (arct_reader_open(argv[1], NULL, &reader) != ARCT_OK) {
        fprintf(stderr, "open failed: %s\n", arct_last_error_message());
        return 1;
    }
    uint64_t count = 0;
    arct_reader_entry_count(reader, &count);
    for (uint64_t i = 0; i < count; ++i) {
        arct_entry_info info = {sizeof(arct_entry_info)};
        if (arct_reader_entry_info(reader, i, &info) == ARCT_OK) {
            printf("%llu\t%s\n", (unsigned long long)info.uncompressed_size, info.path);
        }
    }
    arct_verify_result result = {sizeof(arct_verify_result)};
    if (arct_reader_verify(reader, &result) != ARCT_OK) {
        fprintf(stderr, "verify failed: %s\n", arct_last_error_message());
        arct_reader_close(reader);
        return 1;
    }
    printf("verify: %s\n", result.ok ? "ok" : result.first_issue);
    arct_reader_close(reader);
    return result.ok ? 0 : 3;
}
