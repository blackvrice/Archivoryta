# Archivoryta

크로스 플랫폼 C++23 범용 **아카이브 · 패키징 SDK**. 아카이브 생성 · 탐색 · 추출 · 검증 · 스트리밍 ·
읽기 전용 가상 파일 시스템 · 패키지 매니페스트를 하나의 API (C++ · C ABI) 와 CLI 로 제공한다.
외부에서 받은 아카이브는 **신뢰하지 않는 입력**으로 다룬다 (경로 이탈 · 압축 폭탄 · 손상 헤더 방어가 기본값).

- 버전 **0.1.0** (Archive Foundation) · namespace `archivoryta` · CMake 타깃 `Archivoryta::Archivoryta` · C ABI 접두사 `arct_` · MIT License
- 형식: **ZIP** (Store · Deflate · ZIP64) · **TAR** (USTAR 쓰기 + pax · GNU 읽기) · **TAR.GZ · TAR.ZST · TAR.LZ4**
- 압축 백엔드: [Compressoryta](docs/Dependencies.md) 0.1.0 · 공통 기반: Axiontela 0.3.0 · JSON (선택): Serivexa 0.2.0
- 검증된 플랫폼: **Windows x64 (MSVC 19.44)** · **Linux x64 (GCC 14 · Clang 19, Docker Ubuntu 24.04)** —
  macOS · ARM64 는 **Unverified** ([PlatformSupport](docs/PlatformSupport.md))

상태 표기 (모든 문서 공통): **Implemented** (구현 · 테스트 있음) · **Verified** (구현 + 외부 도구 · 다른 플랫폼에서 확인) ·
**Partial** (일부만) · **Planned** (로드맵) · **Unverified** (코드는 있으나 실측하지 않음)

## 빠른 예

```cpp
#include <archivoryta/Archivoryta.hpp>
using namespace archivoryta;

auto reader = ArchiveReader::open("assets.zip");          // 형식은 시그니처 + 구조로 감지 (확장자 무시)
if (!reader) { std::puts(reader.error().describe().c_str()); return 1; }

for (const auto& entry : reader->entries())
    std::printf("%10llu  %s\n", (unsigned long long)entry.uncompressedSize, entry.path.c_str());

auto data   = reader->readEntry("textures/player.png");   // Result<std::vector<std::byte>>
auto stream = reader->openEntry("video/intro.webm");      // 조각 읽기 (전체를 메모리에 올리지 않는다)
auto result = reader->extractAll("./output");             // Zip Slip · 링크 · 덮어쓰기 (기본 Reject) 방어
auto report = reader->verify();                           // CRC32 · 크기 · 구조
```

```cpp
WriterOptions options;
options.deterministic = true;                            // 같은 입력 → 같은 바이트
auto writer = ArchiveWriter::create("package.zip", ArchiveFormat::Zip, options);
if (!writer) return 1;
if (auto s = writer->addFile("README.md"); !s) return 1;
if (auto s = writer->addDirectory("assets", "assets"); !s) return 1;
auto summary = writer->finish();                         // 임시 파일 → 원자적 교체. 실패 · abort 면 임시 파일 삭제
```

```cmake
find_package(Archivoryta 0.1 CONFIG REQUIRED)
target_link_libraries(MyApplication PRIVATE Archivoryta::Archivoryta)
```

```
archivoryta create package.zip ./assets --deterministic
archivoryta list package.zip --long
archivoryta extract package.zip ./output --overwrite skip --max-size 2G
archivoryta verify package.zip --json
archivoryta search package.zip "**/*.png"
```

## 0.1.0 에서 되는 것 · 안 되는 것

| 영역 | 상태 | 비고 |
|---|---|---|
| ZIP 읽기 · 쓰기 (Store · Deflate · CRC32 · UTF-8 · Data Descriptor · 빈 파일/디렉터리) | **Verified** | Python zipfile · Windows bsdtar 와 양방향 (bsdtar 가 만든 비 ASCII 이름 ZIP 은 UTF-8 플래그 없이 CP949 로 저장되어 CP437 로 읽힘 — bsdtar 쪽 한계) |
| ZIP64 (엔트리 > 65535 · ZIP64 extra) | **Verified** (≥ 4 GiB 엔트리는 **Unverified**) | 70,000 엔트리 양방향 확인. 4 GiB 넘는 실제 엔트리는 실측하지 않음 |
| TAR (USTAR 쓰기, pax · GNU longname 읽기, 긴 · 비 ASCII 이름은 pax 쓰기) | **Verified** | Python tarfile · bsdtar · GNU tar 1.35 |
| TAR.GZ · TAR.ZST | **Verified** | Python tarfile (gz) · bsdtar · GNU tar 1.35 (+ gzip · zstd) |
| TAR.LZ4 | **Verified** (Linux) | GNU tar 1.35 + lz4 1.9.4 CLI 와 양방향 (Linux). Windows bsdtar 는 lz4 프로그램이 없어 확인 못 함 |
| 형식 자동 감지 (시그니처 + 구조) | **Implemented** | |
| 순차 읽기 (`ArchiveStreamReader`, 비탐색 입력) | **Partial** | TAR 계열만. ZIP 순차 읽기는 UnsupportedFeature (0.2.0) |
| 읽기 전용 VFS (`ArchiveFileSystem`) | **Implemented** | 다중 마운트 · 오버레이는 Planned (0.4.0) |
| 패키지 매니페스트 · SHA-256 검증 | **Implemented** | 서명은 Planned (0.6.0, Cryptoryta) |
| C ABI (`arct_*`) | **Implemented** | |
| CLI (`archivoryta`) | **Implemented** | |
| 기존 아카이브 수정 · 삭제 (Append · Modify) | **Planned** (0.2.0) | |
| 7z · CPIO · PAX 쓰기 · 암호화 ZIP · 다중 디스크 ZIP | **Planned / Unsupported** | 명시적 `UnsupportedFeature` · `UnsupportedFormat` |

전체 목록: [docs/ArchiveFormats.md](docs/ArchiveFormats.md) · 보안: [docs/Security.md](docs/Security.md) ·
테스트 · 남은 문제: [CHANGELOG.md](CHANGELOG.md) · 로드맵: [ROADMAP.md](ROADMAP.md)

## 빌드

```powershell
.\build.cmd --preset windows-msvc                 # VS 개발 환경을 잡고 cmake 실행 (Ninja Multi-Config)
.\build.cmd --build --preset windows-msvc-release
.\build.cmd ctest --preset windows-msvc-release
```

```sh
cmake --preset linux-gcc && cmake --build --preset linux-gcc-release && ctest --preset linux-gcc-release
```

의존 SDK 는 `archivoryta.lock.json` 의 **정확한 버전 · SHA-256** 으로 바이너리 패키지를 받는다 (PACKAGE 모드, 기본).
잠금 파일에 그 플랫폼 패키지가 없으면 `-DARCHIVORYTA_DEPENDENCY_MODE=SOURCE` (형제 폴더의 체크아웃) 또는 `SYSTEM`.
자세히: [docs/Build.md](docs/Build.md) · [docs/Installation.md](docs/Installation.md) · [docs/Dependencies.md](docs/Dependencies.md)

## 문서

[GettingStarted](docs/GettingStarted.md) · [Architecture](docs/Architecture.md) · [ArchiveFormats](docs/ArchiveFormats.md) ·
[ArchiveReader](docs/ArchiveReader.md) · [ArchiveWriter](docs/ArchiveWriter.md) · [Streaming](docs/Streaming.md) ·
[VirtualFileSystem](docs/VirtualFileSystem.md) · [PackageFormat](docs/PackageFormat.md) · [Metadata](docs/Metadata.md) ·
[Security](docs/Security.md) · [Integrity](docs/Integrity.md) · [MemoryOwnership](docs/MemoryOwnership.md) ·
[ThreadSafety](docs/ThreadSafety.md) · [Performance](docs/Performance.md) · [C_API](docs/C_API.md) · [CLI](docs/CLI.md) ·
[PlatformSupport](docs/PlatformSupport.md) · [Versioning](docs/Versioning.md) · [Build](docs/Build.md) ·
[Installation](docs/Installation.md) · [Dependencies](docs/Dependencies.md)

## 라이선스

MIT ([LICENSE](LICENSE)). 의존 SDK 와 그 안에 든 서드파티: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)
