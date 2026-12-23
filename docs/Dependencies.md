# Dependencies

## 의존 그래프 (순환 없음)

```
Archivoryta 0.1.0
├── Axiontela 0.3.0      (필수)  Base · Text · Utility · IO
├── Compressoryta 0.1.0  (필수)  — 자체 의존 없음 (lz4 · zstd · zlib · xxHash 내장)
└── Serivexa 0.2.0       (선택: ARCHIVORYTA_ENABLE_PACKAGE)  Json
    └── Axiontela 0.3.0  (같은 버전 — 잠금 파일이 일치를 보장)
```

Thesoryta · Nexoryta 는 의존하지 않는다 (방향이 반대: 그들이 Archivoryta 의 `ReadOnlyFileSystem` · `RandomAccessInput` /
`InputStream` 인터페이스를 쓸 수 있다). Cryptoryta 는 0.6.0 에서 선택 의존으로 검토한다.

## 무엇을 어디에 쓰는가 (중복 구현하지 않는다)

| 필요 | 사용 | Archivoryta 가 직접 하지 않는 것 |
|---|---|---|
| 오류 상호 변환 | `axiontela::Error` ↔ `archivoryta::Error` (`toAxiontelaError`, `toAxiontelaCode`) | |
| UTF-8 검증 · 변환 | Axiontela Text | 자체 UTF-8 디코더 |
| SHA-256 (패키지 해시) | Axiontela Utility `Sha256` | 해시 알고리즘 구현 |
| SemVer (매니페스트) | Axiontela Utility `parseSemVer` | |
| Deflate · gzip · Zstandard · LZ4 Frame | Compressoryta 스트리밍 API | 압축 알고리즘 |
| CRC32 | Compressoryta | CRC 테이블 · SIMD |
| JSON | Serivexa Json | JSON 파서 |

Archivoryta 가 직접 가진 것: 아카이브 형식 (ZIP · TAR 헤더 · 구조), 경로 정규화 · 검증, 안전한 추출 파일 시스템 (SafeRoot),
엔트리 스트림의 크기 · 압축률 · CRC 검사, 파일 스트림 (`FileInput` — 위치 지정 동시 읽기, `FileOutput`).
(Axiontela IO 의 파일 API 는 위치 지정 동시 읽기 · 핸들 기준 생성을 제공하지 않아 이 둘은 Archivoryta 에 있다.)

Compressoryta 가 지원하지 않는 것 (bzip2 · xz/LZMA · Brotli) 은 Archivoryta 도 지원하지 않는다 —
`UnsupportedFeature` (ZIP method 12 · 14 · 95 등) / `UnsupportedFormat` (TAR.BZ2 · TAR.XZ).

## 잠금 파일 (`archivoryta.lock.json`)

```json
{ "format": 1, "sdks": { "Axiontela": { "version": "0.3.0", "configDir": "lib/cmake/Axiontela",
    "components": ["Base","Text","Utility","IO"],
    "packages": { "windows-x64-msvc": { "url": "file:///.../Axiontela-0.3.0-windows-x64-msvc.zip", "sha256": "fcfab6db..." } } }, ... } }
```

- PACKAGE 모드 (기본): 잠금 파일의 URL 에서 받아 SHA-256 을 확인하고 `%LOCALAPPDATA%/axiontela/cache/<SDK>/<ver>/<platform>/`
  (Linux: `$XDG_CACHE_HOME/axiontela` 또는 `~/.cache/axiontela`) 에 푼다. 해시가 다르면 설정이 실패한다.
  "최신" 을 자동으로 받지 않는다 — 버전을 바꾸려면 잠금 파일을 고친다.
- 0.1.0 잠금 파일의 URL 은 로컬 SDK 빌드 산출물 (`file:///E:/source/<SDK>/out/packages/...`) 을 가리킨다.
  공개 배포 시 릴리스 URL 로 바꿔야 한다 — **0.1.0 릴리스 차단 요소** (CHANGELOG).
- 잠금 파일에 있는 플랫폼: Axiontela · Serivexa 는 `windows-x64-msvc` 만, Compressoryta 는 `windows-x64-msvc` · `linux-x64-gnu`.
  나머지 플랫폼은 SOURCE 모드 (형제 체크아웃) 로 빌드한다 (Linux 검증은 이 방식).
- 설치된 패키지에도 잠금 파일이 들어 있다 (`lib/cmake/Archivoryta/archivoryta.lock.json`) — 소비자가 정확히 같은 의존 패키지를 고를 수 있다.

## 바이너리 호환성 확인 (0.1.0, Windows x64)

- 세 의존 패키지 모두 MSVC 19.4x · /MD · C++23 · Debug postfix `d` — Archivoryta 와 같다.
- Serivexa 0.2.0 의 Axiontela 의존 버전 = 0.3.0 (Serivexa 잠금 파일) = Archivoryta 잠금 파일 → 한 프로세스에 Axiontela 는 하나.
- 외부 소비자 빌드 (`tools/test_consumer.cmake`) 가 네 패키지만으로 링크 · 실행됨을 확인했다 ([PlatformSupport](PlatformSupport.md)).
