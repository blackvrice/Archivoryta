# Installation

## 바이너리 패키지 배치

```
Archivoryta-0.1.0-windows-x64-msvc/
├── include/archivoryta/...             공개 헤더 (Archivoryta.hpp 하나로 전부) + core/Version.hpp (생성)
├── lib/
│   ├── Archivoryta.lib · Archivorytad.lib       Release · Debug (debug postfix d)
│   ├── Archivoryta.pdb · Archivorytad.pdb       (정적) 컴파일 PDB
│   └── cmake/Archivoryta/
│       ├── ArchivorytaConfig.cmake · ConfigVersion.cmake · Targets*.cmake
│       └── archivoryta.lock.json               의존 SDK 의 정확한 버전 · SHA-256
├── bin/archivoryta.exe                 CLI (Release)   (공유 패키지: Archivoryta.dll · Archivorytad.dll 도)
├── licenses/LICENSE · THIRD_PARTY_NOTICES.md
├── examples/                           독립 CMake 프로젝트 (find_package)
├── docs/
├── README.md · CHANGELOG.md · ROADMAP.md · VERSION
├── manifest.json                       이름 · 버전 · 플랫폼 · 컴파일러 · 의존 SDK · 라이브러리 SHA-256
└── checksums.sha256                    패키지의 모든 파일
```

CMake 설정은 `lib/cmake/Archivoryta` 에 둔다 (`find_package` 가 모든 플랫폼에서 찾는 표준 위치. 루트의 `cmake/` 는
Windows 에서만 검색된다).

## 의존 SDK

`ArchivorytaConfig.cmake` 는 `find_dependency` 로 다음을 **정확한 버전 (EXACT)** 으로 찾는다:

| SDK | 버전 | 컴포넌트 |
|---|---|---|
| Axiontela | 0.3.0 | Base · Text · Utility · IO |
| Compressoryta | 0.1.0 | — |
| Serivexa | 0.2.0 | Json (패키지 기능이 켜진 빌드만) |

정적 라이브러리 패키지는 의존 SDK 를 포함하지 않는다 (중복 · 충돌 방지 — 소비자가 같은 SDK 를 직접 쓸 수도 있다).
`CMAKE_PREFIX_PATH` 에 네 패키지를 모두 넣는다.

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH="C:/sdk/Archivoryta-0.1.0-windows-x64-msvc;C:/sdk/Axiontela-0.3.0-windows-x64-msvc;C:/sdk/Compressoryta-0.1.0-windows-x64-msvc;C:/sdk/Serivexa-0.2.0-windows-x64-msvc"
```

설정 변수: `Archivoryta_SHARED` · `Archivoryta_HAS_PACKAGE` · `Archivoryta_HAS_C_API` · `Archivoryta_*_VERSION`.

## 호환성

- C++ API: 같은 MAJOR.MINOR (0.1.x) · 같은 컴파일러 계열 · 같은 런타임 (/MD) 끼리만 링크한다 (`SameMinorVersion`,
  ABI 네임스페이스 `abi_v0_1`, MSVC `detect_mismatch`).
- 언어 · 컴파일러 경계를 넘을 때는 C ABI (`archivoryta/c_api/archivoryta.h`) 를 쓴다 — [C_API](C_API.md).

## 설치 검증

`tools/test_consumer.cmake` 는 패키지 폴더와 의존 SDK 패키지만으로 다음을 한다 (소비자 프로젝트 `packaging/consumer` 를 `WORK_DIR` (기본 `build/consumer`, 저장소 밖으로 지정 가능) 에 복사해 빌드한다 — `CMAKE_PREFIX_PATH` 는 패키지 폴더와 의존 SDK 패키지뿐이고 Archivoryta 소스 · 빌드 트리를 참조하지 않는다):
체크섬 확인 → 잠금 파일과 매니페스트의 의존 버전 대조 → `packaging/consumer` (C++ · C 소비자) Debug/Release 빌드 · 실행 →
`examples/` 빌드 · 실행 → 패키지의 CLI 로 만들기 · 검증 · 추출 왕복.
