// 아카이브 읽기: example_read_archive <archive> [extract-dir]
#include <cstdio>

#include <archivoryta/Archivoryta.hpp>

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <archive> [extract-dir]\n", argv[0]);
        return 2;
    }
    using namespace archivoryta;
    auto reader = ArchiveReader::open(argv[1]); // 형식 자동 감지 (시그니처 + 구조)
    if (!reader) {
        std::fprintf(stderr, "%s\n", reader.error().describe().c_str());
        return 1;
    }
    std::printf("format: %s, %zu entries\n", std::string(formatName(reader->format())).c_str(),
                reader->entries().size());
    for (const auto& e : reader->entries()) {
        std::printf("  %-9s %10llu  %s\n", std::string(entryTypeName(e.type)).c_str(),
                    static_cast<unsigned long long>(e.uncompressedSize), e.path.c_str());
    }
    auto report = reader->verify();
    if (!report) {
        std::fprintf(stderr, "%s\n", report.error().describe().c_str());
        return 1;
    }
    std::printf("verify: %s\n", report->ok() ? "ok" : "FAILED");
    if (argc > 2) {
        ExtractOptions options; // 기본: 덮어쓰기 Reject · 링크 Reject · 대소문자 충돌 거부
        auto summary = reader->extractAll(argv[2], options);
        if (!summary) {
            std::fprintf(stderr, "%s\n", summary.error().describe().c_str());
            return 1;
        }
        std::printf("extracted %llu files\n", static_cast<unsigned long long>(summary->filesWritten));
    }
    return report->ok() ? 0 : 3;
}
