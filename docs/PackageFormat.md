# Package Format

`#include <archivoryta/package/PackageManifest.hpp>` (`ARCHIVORYTA_ENABLE_PACKAGE`) — 상태: **Implemented**

독자 바이너리 형식을 만들지 않는다. 패키지는 **표준 아카이브 (ZIP · TAR 계열) + 선택적 매니페스트 엔트리**
`.archivoryta/package.json` 이다. 어떤 ZIP/TAR 도구로도 열 수 있다.

Archivoryta 는 패키지 관리자가 아니다: 의존성 다운로드 · 버전 해석 · 설치 정책은 상위 시스템이 맡는다.
`dependencies` 는 기록 · 조회만 한다.

## 매니페스트 (format 1)

```json
{
  "format": 1,
  "id": "com.example.tool",
  "name": "Example Tool",
  "version": "1.2.0",
  "description": "…",
  "author": "…",
  "license": "MIT",
  "platform": "windows",
  "architecture": "x64",
  "dependencies": [ { "id": "com.example.runtime", "versionRange": "^2.0", "optional": false } ],
  "files": [ { "path": "bin/tool.exe", "size": 123456, "sha256": "9f86d081…" } ],
  "createdUtc": "2026-12-21T00:00:00Z",
  "generator": "Archivoryta 0.1.0"
}
```

| 필드 | 규칙 (`PackageManifest::validate`) |
|---|---|
| `format` | 1. 더 큰 값은 `UnsupportedFeature` (읽는 쪽이 모르는 의미를 추측하지 않는다) |
| `id` | 필수, `[a-z0-9._-]+` |
| `name` | 필수 |
| `version` | 필수, SemVer 2.0 (Axiontela `parseSemVer`) |
| `files[].path` | 정규형 아카이브 경로, 중복 없음 |
| `files[].sha256` | 소문자 16 진 64 글자 |
| 문자열 | 유효한 UTF-8 |
| 모르는 키 | 무시 (앞으로의 확장과 호환) |

JSON 은 Serivexa 로 쓰고 읽는다. 키 순서는 고정, 들여쓰기 2 — 같은 매니페스트는 같은 바이트 (결정론적 패키지).
매니페스트 크기는 `ArchiveLimits::maxMetadataSize` 이하만 읽는다.

## API

```cpp
PackageManifest m{.id = "com.example.tool", .name = "Tool", .version = "1.2.0"};
auto w = ArchiveWriter::create("tool.zip", ArchiveFormat::Zip, WriterOptions{.deterministic = true});
PackageBuilder b(*w, m);
b.addFile("bin/tool.exe", "build/tool.exe");   // 쓰는 바이트 그대로 SHA-256 · 크기를 계산해 files 에 기록
b.addDirectory("build/data", "data");
auto summary = b.finish();                      // files 정렬 → 검증 → 매니페스트 엔트리 → writer.finish()

auto r = ArchiveReader::open("tool.zip");
auto manifest = readPackageManifest(*r);        // 없으면 NotFound
auto report = verifyPackage(*r, *manifest);     // 모든 파일 해제 → 크기 · SHA-256 대조
// report->issues: 없는 파일 · 크기 · 해시 불일치 / report->unlisted: 매니페스트에 없는 파일 (정보)
```

CLI: `archivoryta verify pkg.zip` 은 매니페스트가 있으면 패키지 검증도 한다.

## 보안 메모

SHA-256 목록은 **우발적 손상 · 누락 검출**이다. 매니페스트 자신이 같은 아카이브 안에 있으므로, 아카이브를 바꿀 수 있는 공격자는
매니페스트도 바꿀 수 있다 — 서명 없이는 출처를 인증하지 못한다. 서명 · 신뢰 체인은 0.6.0 (Cryptoryta) [Planned].

## 로드맵

증분 · 차분 · 패치 · 분할 패키지, 플랫폼 조건, 서명 자리 — 0.3.0 [Planned]. 매니페스트 `format` 을 올리는 변경은 그때 한다.
