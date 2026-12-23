#include <doctest/doctest.h>

#include "support/TestSupport.hpp"

using namespace archivoryta;
using namespace testsupport;

TEST_CASE("CRC-32 (IEEE 802.3)") {
    CHECK(crc32(bytes("123456789")) == 0xCBF43926u);
    CHECK(crc32({}) == 0u);
    Crc32 c;
    c.update(bytes("1234"));
    c.update(bytes("56789"));
    CHECK(c.value() == 0xCBF43926u);
    c.reset();
    CHECK(c.value() == 0u);
}

TEST_CASE("SHA-256") {
    CHECK(sha256Hex(bytes("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256Hex(ConstByteSpan{}) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    const Bytes big = compressibleBytes(1'000'000);
    MemoryInput in(big);
    u64 n = 0;
    auto h = sha256Hex(in, &n);
    REQUIRE(h);
    CHECK(n == big.size());
    CHECK(*h == sha256Hex(big));
}

TEST_CASE("Error 변환 · 이름") {
    Error e{ErrorCode::ChecksumMismatch, "bad", "x.txt", 0};
    CHECK(errorCodeName(ErrorCode::ChecksumMismatch) == "ChecksumMismatch");
    CHECK(e.describe().find("x.txt") != std::string::npos);
    const auto ax = e.toAxiontelaError();
    CHECK_FALSE(ax.message.empty());
    const auto v = versionInfo();
    CHECK(v.version == ARCHIVORYTA_VERSION_STRING);
    CHECK_FALSE(v.compressorytaVersion.empty());
    CHECK_FALSE(v.axiontelaVersion.empty());
}
