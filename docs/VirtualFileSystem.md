# Virtual File System

`#include <archivoryta/vfs/ArchiveFileSystem.hpp>` — 상태: **Implemented** (읽기 전용, 단일 아카이브)

아카이브 안의 파일을 디스크에 풀지 않고 읽는다. 범용 운영체제 파일 시스템 기능 (쓰기 · 권한 · 감시) 은 만들지 않는다.

```cpp
auto fs = ArchiveFileSystem::mount("game-data.zip");        // 또는 mount(ArchiveReader)
const ReadOnlyFileSystem& vfs = **fs;                        // 다른 SDK 에는 이 인터페이스만 넘긴다

vfs.exists("textures/player.png");
auto st = vfs.stat("textures");                              // VirtualEntry: path · name · isDirectory · size · modifiedTime · entry
auto bytes = vfs.readFile("config/game.json");               // Result<std::vector<std::byte>> (maxMemoryUsage 이하)
auto stream = vfs.openStream("audio/theme.ogg");             // Result<std::unique_ptr<InputStream>> — 조각 읽기, EOF 에서 CRC
auto items = vfs.enumerate("levels", /*recursive*/ false);   // 이름 순
auto file = (*fs)->openFile("audio/theme.ogg");              // VirtualFile (InputStream + size() + entry())
auto dir = (*fs)->openDirectory("levels");                   // VirtualDirectory (entries)
```

## 동작

| 항목 | 규칙 |
|---|---|
| 경로 | `ArchivePath` 정규형. 입력의 `\\` · `./` · 중복 `/` 는 정규화, `..` 는 `InvalidArgument` (VFS 밖으로 나갈 수 없다) |
| 루트 | `""` (또는 `"/"`) |
| 암시적 디렉터리 | 디렉터리 엔트리 없이 `a/b/c.txt` 만 있어도 `a` · `a/b` 가 디렉터리로 보인다 (`implicitDirectory = true`) |
| 대소문자 | 구분한다 (아카이브 그대로) |
| 링크 엔트리 | 목록 · stat 에는 보이지만 `readFile` · `openStream` 은 거부 (링크를 따라가지 않는다) |
| 중복 이름 | 아카이브를 연 `DuplicatePolicy` 를 따른다 (기본: 열기 실패) |
| 데이터 검증 | ArchiveReader 와 같다 — 크기 · 압축률 · CRC |
| 압축 TAR | 동작하지만 파일마다 처음부터 해제한다 (순차 형식). 많은 파일을 읽는 용도면 ZIP · 비압축 TAR 를 권장 |

## 스레드

마운트 뒤 트리는 불변이고 모든 멤버 함수는 여러 스레드에서 동시에 불러도 된다 (통합 테스트 "동시 읽기" — 8 스레드 ×
파일 · 메모리 소스 × ZIP · TAR.ZST). 반환된 스트림 하나는 한 스레드에서 쓴다.

## 확장 (Planned)

| 기능 | 버전 |
|---|---|
| 여러 아카이브 마운트 · 우선순위 · 오버레이 (패치 · DLC) | 0.4.0 |
| 비동기 IO | 0.4.0 |
| 메모리 매핑 · 엔트리 캐시 | 0.5.0 |
| 네트워크 · 부분 읽기 마운트 (Range 기반 `RandomAccessInput`) | 0.6.0 |

`ReadOnlyFileSystem` 은 이 확장을 위한 경계다: 오버레이는 여러 `ReadOnlyFileSystem` 을 합성하는 구현이 되고,
Thesoryta (에셋) · Sandbox 는 이 인터페이스에만 의존한다. 메모리 · 네트워크 소스는 지금도
`ArchiveReader::open(std::shared_ptr<RandomAccessInput>)` → `ArchiveFileSystem::mount(ArchiveReader)` 로 마운트할 수 있다.
