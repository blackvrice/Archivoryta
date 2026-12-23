// 아카이브 만들기: example_create_archive <out.zip|out.tar.gz|...> <input-dir>
#include <cstdio>

#include <archivoryta/Archivoryta.hpp>

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: %s <archive> <input-dir>\n", argv[0]);
        return 2;
    }
    using namespace archivoryta;
    const auto format = ArchiveFormatRegistry::fromExtension(argv[1]).value_or(ArchiveFormat::Zip);
    WriterOptions options;
    options.deterministic = true; // 같은 입력 → 같은 바이트
    auto writer = ArchiveWriter::create(argv[1], format, options);
    if (!writer) {
        std::fprintf(stderr, "%s\n", writer.error().describe().c_str());
        return 1;
    }
    if (auto s = writer->addDirectory(argv[2], "content"); !s) {
        std::fprintf(stderr, "%s\n", s.error().describe().c_str());
        return 1; // writer 소멸 → 임시 파일 삭제, 대상 파일은 생기지 않는다
    }
    const char note[] = "created by Archivoryta\n";
    if (auto s = writer->addBuffer("NOTE.txt", std::as_bytes(std::span(note, sizeof note - 1))); !s) {
        std::fprintf(stderr, "%s\n", s.error().describe().c_str());
        return 1;
    }
    auto summary = writer->finish();
    if (!summary) {
        std::fprintf(stderr, "%s\n", summary.error().describe().c_str());
        return 1;
    }
    std::printf("%s: %llu entries, %llu bytes\n", std::string(formatName(format)).c_str(),
                static_cast<unsigned long long>(summary->entryCount),
                static_cast<unsigned long long>(summary->archiveSize));
    return 0;
}
