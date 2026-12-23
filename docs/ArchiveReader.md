# ArchiveReader

`#include <archivoryta/archive/ArchiveReader.hpp>` — 상태: **Implemented**

## 열기

| 함수 | 소스 | 소유권 |
|---|---|---|
| `ArchiveReader::open(path, options)` | 파일 (`FileInput`, 위치 지정 읽기) | reader 가 파일 핸들을 가진다 |
| `ArchiveReader::openMemory(ConstByteSpan, options)` | 빌린 메모리 | **호출자가 reader (와 그 스트림) 보다 오래 유지** |
| `ArchiveReader::openMemory(std::vector<std::byte>, options)` | 소유 메모리 | reader 가 가진다. `maxMemoryUsage` 적용 |
| `ArchiveReader::open(std::shared_ptr<RandomAccessInput>, options)` | 사용자 소스 (네트워크 · 메모리 매핑 …) | 공유 |
| `reader.openNested(path, options)` | 아카이브 안의 아카이브 (메모리로 읽어 연다) | `maxNestingDepth` · `maxMemoryUsage` |

비탐색 스트림 (소켓 · 파이프 · stdin) 은 [Streaming](Streaming.md) 의 `ArchiveStreamReader`.

`open` 은 색인 전체를 만들고 검증한다: 형식 감지 → 중앙 디렉터리/헤더 체인 → 경로 정규화 ([Security](Security.md)) →
중복 (`DuplicatePolicy`) · 파일/디렉터리 충돌 · 겹침 · 오프셋 범위 · 제한. 실패하면 `Result` 의 `Error`
(`UnsupportedFormat` · `CorruptedArchive` · `TruncatedArchive` · `UnsafePath` · `DuplicateEntry` · `LimitExceeded` …).

## 탐색

```cpp
reader->format();            // ArchiveFormat
reader->randomAccess();      // ZIP · TAR: true, TAR.GZ/ZST/LZ4: false
reader->metadata();          // ArchiveMetadata: 엔트리 · 파일 · 디렉터리 수, 크기 합, 주석, zip64, prefixBytes
reader->entries();           // const std::vector<ArchiveEntryInfo>& — 아카이브 순서
reader->find("a/b.txt");     // const ArchiveEntryInfo* (없으면 nullptr). 입력도 정규화한다 ("a\\b.txt", "./a/b.txt")
reader->exists("a/b.txt");   // 파일 · 디렉터리 (명시적 · 암시적)
reader->isDirectory("a");
reader->list("assets", /*recursive*/ false);   // 바로 아래 (디렉터리 엔트리가 없어도 하위 경로로 생긴 폴더 포함)
reader->search("**/*.png");  // globMatch: * ? [abc] ** (대소문자 구분)
```

조회는 색인 (해시 맵) 으로 O(1) — 데이터를 읽지 않는다. 크기 값 (`uncompressedSize` · `compressedSize`) 은 헤더 값이며,
데이터를 읽을 때 실제 바이트로 다시 검증한다.

## 데이터 읽기

| 함수 | 결과 | 메모리 |
|---|---|---|
| `openEntry(path or entry)` | `std::unique_ptr<EntryReadStream>` — `InputStream` | 버퍼 하나 (조각 읽기) |
| `readEntry(path)` | `std::vector<std::byte>` | 엔트리 전체 (`maxMemoryUsage` 이하만) |
| `readEntryInto(path, ByteSpan)` | 쓴 바이트 수 | 호출자 버퍼 (작으면 `BufferTooSmall`) |
| `extractEntry(path, destination, ExtractOptions)` | `ExtractSummary` | 스트리밍 |
| `extractAll(destination, ExtractOptions)` | `ExtractSummary` | 스트리밍 |

`EntryReadStream` 은 읽는 동안 검사한다: 선언 크기를 넘는 데이터 (`CorruptedArchive`) · 엔트리 크기 · 압축률 제한
(`LimitExceeded`) · 조기 EOF (`TruncatedArchive`) · EOF 에서 CRC32 (`ChecksumMismatch`). 링크 · 디렉터리 · 지원하지 않는
엔트리는 `openEntry` 에서 거부된다.

압축 TAR 는 순차 형식이다: `openEntry` 는 외곽 스트림을 처음부터 해제해 그 엔트리까지 건너뛴다 (엔트리 N 개를 하나씩
열면 O(N²) 해제). 많은 엔트리를 읽을 때는 `extractAll` · `verify` (한 번에 훑는다) 또는 `ArchiveStreamReader` 를 쓴다.

## 추출 (`ExtractOptions`)

| 필드 | 기본 | 설명 |
|---|---|---|
| `overwrite` | `Reject` | `Reject` (AlreadyExists) · `Skip` · `Replace` (원자적) · `Rename` ("name (1).ext") |
| `links` | `Reject` | 링크 엔트리: `Reject` (UnsafePath) · `Skip`. 링크를 만드는 정책은 0.1.0 에 없다 |
| `restorePermissions` | false | POSIX 실행 비트 등 (setuid/setgid/sticky 는 항상 제거, Windows 무시) |
| `restoreModifiedTime` | true | 파일 · 디렉터리 (디렉터리는 마지막에) |
| `rejectCaseCollisions` | true | `A.txt` · `a.txt` 가 함께 있으면 추출 전에 실패 |
| `createDestination` | true | 대상 폴더가 없으면 만든다 |
| `verifyChecksums` | true | CRC 불일치 파일은 최종 경로에 남지 않는다 |
| `includePatterns` | 비어 있음 (전부) | globMatch 패턴 |
| `progress` · `cancel` | | [Streaming](Streaming.md) |

추출 순서: 사전 검사 (선택된 엔트리 전체 — 충돌 · 링크 · 제한) → 디렉터리 → 파일 (임시 이름 → 검증 → 정책에 따라 커밋) →
디렉터리 시각. 실패하면 그때까지 쓴 완성 파일은 남고, 쓰던 임시 파일은 지운다.

## 검증 (`verify`)

`VerifyReport verify(VerifyOptions)` — 모든 엔트리의 구조 (ZIP 로컬 헤더 ↔ 중앙 디렉터리 · Data Descriptor) 와
`checkData` 이면 데이터 (해제 · 크기 · CRC) 를 확인한다. 손상은 `report.issues` 에 엔트리별로 모은다 (첫 문제에서 멈추지 않음).
`Result` 자체의 오류는 IO 오류 · 취소뿐이다. 압축 TAR 는 한 번의 순차 해제로 전체를 검증한다.

CRC32 · TAR 헤더 체크섬은 **우발적 손상** 검출이다. 의도적 변조를 막지 못한다 ([Integrity](Integrity.md)).

## 수명 · 스레드

- 이동 가능, 복사 불가. `openEntry` 스트림은 reader 상태를 공유하므로 reader 보다 오래 살아도 된다 (빌린 메모리 소스 제외).
- 열린 뒤 const 함수는 여러 스레드에서 동시에 불러도 된다 ([ThreadSafety](ThreadSafety.md)).
