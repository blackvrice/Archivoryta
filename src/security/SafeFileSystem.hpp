#pragma once
// 안전한 추출 대상 파일 시스템 — 모든 쓰기는 대상 루트 아래에서만, 실제 파일 시스템 작업 시점에 검증한다. docs/Security.md
//
// - 경로 구성 요소를 하나씩 연다: 이미 있는 구성 요소가 심볼릭 링크 · 정션 · 재분석 지점이면 UnsafePath.
//   POSIX: openat(O_NOFOLLOW | O_DIRECTORY) 체인 + 디렉터리 fd 기준 생성 (경로 문자열을 다시 해석하지 않는다).
//   Windows: 각 디렉터리를 FILE_FLAG_OPEN_REPARSE_POINT 로 열어 재분석 지점이 아님을 확인하고, 세션 동안
//            FILE_SHARE_DELETE 없이 핸들을 쥐고 있어 다른 프로세스가 그 디렉터리를 바꿔치기 (이름 변경 · 삭제) 하지 못한다.
//            파일은 CREATE_NEW + FILE_FLAG_OPEN_REPARSE_POINT 로 만들고 최종 경로가 루트 아래인지 다시 확인한다.
// - 파일은 같은 폴더의 임시 이름으로 만들고 검증 (CRC) 이 끝난 뒤 최종 이름으로 바꾼다 (덮어쓰기 정책 적용).
//   실패 · 취소 시 임시 파일은 지워진다 — 손상된 데이터가 최종 경로에 남지 않는다.
// - 루트 자체는 호출자가 고른 경로이므로 링크여도 따라간다.

#include <filesystem>
#include <memory>
#include <string>

#include <archivoryta/stream/Stream.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE::detail {

class SafeTempFile final : public OutputStream {
public:
    struct Impl;
    explicit SafeTempFile(std::unique_ptr<Impl> impl) noexcept;
    ~SafeTempFile() override; // commit 되지 않았으면 지운다
    [[nodiscard]] Status write(ConstByteSpan data) override;
    [[nodiscard]] u64 position() const noexcept override;
    [[nodiscard]] Status setModifiedTime(i64 unixSeconds);
    [[nodiscard]] Status setPermissions(u32 mode);
    void discard() noexcept;
    [[nodiscard]] Impl& impl() noexcept { return *impl_; }

private:
    std::unique_ptr<Impl> impl_;
};

enum class NodeKind { None, File, Directory, Other };

class SafeRoot {
public:
    struct Impl;
    [[nodiscard]] static Result<std::unique_ptr<SafeRoot>> open(const std::filesystem::path& root, bool create);
    ~SafeRoot();

    // relDir ("" = 루트, 정규형) 까지 디렉터리를 만든다 (없는 것만). 새로 만든 개수
    [[nodiscard]] Result<u64> ensureDirectory(std::string_view relDir);
    // relPath 에 무엇이 있나 (링크를 따라가지 않는다 — 링크는 Other)
    [[nodiscard]] Result<NodeKind> lookup(std::string_view relPath);
    // relDir 안에 임시 파일 (relDir 은 ensureDirectory 로 만든 뒤)
    [[nodiscard]] Result<std::unique_ptr<SafeTempFile>> createTemp(std::string_view relDir);
    // 임시 파일을 relPath 로. replace=false 면 이미 있을 때 AlreadyExists
    [[nodiscard]] Status commit(SafeTempFile& file, std::string_view relPath, bool replace);
    [[nodiscard]] Status setDirectoryModifiedTime(std::string_view relDir, i64 unixSeconds);
    [[nodiscard]] const std::filesystem::path& rootPath() const noexcept;

private:
    explicit SafeRoot(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

// "name.ext" → "name (n).ext" (점으로 시작하는 이름 · 확장자 없는 이름 처리)
[[nodiscard]] std::string numberedName(std::string_view fileName, u64 n);
[[nodiscard]] std::string randomTempName();

} // namespace archivoryta::detail
