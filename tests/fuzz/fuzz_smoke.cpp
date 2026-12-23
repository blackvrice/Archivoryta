// 결정론적 퍼즈 스모크 — 모든 컴파일러에서 ctest 로 돈다 (libFuzzer 가 없어도).
// 시드 아카이브 (모든 형식) 에 비트 반전 · 바이트 덮어쓰기 · 자르기 · 끼워 넣기 · 숫자 필드 극값을 적용해 파서에 넣는다.
//   fuzz_smoke [iterations]   (기본 3000 — 시드 × 변형)
#include <cstdio>
#include <cstdlib>
#include <random>

#include "fuzz_targets.hpp"
#include "support/TestSupport.hpp"

using namespace archivoryta;
using namespace testsupport;

int main(int argc, char** argv) {
    const long iterations = argc > 1 ? std::strtol(argv[1], nullptr, 10) : 3000;
    std::vector<Bytes> seeds;
    const std::vector<std::pair<std::string, Bytes>> files = {
        {"dir/", {}}, {"dir/a.txt", compressibleBytes(5000)}, {"b.bin", randomBytes(700)}, {"empty", {}},
        {std::string(130, 'n') + "/long.txt", bytes("long")}};
    for (auto fmt : {ArchiveFormat::Zip, ArchiveFormat::Tar, ArchiveFormat::TarGzip, ArchiveFormat::TarZstd,
                     ArchiveFormat::TarLz4}) {
        seeds.push_back(makeArchive(fmt, files));
    }
    auto dd = storedEntry("dd.txt", bytes("descriptor"));
    dd.dataDescriptor = true;
    seeds.push_back(buildZip({dd, storedEntry("x", bytes("y"))}, "comment"));
    seeds.push_back(buildTar({{"l", {}, '2', "target"}, {"././@LongLink", bytes(std::string(200, 'z')), 'L'},
                              {"short", bytes("s")}}));

    std::mt19937_64 rng(20261221);
    long runs = 0;
    for (long i = 0; i < iterations; ++i) {
        const Bytes& seed = seeds[static_cast<size_t>(i) % seeds.size()];
        Bytes m = seed;
        const int mutations = 1 + static_cast<int>(rng() % 8);
        for (int k = 0; k < mutations && !m.empty(); ++k) {
            const size_t pos = static_cast<size_t>(rng() % m.size());
            switch (rng() % 6) {
            case 0: m[pos] ^= static_cast<std::byte>(1u << (rng() % 8)); break;
            case 1: m[pos] = static_cast<std::byte>(rng() & 0xFF); break;
            case 2: m.resize(pos); break;
            case 3: m.insert(m.begin() + static_cast<std::ptrdiff_t>(pos), static_cast<std::byte>(rng() & 0xFF)); break;
            case 4: // 32 비트 필드 극값
                for (size_t b = 0; b < 4 && pos + b < m.size(); ++b) {
                    m[pos + b] = (rng() & 1) ? std::byte{0xFF} : std::byte{0x00};
                }
                break;
            default: // 다른 위치 복사 (구조 반복)
                if (m.size() > 64) {
                    const size_t src = static_cast<size_t>(rng() % (m.size() - 32));
                    for (size_t b = 0; b < 32 && pos + b < m.size(); ++b) {
                        m[pos + b] = m[src + b];
                    }
                }
                break;
            }
        }
        const auto* p = reinterpret_cast<const unsigned char*>(m.data());
        fuzzing::fuzzZip(p, m.size());
        fuzzing::fuzzTar(p, m.size());
        ++runs;
    }
    // 시드 자체 · 빈 입력
    fuzzing::fuzzZip(nullptr, 0);
    fuzzing::fuzzTar(nullptr, 0);
    std::printf("fuzz smoke: %ld mutated inputs, no crash\n", runs);
    return 0;
}
