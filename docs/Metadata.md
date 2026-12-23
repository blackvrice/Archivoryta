# Metadata

상태: **Implemented**

## 엔트리 (`ArchiveEntryInfo`)

| 필드 | ZIP | TAR |
|---|---|---|
| `path` (정규형) · `rawPath` (원본 → UTF-8) | 이름 (UTF-8 플래그 또는 CP437) | pax `path` > GNU `L` > prefix + name |
| `type` | 끝 `/` · 외부 속성 (Unix 모드) → File · Directory · Symlink | typeflag → File · Directory · Symlink · Hardlink · Other |
| `uncompressedSize` · `compressedSize` | 중앙 디렉터리 (ZIP64 extra 우선) | size (pax · base-256) — 같은 값 |
| `compression` · `formatMethod` | 0 Store · 8 Deflate (그 밖은 `supported = false`) | None (외곽 압축은 아카이브 단위) |
| `crc32` | ✔ | — (데이터 체크섬 없음) |
| `modifiedTime` (Unix 초, UTC) | Info-ZIP extended timestamp (0x5455) 우선, 없으면 DOS 시각 | mtime (pax 소수 초는 버림) |
| `permissions` | 외부 속성 상위 16 비트 (Unix 에서 만든 경우) | mode |
| `linkTarget` | Symlink 데이터 | linkname / pax linkpath |
| `uid` · `gid` · `userName` · `groupName` | — | ✔ |
| `comment` | 엔트리 주석 | — |
| `encrypted` · `hasDataDescriptor` · `utf8Flag` · `zip64` | ✔ | — |

**DOS 시각은 UTC 로 해석한다.** DOS 시각에는 시간대가 없고, 도구마다 지역 시각으로 쓴다. Archivoryta 는 결정론을 위해
UTC 로 읽고 쓴다 (쓸 때는 extended timestamp 도 함께 써서 정확한 Unix 시각을 보존한다). 지역 시각으로 쓴 ZIP 은
시간대 차이만큼 다르게 보일 수 있다.

## 아카이브 (`ArchiveMetadata`)

`format` · `archiveSize` · `entryCount` · `fileCount` · `directoryCount` · `linkCount` · `totalUncompressedSize` ·
`totalCompressedSize` · `compressionRatio()` · `comment` (ZIP) · `zip64` · `prefixBytes` (ZIP 앞 데이터).

## 쓰기

`EntryOptions`: `modifiedTime` · `permissions` · `comment` · `compression` · `level` · `sizeHint`.
`WriterOptions`: `comment` (ZIP 아카이브), `deterministic` (시각 · 권한 · 소유자 정규화 — [ArchiveWriter](ArchiveWriter.md)).
TAR 쓰기는 USTAR 필드 + 필요하면 pax (`path` · `linkpath`) 만 쓴다. uid/gid 는 0, uname/gname 은 비운다 (0.1.0).

## 제한

모든 메타데이터 (ZIP 중앙 디렉터리 · 주석 · extra 필드, TAR pax · GNU 확장 헤더) 는 `ArchiveLimits::maxMetadataSize`
(기본 64 MiB) 를 개별 · 합계로 넘을 수 없다.

## Planned (0.2.0)

NTFS 타임스탬프 extra (0x000a) · Unix UID/GID extra (0x7875) 읽기, pax 소수 초 · 큰 uid/gid · uname 쓰기, 확장 속성 ·
ACL (기록 · 조회만), 유니코드 경로 NFC/NFD 정규화 옵션.
