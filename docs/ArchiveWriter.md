# ArchiveWriter

`#include <archivoryta/archive/ArchiveWriter.hpp>` — 상태: **Implemented**

## 만들기

```cpp
auto w = ArchiveWriter::create("out.zip", ArchiveFormat::Zip, options);   // 파일: <out.zip>.arct-tmp-<난수> 에 쓰고 finish 에서 교체
auto w = ArchiveWriter::create(outputStream, ArchiveFormat::TarZstd, options); // 사용자 OutputStream (메모리 · 네트워크)
```

대상 파일이 있으면 `WriterOptions::overwrite = false` (기본) 에서 `AlreadyExists`. 출력이 탐색 가능하면 (`seekable()`)
ZIP 로컬 헤더의 크기 · CRC 를 나중에 채우고, 아니면 Data Descriptor 를 쓴다.

## 추가

| 함수 | 설명 |
|---|---|
| `addFile(source, archivePath = 파일 이름, EntryOptions)` | 파일 하나 (스트리밍). 시각 · 권한은 원본에서 (deterministic 이면 고정) |
| `addDirectory(source, prefix = {}, recursive = true)` | 폴더 (정렬된 순서). 빈 폴더는 디렉터리 엔트리. 심볼릭 링크는 따라가지 않는다 (`storeSymlinks` 면 링크 엔트리) |
| `addDirectoryEntry(path)` | 빈 디렉터리 엔트리 |
| `addBuffer(path, ConstByteSpan)` | 메모리 |
| `addStream(path, InputStream&)` | 외부 스트림 (크기를 모르면 `EntryOptions::sizeHint` 를 주면 ZIP64 결정에 쓴다) |
| `addSymlink(path, target)` | 링크 엔트리 (TAR · ZIP Unix 모드). 대상 문자열은 비어 있지 않은 UTF-8 인지만 검사하고 그대로 기록한다 — 링크의 안전성은 추출 쪽 정책 (기본 거부) 이 맡는다 |
| `openEntry(path, EntryOptions)` | `EntryWriteStream` — `write` 여러 번 후 `close()` (닫지 않으면 writer 가 Failed) |
| `finish()` | 끝 레코드를 쓰고 원자적으로 교체 → `ArchiveWriteSummary` |
| `abort()` | 버린다 (임시 파일 삭제). 소멸자도 finish 전이면 abort |

모든 엔트리 경로는 [ArchivePath](Security.md) 로 정규화 · 검증된다 (이식 가능한 이름, `..` · 절대 경로 · 예약 이름 거부).
같은 경로 두 번 · 파일과 디렉터리 충돌은 `DuplicateEntry`. 형식 순서를 지키므로 엔트리는 한 번에 하나씩 쓴다 (병렬 쓰기 없음).

## 옵션

`WriterOptions`: `compression` (ZIP 엔트리: `None` · `Deflate`), `level`, `deterministic`, `fixedTimestamp`, `comment`,
`overwrite`, `maxEntrySize`, `storeSymlinks`, `progress`, `cancel`. `EntryOptions` 로 엔트리별 덮어쓴다.
TAR 계열의 압축은 형식이 정한다 (`TarGzip` → gzip, `level` 은 외곽 코덱 수준).

ZIP 엔트리에 Deflate · Store 가 아닌 압축 (Zstd 등) 을 고르면 `UnsupportedFeature` — 다른 도구와 호환되지 않는 ZIP 을
만들지 않는다 (0.1.0).

## 결정론적 출력 (`deterministic = true`)

| 항목 | 정규화 |
|---|---|
| 시각 | 모든 엔트리 `fixedTimestamp` (기본 1980-01-01T00:00:00Z) |
| 권한 | 파일 0644 · 실행 파일 0755 · 디렉터리 0755 |
| 소유자 | uid/gid 0, 이름 없음 |
| 순서 | `addDirectory` 는 경로 바이트 순 정렬. 직접 부른 add* 는 호출 순서 그대로 |
| ZIP 필드 | version made by · extra 필드 고정, 운영체제별 값 없음 |
| 압축 | 같은 Compressoryta 버전 · 같은 수준 → 같은 압축 바이트 |

같은 입력 + 같은 호출 순서 + 같은 Compressoryta 버전 → 같은 바이트 (통합 테스트 "결정론적 패키징"). 다른 Compressoryta
버전 사이의 바이트 동일성은 보장하지 않는다.

## 실패 처리

- add* 가 실패하면 writer 는 `Failed` 상태: 이후 add* · finish 는 `InvalidState`. 소멸 · abort 시 임시 파일 삭제, 대상은 건드리지 않는다.
- `finish` 의 교체: Windows `MoveFileExW(REPLACE_EXISTING | WRITE_THROUGH)`, POSIX `rename` (덮어쓰기 금지면 `link` + `unlink`).
- 취소 (`CancellationToken`) 는 `Cancelled` 로 실패한다 (위와 같은 정리).

## 기존 아카이브 수정

0.1.0 은 지원하지 않는다 (`ArchiveOpenMode` 는 Read · Create 만). 안전한 재작성 (새 아카이브에 복사 + 교체) 방식으로 0.2.0 [Planned].
