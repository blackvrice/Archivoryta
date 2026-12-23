#pragma once
// 패키지 매니페스트 — 표준 아카이브 (ZIP · TAR 계열) 안의 선택적 JSON 문서 (".archivoryta/package.json").
// docs/PackageFormat.md
//
//   auto manifest = archivoryta::PackageManifest{.id = "com.example.tool", .name = "Tool", .version = "1.2.0"};
//   auto writer = archivoryta::ArchiveWriter::create("tool.zip", archivoryta::ArchiveFormat::Zip);
//   archivoryta::PackageBuilder builder(*writer, manifest);
//   builder.addFile("bin/tool.exe", "build/tool.exe");   // 크기 · SHA-256 을 계산해 entries 에 기록
//   auto summary = builder.finish();                    // 매니페스트를 마지막 엔트리로 쓰고 writer.finish()
//
//   auto reader = archivoryta::ArchiveReader::open("tool.zip");
//   auto m = archivoryta::readPackageManifest(*reader);       // Result<PackageManifest>
//   auto report = archivoryta::verifyPackage(*reader, *m);    // 목록 · 크기 · SHA-256 검증
//
// Archivoryta 는 패키지 관리자가 아니다: 의존성 다운로드 · 버전 해석 · 설치 정책은 상위 시스템의 몫이다.
// dependencies 는 기록 · 조회만 한다. SHA-256 은 우발적 손상 검출용 — 서명 · 인증이 아니다 (0.6.0 Cryptoryta [Planned]).
// 이 헤더는 ARCHIVORYTA_ENABLE_PACKAGE (Serivexa JSON) 빌드에만 있다 (ARCHIVORYTA_HAS_PACKAGE == 1).

#include <optional>
#include <string>
#include <vector>

#include <archivoryta/archive/ArchiveReader.hpp>
#include <archivoryta/archive/ArchiveWriter.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

inline constexpr std::string_view kPackageManifestPath = ".archivoryta/package.json";
inline constexpr u32 kPackageManifestFormat = 1;

struct PackageDependency {
    std::string id;
    std::string versionRange; // 상위 시스템이 해석한다 (예: "^0.2", ">=1.0.0 <2.0.0") — Archivoryta 는 문법만 기록
    bool optional = false;
};

struct PackageFileEntry {
    std::string path;   // 정규형 엔트리 경로
    u64 size = 0;
    std::string sha256; // 소문자 16 진 64 글자
};

struct PackageManifest {
    u32 format = kPackageManifestFormat;
    std::string id;          // 필수: [a-z0-9._-]+ (점으로 구분한 역 도메인 권장)
    std::string name;        // 필수
    std::string version;     // 필수: SemVer 2.0 (Axiontela parseSemVer 로 검사)
    std::string description;
    std::string author;
    std::string license;
    std::string platform;     // "windows" "linux" "macos" "any" ...
    std::string architecture; // "x64" "arm64" "any" ...
    std::vector<PackageDependency> dependencies;
    std::vector<PackageFileEntry> files;
    // 생성 정보 (결정론적 패키지는 createdUtc 를 비우거나 고정값으로)
    std::string createdUtc;   // ISO-8601 "2026-12-21T00:00:00Z"
    std::string generator;    // "Archivoryta 0.1.0"

    // 필수 필드 · 형식 검사 (id 문자, SemVer, 파일 경로 정규형, sha256 형식, 중복 파일)
    [[nodiscard]] ARCHIVORYTA_API Status validate() const;
    [[nodiscard]] ARCHIVORYTA_API Result<std::string> toJson() const; // 키 순서 고정 · 들여쓰기 2
    [[nodiscard]] ARCHIVORYTA_API static Result<PackageManifest> fromJson(std::string_view json,
                                                                          u64 maxSize = 64 * kMiB);
};

// 아카이브의 매니페스트 엔트리를 읽는다. 없으면 NotFound
[[nodiscard]] ARCHIVORYTA_API Result<PackageManifest> readPackageManifest(const ArchiveReader& reader);

struct PackageVerifyReport {
    u64 filesChecked = 0;
    std::vector<VerifyIssue> issues;      // 없는 파일 · 크기 · 해시 불일치
    std::vector<std::string> unlisted;    // 매니페스트에 없는 아카이브 파일 (매니페스트 자신 제외) — 정보
    [[nodiscard]] bool ok() const noexcept { return issues.empty(); }
};

// 매니페스트의 files 를 아카이브와 대조한다 (모든 파일을 읽어 SHA-256 계산)
[[nodiscard]] ARCHIVORYTA_API Result<PackageVerifyReport> verifyPackage(const ArchiveReader& reader,
                                                                        const PackageManifest& manifest,
                                                                        const VerifyOptions& options = {});

// 파일을 넣으면서 매니페스트 files 를 채우고, finish 에서 매니페스트 엔트리를 쓴다
class ARCHIVORYTA_API PackageBuilder {
public:
    PackageBuilder(ArchiveWriter& writer, PackageManifest manifest) noexcept;
    [[nodiscard]] Status addFile(std::string_view archivePath, const std::filesystem::path& source,
                                 const EntryOptions& options = {});
    [[nodiscard]] Status addBuffer(std::string_view archivePath, ConstByteSpan data, const EntryOptions& options = {});
    // 폴더 전체 (정렬된 순서). 빈 폴더는 디렉터리 엔트리로 (매니페스트 files 에는 파일만)
    [[nodiscard]] Status addDirectory(const std::filesystem::path& sourceDirectory, std::string_view archivePrefix = {});
    [[nodiscard]] const PackageManifest& manifest() const noexcept { return manifest_; }
    // 매니페스트 검증 → 엔트리로 쓴다 → writer.finish()
    [[nodiscard]] Result<ArchiveWriteSummary> finish();

private:
    ArchiveWriter* writer_;
    PackageManifest manifest_;
};

} // namespace archivoryta
