// ZIP · TAR 파서 퍼즈 대상. libFuzzer (ARCHIVORYTA_ENABLE_LIBFUZZER, Clang) 또는 fuzz_smoke (모든 컴파일러) 가 부른다.
// 신뢰할 수 없는 바이트를 열고 · 나열하고 · 모든 엔트리를 읽고 · 검증하고 · VFS 로 탐색한다. 크래시 · 무한 루프 · 정의되지 않은 동작이
// 없어야 한다 (ASan/UBSan 빌드). 결과 오류는 정상이다.
#include "fuzz_targets.hpp"

#include <archivoryta/Archivoryta.hpp>

namespace fuzzing {

using namespace archivoryta;

namespace {

ArchiveOptions fuzzOptions(ArchiveFormat format) {
    ArchiveOptions o;
    o.format = format;
    o.tolerateUnsafeNames = true;
    o.duplicates = DuplicatePolicy::KeepLast;
    o.limits.maxEntryCount = 4096;
    o.limits.maxEntrySize = 8 * kMiB;
    o.limits.maxTotalSize = 32 * kMiB;
    o.limits.maxMemoryUsage = 32 * kMiB;
    o.limits.maxMetadataSize = 1 * kMiB;
    return o;
}

void exercise(ConstByteSpan data, ArchiveFormat format) {
    auto r = ArchiveReader::openMemory(data, fuzzOptions(format));
    if (!r) {
        return;
    }
    (void)r->metadata();
    (void)r->list("", true);
    (void)r->search("**");
    std::byte buffer[4096];
    for (const auto& e : r->entries()) {
        (void)r->exists(e.path);
        auto s = r->openEntry(e);
        if (!s) {
            continue;
        }
        for (;;) {
            auto n = (*s)->read(buffer);
            if (!n || *n == 0) {
                break;
            }
        }
    }
    (void)r->verify();
    auto fs = ArchiveFileSystem::mount(std::move(*r));
    if (fs) {
        (void)(*fs)->enumerate("", true);
    }
}

void exerciseStream(ConstByteSpan data) {
    MemoryInput in(data);
    auto sr = ArchiveStreamReader::open(in, fuzzOptions(ArchiveFormat::Unknown));
    if (!sr) {
        return;
    }
    std::byte buffer[4096];
    for (int i = 0; i < 4096; ++i) {
        auto e = sr->next();
        if (!e || !*e) {
            return;
        }
        for (;;) {
            auto n = sr->entryData().read(buffer);
            if (!n || *n == 0) {
                break;
            }
        }
    }
}

} // namespace

int fuzzZip(const unsigned char* data, size_t size) {
    const ConstByteSpan span(reinterpret_cast<const std::byte*>(data), size);
    exercise(span, ArchiveFormat::Zip);
    exercise(span, ArchiveFormat::Unknown);
    return 0;
}

int fuzzTar(const unsigned char* data, size_t size) {
    const ConstByteSpan span(reinterpret_cast<const std::byte*>(data), size);
    exercise(span, ArchiveFormat::Tar);
    exercise(span, ArchiveFormat::Unknown);
    exerciseStream(span);
    return 0;
}

} // namespace fuzzing
