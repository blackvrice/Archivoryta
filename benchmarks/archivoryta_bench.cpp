// Archivoryta 벤치마크 — 실측만 기록한다. docs/Performance.md
//
//   archivoryta_bench [--quick] [--work <dir>] [--out <results.md>] [--datasets a,b] [--formats x,y]
//
// 데이터 세트 (작업 폴더에 생성 — 결정론적 내용):
//   small1k     1,000 개 4 KiB 파일 (압축 가능 텍스트 · 일부 무작위)
//   small10k   10,000 개 4 KiB 파일
//   c100m      100 MiB 파일 1 개 — 압축 잘 됨
//   r100m      100 MiB 파일 1 개 — 무작위 (압축 안 됨)
//   c1g          1 GiB 파일 1 개 — 압축 잘 됨   (--quick 이면 생략)
//   r1g          1 GiB 파일 1 개 — 무작위       (--quick 이면 생략)
// 형식: zip-deflate · zip-store · tar · tar.gz · tar.zst · tar.lz4
// 측정 (시나리오마다 자식 프로세스 — 최대 메모리를 따로 잰다):
//   create (addDirectory → finish) · open (색인) · list (엔트리 순회) · search (glob) · extract-one (마지막 파일 → 메모리)
//   · extract-all (디스크) · stream (가장 큰 엔트리를 EntryReadStream 으로 끝까지 읽기, MiB/s) · peak memory (프로세스 최대 작업 집합 — 스트리밍 단계까지, 그리고 readEntry 포함)

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <archivoryta/Archivoryta.hpp>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using namespace archivoryta;
using Clock = std::chrono::steady_clock;

namespace {

double seconds(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double>(b - a).count();
}

u64 peakMemoryBytes() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)) {
        return pmc.PeakWorkingSetSize;
    }
    return 0;
#else
    rusage ru{};
    getrusage(RUSAGE_SELF, &ru);
#if defined(__APPLE__)
    return static_cast<u64>(ru.ru_maxrss);
#else
    return static_cast<u64>(ru.ru_maxrss) * 1024;
#endif
#endif
}

// ---- 데이터 세트 --------------------------------------------------------------------------

struct Dataset {
    std::string name;
    u64 fileCount;
    u64 fileSize;
    bool random;
    bool large;
};

const std::vector<Dataset> kDatasets = {
    {"small1k", 1000, 4096, false, false},   {"small10k", 10000, 4096, false, false},
    {"c100m", 1, 100 * kMiB, false, false},  {"r100m", 1, 100 * kMiB, true, false},
    {"c1g", 1, 1 * kGiB, false, true},       {"r1g", 1, 1 * kGiB, true, true},
};

void fillCompressible(std::vector<char>& buf, u64 offset) {
    static const char* words[] = {"archive ", "entry ", "deflate ", "zstandard ", "stream ", "header ",
                                  "directory ", "checksum ", "package ", "virtual "};
    std::mt19937 rng(static_cast<u32>(offset / buf.size() + 17));
    size_t i = 0;
    while (i < buf.size()) {
        const char* w = words[rng() % 10];
        for (; *w && i < buf.size(); ++w) {
            buf[i++] = *w;
        }
    }
}

void fillRandom(std::vector<char>& buf, std::mt19937_64& rng) {
    for (size_t i = 0; i + 8 <= buf.size(); i += 8) {
        const u64 v = rng();
        std::memcpy(buf.data() + i, &v, 8);
    }
}

bool datasetReady(const fs::path& work, const Dataset& d) {
    return fs::exists(work / "data" / (d.name + ".complete"));
}

fs::path ensureDataset(const fs::path& work, const Dataset& d) {
    const fs::path dir = work / "data" / d.name;
    if (datasetReady(work, d)) {
        return dir;
    }
    fs::remove_all(dir);
    fs::create_directories(dir);
    std::mt19937_64 rng(42);
    std::vector<char> buf(static_cast<size_t>(std::min<u64>(d.fileSize, 4 * kMiB)));
    for (u64 i = 0; i < d.fileCount; ++i) {
        fs::path p = d.fileCount > 1 ? dir / ("d" + std::to_string(i / 100)) / ("file" + std::to_string(i) + ".txt")
                                     : dir / "big.bin";
        fs::create_directories(p.parent_path());
        std::ofstream f(p, std::ios::binary);
        u64 left = d.fileSize;
        u64 offset = 0;
        while (left > 0) {
            // 작은 파일 세트: 10 개 중 1 개는 무작위 (압축 안 되는 파일 섞기)
            if (d.random || (d.fileCount > 1 && i % 10 == 0)) {
                fillRandom(buf, rng);
            } else {
                fillCompressible(buf, offset + i * 7919);
            }
            const size_t n = static_cast<size_t>(std::min<u64>(left, buf.size()));
            f.write(buf.data(), static_cast<std::streamsize>(n));
            left -= n;
            offset += n;
        }
    }
    // 완료 표시는 데이터 폴더 밖에 둔다 (아카이브에 들어가지 않게)
    std::ofstream(work / "data" / (d.name + ".complete")) << "ok";
    return dir;
}


// ---- 형식 ---------------------------------------------------------------------------------

struct FormatChoice {
    std::string name;
    ArchiveFormat format;
    ArchiveCompression compression;
    std::string extension;
};

const std::vector<FormatChoice> kFormats = {
    {"zip-deflate", ArchiveFormat::Zip, ArchiveCompression::Deflate, "zip"},
    {"zip-store", ArchiveFormat::Zip, ArchiveCompression::None, "zip"},
    {"tar", ArchiveFormat::Tar, ArchiveCompression::None, "tar"},
    {"tar.gz", ArchiveFormat::TarGzip, ArchiveCompression::None, "tar.gz"},
    {"tar.zst", ArchiveFormat::TarZstd, ArchiveCompression::None, "tar.zst"},
    {"tar.lz4", ArchiveFormat::TarLz4, ArchiveCompression::None, "tar.lz4"},
};

// ---- 자식: 시나리오 하나 -------------------------------------------------------------------

int runChild(const fs::path& work, const std::string& datasetName, const std::string& formatName_) {
    const auto d = std::ranges::find(kDatasets, datasetName, &Dataset::name);
    const auto f = std::ranges::find(kFormats, formatName_, &FormatChoice::name);
    if (d == kDatasets.end() || f == kFormats.end()) {
        return 2;
    }
    const fs::path src = work / "data" / d->name;
    const fs::path archive = work / ("bench-" + d->name + "-" + f->name + "." + f->extension);
    const fs::path out = work / ("out-" + d->name + "-" + f->name);
    fs::remove(archive);
    fs::remove_all(out);
    auto fail = [](const Error& e) {
        std::fprintf(stderr, "bench error: %s\n", e.describe().c_str());
        return 1;
    };

    WriterOptions wo;
    wo.compression = f->compression;
    wo.deterministic = true;
    auto t0 = Clock::now();
    {
        auto w = ArchiveWriter::create(archive, f->format, wo);
        if (!w) return fail(w.error());
        if (auto s = w->addDirectory(src, ""); !s) return fail(s.error());
        auto sum = w->finish();
        if (!sum) return fail(sum.error());
    }
    auto t1 = Clock::now();
    const double createS = seconds(t0, t1);
    const u64 archiveSize = fs::file_size(archive);
    const u64 inputBytes = d->fileCount * d->fileSize;

    ArchiveOptions ro;
    ro.limits = ArchiveLimits::unlimited();
    t0 = Clock::now();
    auto r = ArchiveReader::open(archive, ro);
    t1 = Clock::now();
    if (!r) return fail(r.error());
    const double openS = seconds(t0, t1);

    t0 = Clock::now();
    u64 listed = 0;
    u64 sizeSum = 0;
    for (const auto& e : r->entries()) {
        ++listed;
        sizeSum += e.uncompressedSize;
    }
    for (const auto* e : r->list("", true)) {
        sizeSum += e->compressedSize;
    }
    t1 = Clock::now();
    const double listS = seconds(t0, t1);

    t0 = Clock::now();
    const auto hits = r->search(d->fileCount > 1 ? "**/file*7.txt" : "*.bin");
    const auto* last = r->find(d->fileCount > 1 ? "d" + std::to_string((d->fileCount - 1) / 100) + "/file" +
                                                      std::to_string(d->fileCount - 1) + ".txt"
                                                : std::string("big.bin"));
    t1 = Clock::now();
    const double searchS = seconds(t0, t1);
    if (!last) {
        std::fprintf(stderr, "bench error: last entry not found\n");
        return 1;
    }

    // 스트리밍: 가장 큰 엔트리
    const ArchiveEntryInfo* biggest = nullptr;
    for (const auto& e : r->entries()) {
        if (e.isFile() && (!biggest || e.uncompressedSize > biggest->uncompressedSize)) {
            biggest = &e;
        }
    }
    t0 = Clock::now();
    u64 streamed = 0;
    {
        auto s = r->openEntry(*biggest);
        if (!s) return fail(s.error());
        std::vector<std::byte> buf(1 * kMiB);
        for (;;) {
            auto n = (*s)->read(buf);
            if (!n) return fail(n.error());
            if (*n == 0) break;
            streamed += *n;
        }
    }
    t1 = Clock::now();
    const double streamS = seconds(t0, t1);

    t0 = Clock::now();
    auto ex = r->extractAll(out);
    t1 = Clock::now();
    if (!ex) return fail(ex.error());
    const double extractS = seconds(t0, t1);

    // 여기까지 (생성 · 열기 · 목록 · 검색 · 스트림 · 전체 추출) 는 스트리밍 — 최대 메모리를 먼저 기록한다
    const u64 peak = peakMemoryBytes();

    // 엔트리 하나를 메모리로 (readEntry: 엔트리 크기만큼 할당) — 최대 메모리는 따로 기록
    double oneS = 0;
    if (last->uncompressedSize <= 128 * kMiB) {
        t0 = Clock::now();
        auto data = r->readEntry(last->path);
        t1 = Clock::now();
        if (!data) return fail(data.error());
        oneS = seconds(t0, t1);
    } else {
        oneS = -1; // 큰 엔트리는 stream 항목으로 잰다
    }

    const u64 peakAll = peakMemoryBytes();
    std::printf("RESULT dataset=%s format=%s entries=%llu input=%llu archive=%llu create=%.4f open=%.4f list=%.6f "
                "search=%.6f hits=%zu one=%.6f stream=%.4f streamed=%llu extract=%.4f peak=%llu peakall=%llu\n",
                d->name.c_str(), f->name.c_str(), static_cast<unsigned long long>(listed),
                static_cast<unsigned long long>(inputBytes), static_cast<unsigned long long>(archiveSize), createS,
                openS, listS, searchS, hits.size(), oneS, streamS, static_cast<unsigned long long>(streamed), extractS,
                static_cast<unsigned long long>(peak), static_cast<unsigned long long>(peakAll));
    (void)sizeSum;
    std::fflush(stdout);
    // reader 가 아카이브 파일을 열고 있으므로 먼저 닫는다 (Windows 는 열린 파일을 지울 수 없다). 정리 실패는 결과와 무관.
    r = makeError(ErrorCode::InvalidState, "closed");
    std::error_code ec;
    fs::remove(archive, ec);
    fs::remove_all(out, ec);
    return 0;
}

// ---- 부모: 환경 기록 · 자식 실행 · 표 --------------------------------------------------------

std::string cpuName() {
#if defined(_WIN32)
    char buf[256]{};
    DWORD size = sizeof buf;
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", "ProcessorNameString",
                     RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS) {
        return buf;
    }
    return "unknown";
#else
    std::ifstream f("/proc/cpuinfo");
    std::string line;
    while (std::getline(f, line)) {
        if (line.rfind("model name", 0) == 0) {
            return line.substr(line.find(':') + 2);
        }
    }
    return "unknown";
#endif
}

std::string osName() {
#if defined(_WIN32)
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW v{};
    v.dwOSVersionInfoSize = sizeof v;
    if (auto fn = reinterpret_cast<RtlGetVersionFn>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))) {
        fn(&v);
    }
    return "Windows " + std::to_string(v.dwMajorVersion) + "." + std::to_string(v.dwMinorVersion) + " build " +
           std::to_string(v.dwBuildNumber);
#else
    utsname u{};
    uname(&u);
    return std::string(u.sysname) + " " + u.release + " " + u.machine;
#endif
}

u64 totalMemory() {
#if defined(_WIN32)
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    GlobalMemoryStatusEx(&m);
    return m.ullTotalPhys;
#else
    return static_cast<u64>(sysconf(_SC_PHYS_PAGES)) * static_cast<u64>(sysconf(_SC_PAGE_SIZE));
#endif
}

std::string compilerName() {
#if defined(_MSC_VER) && !defined(__clang__)
    return "MSVC " + std::to_string(_MSC_FULL_VER);
#elif defined(__clang__)
    return std::string("Clang ") + __clang_version__;
#elif defined(__GNUC__)
    return std::string("GCC ") + __VERSION__;
#else
    return "unknown";
#endif
}

std::map<std::string, std::string> parseResult(const std::string& line) {
    std::map<std::string, std::string> m;
    std::istringstream in(line.substr(7));
    std::string kv;
    while (in >> kv) {
        const auto eq = kv.find('=');
        if (eq != std::string::npos) {
            m[kv.substr(0, eq)] = kv.substr(eq + 1);
        }
    }
    return m;
}

std::string fmtSec(double s) {
    char b[32];
    if (s < 0) return "—";
    if (s < 0.001) std::snprintf(b, sizeof b, "%.1f µs", s * 1e6);
    else if (s < 1.0) std::snprintf(b, sizeof b, "%.1f ms", s * 1e3);
    else std::snprintf(b, sizeof b, "%.2f s", s);
    return b;
}

std::string fmtRate(double bytes, double s) {
    char b[32];
    if (s <= 0) return "—";
    std::snprintf(b, sizeof b, "%.0f MiB/s", bytes / static_cast<double>(kMiB) / s);
    return b;
}

std::string fmtMiB(double bytes) {
    char b[32];
    std::snprintf(b, sizeof b, "%.1f MiB", bytes / static_cast<double>(kMiB));
    return b;
}

std::vector<std::string> splitList(const std::string& s) {
    std::vector<std::string> out;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ',')) {
        if (!item.empty()) out.push_back(item);
    }
    return out;
}

} // namespace

int benchMain(int argc, char** argv) {
    fs::path work = fs::temp_directory_path() / "archivoryta-bench";
    fs::path outFile;
    bool quick = false;
    std::vector<std::string> onlyDatasets;
    std::vector<std::string> onlyFormats;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--child" && i + 3 < argc) {
            return runChild(fs::path(argv[i + 1]), argv[i + 2], argv[i + 3]);
        }
        if (a == "--quick") quick = true;
        else if (a == "--work" && i + 1 < argc) work = argv[++i];
        else if (a == "--out" && i + 1 < argc) outFile = argv[++i];
        else if (a == "--datasets" && i + 1 < argc) onlyDatasets = splitList(argv[++i]);
        else if (a == "--formats" && i + 1 < argc) onlyFormats = splitList(argv[++i]);
        else {
            std::fprintf(stderr, "usage: %s [--quick] [--work dir] [--out file.md] [--datasets a,b] [--formats x,y]\n",
                         argv[0]);
            return 2;
        }
    }
    fs::create_directories(work);
    const auto v = versionInfo();
    std::ostringstream md;
    md << "## Environment\n\n";
    md << "- Archivoryta " << v.version << " (" << v.gitCommit << "), Compressoryta " << v.compressorytaVersion
       << ", Axiontela " << v.axiontelaVersion << "\n";
    md << "- CPU: " << cpuName() << " (" << std::thread::hardware_concurrency() << " logical)\n";
    md << "- RAM: " << totalMemory() / kGiB << " GiB\n";
    md << "- OS: " << osName() << "\n";
    md << "- Compiler: " << compilerName() << "\n";
#if defined(NDEBUG)
    md << "- Build: Release (optimized)\n";
#else
    md << "- Build: Debug (NOT representative)\n";
#endif
    md << "- Work directory: " << work.string() << " (datasets read once before measuring)\n";
    md << "- Single-threaded (0.1.0 has no parallel pipeline). Default compression levels. Deterministic writer.\n\n";
    md << "## Results\n\n";
    md << "| dataset | format | entries | input | archive | ratio | create | open | list | search | extract one | "
          "stream (largest) | extract all | peak memory (streaming) | peak memory (+ readEntry) |\n";
    md << "|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|\n";
    std::fputs(md.str().c_str(), stdout);
    std::fflush(stdout);

    for (const auto& d : kDatasets) {
        if (quick && d.large) continue;
        if (!onlyDatasets.empty() && std::ranges::find(onlyDatasets, d.name) == onlyDatasets.end()) continue;
        if (!datasetReady(work, d)) {
            std::fprintf(stderr, "generating dataset %s ...\n", d.name.c_str());
            ensureDataset(work, d);
        }
        // 데우기: 모든 형식이 같은 캐시 상태에서 시작하게 데이터를 한 번 읽는다
        // (첫 시나리오만 백신 검사 · 콜드 캐시 비용을 떠안지 않게)
        {
            std::vector<char> sink(1 << 20);
            for (const auto& it : fs::recursive_directory_iterator(work / "data" / d.name)) {
                if (it.is_regular_file()) {
                    std::ifstream in(it.path(), std::ios::binary);
                    while (in.read(sink.data(), static_cast<std::streamsize>(sink.size())) || in.gcount() > 0) {
                    }
                }
            }
        }
        for (const auto& f : kFormats) {
            if (!onlyFormats.empty() && std::ranges::find(onlyFormats, f.name) == onlyFormats.end()) continue;
            const fs::path log = work / "child.log";
            std::string cmd = "\"\"" + fs::absolute(argv[0]).string() + "\" --child \"" + work.string() + "\" " +
                              d.name + " " + f.name + " > \"" + log.string() + "\"\"";
#if !defined(_WIN32)
            cmd = cmd.substr(1, cmd.size() - 2);
#endif
            const int rc = std::system(cmd.c_str());
            std::ifstream in(log);
            std::string line;
            std::string result;
            while (std::getline(in, line)) {
                if (line.rfind("RESULT ", 0) == 0) result = line;
            }
            if (rc != 0 || result.empty()) {
                std::fprintf(stderr, "scenario %s/%s failed (exit %d)\n", d.name.c_str(), f.name.c_str(), rc);
                continue;
            }
            auto m = parseResult(result);
            const double input = std::stod(m["input"]);
            const double archive = std::stod(m["archive"]);
            std::ostringstream row;
            char ratio[16];
            std::snprintf(ratio, sizeof ratio, "%.2f", input / std::max(archive, 1.0));
            row << "| " << d.name << " | " << f.name << " | " << m["entries"] << " | " << fmtMiB(input) << " | "
                << fmtMiB(archive) << " | " << ratio << " | " << fmtSec(std::stod(m["create"])) << " ("
                << fmtRate(input, std::stod(m["create"])) << ") | " << fmtSec(std::stod(m["open"])) << " | "
                << fmtSec(std::stod(m["list"])) << " | " << fmtSec(std::stod(m["search"])) << " | "
                << fmtSec(std::stod(m["one"])) << " | " << fmtRate(std::stod(m["streamed"]), std::stod(m["stream"]))
                << " | " << fmtSec(std::stod(m["extract"])) << " (" << fmtRate(input, std::stod(m["extract"]))
                << ") | " << fmtMiB(std::stod(m["peak"])) << " | " << fmtMiB(std::stod(m["peakall"])) << " |\n";
            md << row.str();
            std::fputs(row.str().c_str(), stdout);
            std::fflush(stdout);
        }
    }
    if (!outFile.empty()) {
        std::ofstream(outFile) << md.str();
    }
    return 0;
}

int main(int argc, char** argv) {
    // 벤치마크 도구는 std::filesystem 등의 예외를 쓴다 — 조용한 abort 대신 원인을 남긴다
    try {
        return benchMain(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "bench exception: %s\n", e.what());
        return 4;
    }
}
