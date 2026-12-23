// 읽기 전용 Archive FileSystem: example_virtual_filesystem <archive> [path]
#include <cstdio>

#include <archivoryta/Archivoryta.hpp>

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <archive> [directory]\n", argv[0]);
        return 2;
    }
    using namespace archivoryta;
    auto fs = ArchiveFileSystem::mount(argv[1]);
    if (!fs) {
        std::fprintf(stderr, "%s\n", fs.error().describe().c_str());
        return 1;
    }
    auto entries = (*fs)->enumerate(argc > 2 ? argv[2] : "", true);
    if (!entries) {
        std::fprintf(stderr, "%s\n", entries.error().describe().c_str());
        return 1;
    }
    for (const auto& e : *entries) {
        std::printf("%s%s%s\n", e.path.c_str(), e.isDirectory ? "/" : "",
                    e.implicitDirectory ? "  (implicit)" : "");
    }
    return 0;
}
