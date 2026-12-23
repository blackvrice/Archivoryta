// 패키지 소비자 (C++) — 쓰기 → 읽기 → 검증 → 추출 → VFS → (있으면) 패키지 매니페스트
#include <archivoryta/Archivoryta.hpp>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace archivoryta;

static ConstByteSpan text(std::string_view s) {
    return std::as_bytes(std::span(s.data(), s.size()));
}

#define EXPECT(cond)                                                                                                   \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "FAILED: %s (line %d)\n", #cond, __LINE__);                                           \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (false)

int main(int argc, char** argv) {
    const fs::path work = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "archivoryta-consumer";
    fs::remove_all(work);
    fs::create_directories(work / "src" / "sub");
    std::ofstream(work / "src" / "hello.txt") << "hello archivoryta";
    std::ofstream(work / "src" / "sub" / "data.bin") << std::string(100000, 'z');

    const auto v = versionInfo();
    std::printf("Archivoryta %s (Compressoryta %s)\n", v.version.data(), v.compressorytaVersion.data());
    EXPECT(v.major == 0 && v.minor == 1);

    for (auto format : {ArchiveFormat::Zip, ArchiveFormat::Tar, ArchiveFormat::TarGzip, ArchiveFormat::TarZstd,
                        ArchiveFormat::TarLz4}) {
        const fs::path archive = work / ("out." + std::string(formatName(format)));
        {
            WriterOptions wo;
            wo.deterministic = true;
            auto w = ArchiveWriter::create(archive, format, wo);
            EXPECT(w);
            EXPECT(w->addDirectory(work / "src", "pkg"));
            EXPECT(w->addBuffer("pkg/inline.txt", text("inline")));
            EXPECT(w->finish());
        }
        auto r = ArchiveReader::open(archive);
        EXPECT(r);
        EXPECT(r->format() == format);
        EXPECT(r->exists("pkg/sub/data.bin"));
        auto data = r->readEntry("pkg/hello.txt");
        EXPECT(data && data->size() == 17);
        auto report = r->verify();
        EXPECT(report && report->ok());
        auto summary = r->extractAll(work / ("x-" + std::string(formatName(format))));
        EXPECT(summary && summary->filesWritten == 3);
        EXPECT(fs::file_size(work / ("x-" + std::string(formatName(format))) / "pkg" / "sub" / "data.bin") == 100000);

        auto vfs = ArchiveFileSystem::mount(archive);
        EXPECT(vfs);
        EXPECT((*vfs)->exists("pkg/sub"));
        auto inlineData = (*vfs)->readFile("pkg/inline.txt");
        EXPECT(inlineData && inlineData->size() == 6);
        std::printf("  %-8s ok (%zu entries)\n", std::string(formatName(format)).c_str(), r->entries().size());
    }

    // 악성 경로는 거부된다 (Zip Slip) — 소비자 쪽에서도 같은 정책
    {
        auto w = ArchiveWriter::create(work / "bad.zip", ArchiveFormat::Zip);
        EXPECT(w);
        EXPECT(!w->addBuffer("../escape.txt", text("x")));
        w->abort();
    }

#if ARCHIVORYTA_HAS_PACKAGE
    {
        PackageManifest m;
        m.id = "example.consumer";
        m.name = "Consumer";
        m.version = "1.0.0";
        {
            auto w = ArchiveWriter::create(work / "consumer.pkg.zip", ArchiveFormat::Zip);
            EXPECT(w);
            PackageBuilder b(*w, m);
            EXPECT(b.addDirectory(work / "src", ""));
            EXPECT(b.finish());
        }
        auto r = ArchiveReader::open(work / "consumer.pkg.zip");
        EXPECT(r);
        auto manifest = readPackageManifest(*r);
        EXPECT(manifest && manifest->files.size() == 2);
        auto verified = verifyPackage(*r, *manifest);
        EXPECT(verified && verified->ok());
        std::printf("  package  ok (%llu files)\n", static_cast<unsigned long long>(verified->filesChecked));
    }
#endif
    std::printf("consumer_cpp OK\n");
    return 0;
}
