# Getting Started

## 1. 패키지로 쓰기 (권장)

1. `Archivoryta-0.1.0-<platform>.zip` 과 매니페스트가 가리키는 의존 SDK 패키지 (Axiontela 0.3.0 · Compressoryta 0.1.0 ·
   Serivexa 0.2.0) 를 받는다. 정확한 파일 · SHA-256 은 패키지의 `lib/cmake/Archivoryta/archivoryta.lock.json`.
2. CMake:

```cmake
cmake_minimum_required(VERSION 3.28)
project(MyApp LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)
find_package(Archivoryta 0.1 CONFIG REQUIRED)
add_executable(MyApp main.cpp)
target_link_libraries(MyApp PRIVATE Archivoryta::Archivoryta)
```

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH="<Archivoryta>;<Axiontela>;<Compressoryta>;<Serivexa>"
```

MSVC 에서는 `/utf-8` 을 권장한다 (헤더 주석이 UTF-8 한국어). C++23 (`std::expected`) 이 필요하다:
MSVC 19.40+ · GCC 14+ · Clang 19+ (libstdc++) — [PlatformSupport](PlatformSupport.md).

## 2. 읽기

```cpp
#include <archivoryta/Archivoryta.hpp>
using namespace archivoryta;

int main() {
    auto reader = ArchiveReader::open("assets.zip");
    if (!reader) {
        std::fprintf(stderr, "%s\n", reader.error().describe().c_str());
        return 1;
    }
    for (const auto& e : reader->entries()) {
        std::printf("%s %llu\n", e.path.c_str(), static_cast<unsigned long long>(e.uncompressedSize));
    }
    if (auto data = reader->readEntry("config/settings.json")) {
        // data->size() 바이트
    }
    ExtractOptions options;
    options.overwrite = OverwritePolicy::Skip;
    auto summary = reader->extractAll("out", options);
    return summary ? 0 : 1;
}
```

## 3. 쓰기

```cpp
WriterOptions wo;
wo.compression = ArchiveCompression::Deflate;
wo.level = 9;
wo.deterministic = true;
auto writer = ArchiveWriter::create("dist.zip", ArchiveFormat::Zip, wo);
if (!writer) return 1;
if (auto s = writer->addDirectory("build/bin", "bin"); !s) return 1;
const std::string note = "built by CI";
if (auto s = writer->addBuffer("NOTE.txt", std::as_bytes(std::span(note))); !s) return 1;
auto summary = writer->finish();
```

## 4. 가상 파일 시스템

```cpp
auto fs = ArchiveFileSystem::mount("data.tar.zst");
if (!fs) return 1;
if ((*fs)->exists("shaders/basic.vert")) {
    auto bytes = (*fs)->readFile("shaders/basic.vert");
}
for (const auto& e : *(*fs)->enumerate("textures", /*recursive*/ true)) { /* e.path, e.size */ }
```

## 5. C ABI

```c
#include <archivoryta/c_api/archivoryta.h>
arct_reader* r = NULL;
if (arct_reader_open("assets.zip", NULL, &r) != ARCT_OK) { puts(arct_last_error_message()); return 1; }
arct_buffer b = {0};
if (arct_reader_read_entry(r, "readme.txt", &b) == ARCT_OK) { fwrite(b.data, 1, b.size, stdout); arct_buffer_free(&b); }
arct_reader_close(r);
```

## 6. CLI

```
archivoryta create out.tar.zst ./folder --level 19 --deterministic
archivoryta info out.tar.zst
archivoryta extract out.tar.zst -o ./restore
```

예제 전체: 패키지의 `examples/` (독립 CMake 프로젝트로 빌드된다).
