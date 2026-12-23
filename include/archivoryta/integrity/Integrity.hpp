#pragma once
// 무결성 도우미 — CRC-32 (Compressoryta) · SHA-256 (Axiontela). docs/Integrity.md
//
// ★ CRC-32 · SHA-256 은 우발적 손상 검출용이다. 악의적 변조를 막는 인증 · 서명이 아니다 (누구나 다시 계산할 수 있다).
//   서명 · 암호화는 0.6.0 Cryptoryta 연동 [Planned].
// 스레드 안전: 함수는 재진입 가능. Crc32 객체 하나는 한 스레드에서.

#include <memory>
#include <string>

#include <archivoryta/stream/Stream.hpp>

namespace archivoryta::inline ARCHIVORYTA_ABI_NAMESPACE {

// IEEE 802.3 CRC-32 (ZIP · gzip 과 같다)
[[nodiscard]] ARCHIVORYTA_API u32 crc32(ConstByteSpan data) noexcept;

class ARCHIVORYTA_API Crc32 {
public:
    Crc32() noexcept;
    Crc32(Crc32&&) noexcept;
    Crc32& operator=(Crc32&&) noexcept;
    ~Crc32();
    void update(ConstByteSpan data) noexcept;
    [[nodiscard]] u32 value() const noexcept;
    void reset() noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

// 스트림 전체의 SHA-256 (소문자 16 진). 읽은 바이트 수는 bytesRead 로
[[nodiscard]] ARCHIVORYTA_API Result<std::string> sha256Hex(InputStream& in, u64* bytesRead = nullptr);
[[nodiscard]] ARCHIVORYTA_API std::string sha256Hex(ConstByteSpan data);

} // namespace archivoryta
