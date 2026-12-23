#pragma once
// 범용 스트림 인터페이스 — 파일 · 메모리 · 외부 (네트워크 · 사용자) 데이터를 같은 방식으로 다룬다. docs/Streaming.md
//
//   InputStream        순차 읽기. read 가 0 을 돌려주면 EOF. 부분 읽기 (요청보다 적게) 는 정상이다.
//   RandomAccessInput  위치 지정 읽기 (readAt) + 크기. ZIP · 탐색 가능한 TAR 의 임의 접근에 필요하다.
//   OutputStream       순차 쓰기. write 는 전부 쓰거나 오류다 (부분 쓰기를 호출자에게 넘기지 않는다).
//                      seekable() 이면 ZIP 쓰기가 로컬 헤더를 나중에 고친다 (아니면 Data Descriptor 를 쓴다).
//
// 탐색 가능한 스트림과 불가능한 스트림을 구분한다: 네트워크 스트림 (예: Nexoryta 소켓을 감싼 InputStream) 은
// RandomAccessInput 을 구현하지 않는다 — 그런 소스는 ArchiveStreamReader (TAR 계열) 로 읽는다.
//
// 스레드 안전: 스트림 객체 하나를 여러 스레드가 동시에 쓰지 않는다. 예외: RandomAccessInput 은
// concurrentReads() == true 일 때 readAt 을 여러 스레드가 동시에 불러도 된다 (FileInput · MemoryInput 은 true).
// 구현은 예외를 던지지 않는다 (던지면 Archivoryta 가 경계에서 잡아 IoError 로 바꾼다).

#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

#include <archivoryta/core/Error.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

class ARCHIVORYTA_API InputStream {
public:
    virtual ~InputStream() = default;
    // out 에 최대 out.size() 바이트를 읽는다. 0 = EOF (out 이 비어 있지 않을 때). 오류면 IoError 등.
    [[nodiscard]] virtual Result<usize> read(ByteSpan out) = 0;
    // 남은 바이트 수를 알면 돌려준다 (진행률 · 사전 검사용). 모르면 nullopt.
    [[nodiscard]] virtual std::optional<u64> remaining() const noexcept { return std::nullopt; }
};

class ARCHIVORYTA_API RandomAccessInput {
public:
    virtual ~RandomAccessInput() = default;
    [[nodiscard]] virtual u64 size() const noexcept = 0;
    // offset 부터 최대 out.size() 바이트. offset >= size 면 0. 부분 읽기 가능 (readExactAt 이 반복한다).
    [[nodiscard]] virtual Result<usize> readAt(u64 offset, ByteSpan out) = 0;
    // readAt 을 여러 스레드가 동시에 불러도 되는가. false 면 Archivoryta 가 호출을 직렬화한다.
    [[nodiscard]] virtual bool concurrentReads() const noexcept { return false; }
};

class ARCHIVORYTA_API OutputStream {
public:
    virtual ~OutputStream() = default;
    // data 전체를 쓴다. 일부만 쓰고 실패하면 오류 (쓴 위치는 정의되지 않는다).
    [[nodiscard]] virtual Status write(ConstByteSpan data) = 0;
    [[nodiscard]] virtual Status flush() { return {}; }
    // 지금까지 쓴 바이트 수 (= 다음 쓰기 위치)
    [[nodiscard]] virtual u64 position() const noexcept = 0;
    [[nodiscard]] virtual bool seekable() const noexcept { return false; }
    // seekable() 일 때만: offset 위치에 data 를 덮어쓴다 (현재 위치는 바뀌지 않는다). 아니면 UnsupportedFeature.
    [[nodiscard]] virtual Status writeAt(u64 offset, ConstByteSpan data) {
        (void)offset;
        (void)data;
        return makeError(ErrorCode::UnsupportedFeature, "stream is not seekable");
    }
};

// ---- 구현 ------------------------------------------------------------------------------

// 메모리 입력 (데이터를 빌린다 — 스트림보다 오래 살아야 한다). InputStream 과 RandomAccessInput 둘 다.
class ARCHIVORYTA_API MemoryInput final : public InputStream, public RandomAccessInput {
public:
    explicit MemoryInput(ConstByteSpan data) noexcept : data_(data) {}
    [[nodiscard]] Result<usize> read(ByteSpan out) override;
    [[nodiscard]] std::optional<u64> remaining() const noexcept override { return data_.size() - pos_; }
    [[nodiscard]] u64 size() const noexcept override { return data_.size(); }
    [[nodiscard]] Result<usize> readAt(u64 offset, ByteSpan out) override;
    [[nodiscard]] bool concurrentReads() const noexcept override { return true; }

private:
    ConstByteSpan data_;
    usize pos_ = 0;
};

// 메모리 입력 (데이터를 소유한다)
class ARCHIVORYTA_API OwnedMemoryInput final : public RandomAccessInput {
public:
    explicit OwnedMemoryInput(std::vector<std::byte> data) noexcept : data_(std::move(data)) {}
    [[nodiscard]] u64 size() const noexcept override { return data_.size(); }
    [[nodiscard]] Result<usize> readAt(u64 offset, ByteSpan out) override;
    [[nodiscard]] bool concurrentReads() const noexcept override { return true; }
    [[nodiscard]] ConstByteSpan data() const noexcept { return data_; }

private:
    std::vector<std::byte> data_;
};

// 메모리 출력 (내부 vector 에 쌓는다). seekable.
class ARCHIVORYTA_API MemoryOutput final : public OutputStream {
public:
    MemoryOutput() = default;
    // 최대 크기 (넘으면 LimitExceeded)
    explicit MemoryOutput(u64 maxSize) noexcept : maxSize_(maxSize) {}
    [[nodiscard]] Status write(ConstByteSpan data) override;
    [[nodiscard]] u64 position() const noexcept override { return data_.size(); }
    [[nodiscard]] bool seekable() const noexcept override { return true; }
    [[nodiscard]] Status writeAt(u64 offset, ConstByteSpan data) override;
    [[nodiscard]] const std::vector<std::byte>& data() const noexcept { return data_; }
    [[nodiscard]] std::vector<std::byte> take() noexcept { return std::move(data_); }

private:
    std::vector<std::byte> data_;
    u64 maxSize_ = kUnlimited;
};

// 파일 입력 — 순차 read 와 위치 지정 readAt (pread · OVERLAPPED ReadFile, 여러 스레드 동시 호출 가능).
// 열 때의 크기를 기억한다 (열린 뒤 파일이 바뀌면 readAt 이 짧게 읽고 호출자가 TruncatedArchive 로 처리한다).
class ARCHIVORYTA_API FileInput final : public InputStream, public RandomAccessInput {
public:
    [[nodiscard]] static Result<std::unique_ptr<FileInput>> open(const std::filesystem::path& path);
    ~FileInput() override;
    FileInput(const FileInput&) = delete;
    FileInput& operator=(const FileInput&) = delete;

    [[nodiscard]] Result<usize> read(ByteSpan out) override;
    [[nodiscard]] std::optional<u64> remaining() const noexcept override { return size_ - pos_; }
    [[nodiscard]] u64 size() const noexcept override { return size_; }
    [[nodiscard]] Result<usize> readAt(u64 offset, ByteSpan out) override;
    [[nodiscard]] bool concurrentReads() const noexcept override { return true; }

private:
    FileInput() = default;
    void* handle_ = nullptr; // HANDLE 또는 (intptr_t) fd
    u64 size_ = 0;
    u64 pos_ = 0;
    std::filesystem::path path_;
};

// 파일 출력 — seekable. 생성 방식: 새 파일만 (exclusive) 또는 덮어쓰기.
class ARCHIVORYTA_API FileOutput final : public OutputStream {
public:
    enum class Mode : u32 { CreateNew = 0, Truncate = 1 };
    [[nodiscard]] static Result<std::unique_ptr<FileOutput>> open(const std::filesystem::path& path,
                                                                  Mode mode = Mode::CreateNew);
    ~FileOutput() override;
    FileOutput(const FileOutput&) = delete;
    FileOutput& operator=(const FileOutput&) = delete;

    [[nodiscard]] Status write(ConstByteSpan data) override;
    [[nodiscard]] Status flush() override;
    [[nodiscard]] u64 position() const noexcept override { return pos_; }
    [[nodiscard]] bool seekable() const noexcept override { return true; }
    [[nodiscard]] Status writeAt(u64 offset, ConstByteSpan data) override;
    // 닫는다 (오류를 확인하려면 소멸 전에 부른다). 두 번째 호출은 아무것도 하지 않는다.
    [[nodiscard]] Status close();

private:
    FileOutput() = default;
    void* handle_ = nullptr;
    u64 pos_ = 0;
    std::filesystem::path path_;
};

// ---- 도우미 --------------------------------------------------------------------------------

// out 을 다 채울 때까지 읽는다. 그 전에 EOF 면 TruncatedArchive.
[[nodiscard]] ARCHIVORYTA_API Status readExact(InputStream& in, ByteSpan out);
[[nodiscard]] ARCHIVORYTA_API Status readExactAt(RandomAccessInput& in, u64 offset, ByteSpan out);
// in 을 EOF 까지 out 으로 복사한다. 복사한 바이트 수. buffer 가 비어 있으면 내부 64 KiB 버퍼.
[[nodiscard]] ARCHIVORYTA_API Result<u64> copyStream(InputStream& in, OutputStream& out, ByteSpan buffer = {});
// EOF 까지 메모리로 읽는다 (maxSize 초과면 LimitExceeded)
[[nodiscard]] ARCHIVORYTA_API Result<std::vector<std::byte>> readAll(InputStream& in, u64 maxSize);

} // namespace archivoryta
