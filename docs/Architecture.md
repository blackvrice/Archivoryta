# Architecture

상태 표기: **Implemented** · **Verified** · **Partial** · **Planned** · **Unverified**

## 계층

```
 CLI (src/cli/main.cpp → archivoryta)                         SDK 공개 API 만 쓴다 (같은 보안 정책)
 C ABI (c_api/archivoryta.h, src/c_api/CApi.cpp)              불투명 핸들 · 고정 폭 정수 · 예외 차단 · 스레드별 오류
 ───────────────────────────────────────────────────────────────────────────────────────────────
 C++ 공개 API  namespace archivoryta::inline abi_v0_1
   archive/   ArchiveReader · ArchiveWriter · ArchiveStreamReader · ArchiveEntryInfo · ArchiveOptions
   vfs/       ArchiveFileSystem (ReadOnlyFileSystem) · VirtualFile · VirtualDirectory
   package/   PackageManifest · PackageBuilder · verifyPackage           (ARCHIVORYTA_ENABLE_PACKAGE)
   format/    ArchiveFormat · ArchiveCompression · ArchiveFormatRegistry · detectFormat
   path/      ArchivePath (정규화 · 검증) · PathPolicy · globMatch
   stream/    InputStream · RandomAccessInput · OutputStream · File/Memory 구현
   integrity/ Crc32 · sha256Hex
   core/      Error/Result · ArchiveLimits · CancellationToken · ProgressCallback · VersionInfo
 ───────────────────────────────────────────────────────────────────────────────────────────────
 내부 (설치되지 않음)
   archive/Internal.hpp       ReaderState (색인 · 경로 맵) · EntryStreamState · Extractor
   format/Backend.hpp         FormatBackend 인터페이스 (index · openEntry · verifyEntryStructure) + Source (readAt 직렬화)
   format/zip/*               EOCD · ZIP64 · 중앙 디렉터리 · 로컬 헤더 · 쓰기
   format/tar/*               USTAR · pax · GNU 헤더, 순차 파서, 쓰기
   compression/               Compressoryta 어댑터 — 해제 InputStream · 압축 OutputStream (형식 ↔ 코덱 분리)
   security/                  SafeRoot — 추출 대상 루트 아래에서만 쓰기 (Windows · POSIX 구현)
 ───────────────────────────────────────────────────────────────────────────────────────────────
 의존 SDK (바이너리 패키지, 잠금 파일로 고정)
   Axiontela 0.3.0   Error 상호 변환 · UTF-8 · SHA-256 · SemVer · 파일 도우미
   Compressoryta 0.1.0  Deflate (raw) · gzip · Zstandard · LZ4 Frame · CRC32
   Serivexa 0.2.0    JSON (매니페스트 · CLI --json) — 선택
```

## 모듈 ↔ 요구 사항

| 모듈 (요구) | 위치 | 상태 |
|---|---|---|
| Core | `core/` | Implemented |
| Archive · Entry | `archive/ArchiveEntry.hpp` · `ArchiveOptions.hpp` | Implemented |
| Reader | `ArchiveReader` (임의 접근) · `ArchiveStreamReader` (순차) | Implemented / Partial (순차는 TAR 계열만) |
| Writer | `ArchiveWriter` · `EntryWriteStream` | Implemented |
| Format | `format/` — 레지스트리 · 감지 · ZIP · TAR 백엔드 | Implemented |
| Compression | `compression/` 어댑터 (Compressoryta) | Implemented |
| Streaming | `stream/` · EntryReadStream · EntryWriteStream · 진행률 · 취소 | Implemented |
| FileSystem | `vfs/ArchiveFileSystem` (읽기 전용) | Implemented |
| Metadata | `ArchiveEntryInfo` · `ArchiveMetadata` | Implemented |
| Security | `path/` · `ArchiveLimits` · `security/SafeRoot` | Implemented |
| Integrity | `integrity/` · `ArchiveReader::verify` | Implemented |
| Package | `package/` | Implemented |
| C API | `c_api/archivoryta.h` | Implemented |
| CLI | `src/cli` | Implemented |

## 핵심 설계 결정

1. **형식과 압축의 분리.** 형식 백엔드 (`FormatBackend`) 는 엔트리 색인 · 위치 · 구조 검증만 안다. 압축은
   `ArchiveCompression` → Compressoryta 어댑터가 `InputStream`/`OutputStream` 으로 감싼다. TAR.GZ 는 "TAR 백엔드 +
   외곽 gzip 스트림" 이고, ZIP Deflate 는 "엔트리 데이터 + raw deflate 스트림" 이다. 새 형식은 백엔드 하나, 새 코덱은
   어댑터 항목 하나로 더한다.
2. **임의 접근과 순차 접근을 구분한다.** `ArchiveFormatInfo::capabilities.randomAccess` — ZIP · 비압축 TAR 는 true,
   압축 TAR 는 false. 압축 TAR 에서 `openEntry` 는 처음부터 다시 해제한다 (정확하지만 느리다 — 문서화된 비용).
   비탐색 입력 (소켓 · 파이프) 은 `ArchiveStreamReader` 로만 읽는다.
3. **열 때 전체 색인 + 검증.** `ArchiveReader::open` 은 중앙 디렉터리 (ZIP) 또는 헤더 체인 (TAR) 을 끝까지 읽어
   경로 정규화 · 중복 · 충돌 · 겹침 · 범위 · 제한을 검사한다. 위험한 아카이브는 열기에서 거부된다 (`tolerateUnsafeNames` 예외).
4. **데이터 검증은 읽는 그 스트림에서.** `EntryReadStream` 이 선언 크기 초과 · 압축률 · 조기 EOF · CRC 를 바이트 단위로
   검사한다 (헤더를 믿지 않는다). 추출 · VFS · readEntry 는 모두 이 스트림을 쓴다.
5. **추출은 SafeRoot 를 통해서만.** 경로 문자열 결합이 아니라 디렉터리 핸들 체인으로 만든다 → 링크 바꿔치기 (TOCTOU)
   를 막는다. 파일은 임시 이름 → CRC 확인 → 덮어쓰기 정책에 따라 최종 이름으로.
6. **쓰기는 임시 파일 + 원자적 교체.** `<대상>.arct-tmp-<난수>` 에 쓰고 `finish` 에서 교체한다. 실패한 writer 는
   `Failed` 상태가 되어 더 이상 쓰지 않고, 소멸 · abort 시 임시 파일을 지운다.
7. **오류는 값이다.** `Result<T> = std::expected<T, Error>`. 공개 API 는 예외를 던지지 않는다 (`bad_alloc` 은 `OutOfMemory`).
8. **ABI 네임스페이스.** `archivoryta::inline abi_v0_1` + MSVC `#pragma detect_mismatch` — 0.x 에서 MINOR 가 바뀌면
   링크 단계에서 섞이지 않는다.

## 확장 지점

- 새 아카이브 형식: `src/format/<name>/` 에 `FormatBackend` 구현 + `FormatRegistry.cpp` 표 항목 (감지 함수 · 기능).
- 새 압축: `src/compression/CompressionAdapter.cpp` 의 코덱 표 (Compressoryta 가 지원하는 것만).
- 새 입력 소스 (네트워크 · 사용자 정의): `RandomAccessInput` 구현을 `ArchiveReader::open(std::shared_ptr<RandomAccessInput>)` 에,
  비탐색 스트림은 `InputStream` 을 `ArchiveStreamReader::open` 에. Nexoryta 같은 네트워크 SDK 는 이 인터페이스로 붙는다
  (Archivoryta 는 Nexoryta 에 의존하지 않는다).
- 에셋 시스템 (Thesoryta) · 샌드박스: `ReadOnlyFileSystem` 인터페이스로 붙는다 (Archivoryta 는 Thesoryta 에 의존하지 않는다).
