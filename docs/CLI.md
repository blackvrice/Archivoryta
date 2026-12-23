# CLI — `archivoryta`

상태: **Implemented** (테스트: `cli_test` — Windows · Linux)

SDK 공개 API 만 쓰며 **같은 보안 정책**을 적용한다: 경로 검증 · `ArchiveLimits` 기본값 · 덮어쓰기 Reject · 링크 Reject.
Windows 에서는 `wmain` 으로 유니코드 인자를 받고 콘솔 출력을 UTF-8 로 한다.

## 명령

```
archivoryta create  <archive> <input>...    파일 · 폴더로 아카이브 만들기
archivoryta extract <archive> [output]      전체 추출 (기본: 현재 폴더)
archivoryta list    <archive>               엔트리 목록
archivoryta info    <archive>               메타데이터
archivoryta verify  <archive>               구조 · 크기 · CRC-32 (+ 패키지 매니페스트가 있으면 SHA-256)
archivoryta search  <archive> <pattern>     glob 검색 ("*.png", "**/*.png", "textures/**")
archivoryta version                         라이브러리 · 의존 SDK 버전
```

## 옵션

| 옵션 | 명령 | 설명 |
|---|---|---|
| `--format <zip\|tar\|tar.gz\|tar.zst\|tar.lz4>` | create | 형식 (기본: 출력 이름의 확장자, 모르면 zip). 읽기 쪽은 확장자를 쓰지 않는다 |
| `--compression <store\|deflate>` | create | ZIP 엔트리 압축 (기본 deflate) |
| `--level <n>` | create | 압축 수준 (형식의 코덱 범위) |
| `--deterministic` | create | 고정 시각 · 권한, 정렬된 순서 |
| `--force` | create | 기존 아카이브 파일 교체 |
| `-o, --output <dir>` | extract | 출력 폴더 |
| `--overwrite <reject\|skip\|replace\|rename>` | extract | 기존 파일 정책 (기본 reject) |
| `--skip-links` | extract | 링크 엔트리를 실패 대신 건너뛴다 |
| `--include <glob>` | extract | 맞는 엔트리만 (반복 가능) |
| `--max-size <bytes[K\|M\|G]>` | extract · verify | 최대 전체 추출 크기 |
| `--max-entries <n>` | 모두 | 최대 엔트리 수 |
| `--keep-last-duplicate` | 읽기 명령 | 중복 이름 허용 (마지막 것이 이긴다) |
| `--structure-only` | verify | 해제 없이 구조만 |
| `--long`, `-l` | list | 크기 · 방식 · 시각 |
| `--json` | 모두 | stdout 에 JSON (Serivexa) |
| `-q, --quiet` | 모두 | 진행 메시지 없음 |

## 종료 코드

| 코드 | 의미 |
|---|---|
| 0 | 성공 |
| 1 | 오류 (열기 · IO · 보안 거부 · 제한 초과 …) — stderr 에 `archivoryta: error: <Code>: <message> [<context>]` |
| 2 | 사용법 오류 |
| 3 | `verify` 가 문제를 찾음 (아카이브는 열렸지만 손상 · CRC · 패키지 해시 불일치) |

## 예

```
archivoryta create release.zip build/bin docs --deterministic --level 9
archivoryta create data.tar.zst assets --level 19
archivoryta list release.zip --long
archivoryta info data.tar.zst --json
archivoryta verify release.zip ; echo $?          # 0 또는 3
archivoryta search release.zip "**/*.dll"
archivoryta extract release.zip -o out --overwrite rename --max-size 4G
```

`cli_test` 가 확인하는 것: 모든 형식 create → list → info → verify → extract 왕복, `--json` 출력 파싱, 사용법 오류 (2),
CRC 손상 아카이브 verify (3) 와 extract (1, 손상 파일이 남지 않음), Zip Slip 아카이브 거부 (1, 밖에 쓰지 않음),
링크 엔트리 거부와 `--skip-links`, 중복 이름 거부와 `--keep-last-duplicate`, 기존 파일 Reject 기본값.
