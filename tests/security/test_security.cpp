// 악성 · 손상 아카이브 방어 테스트. docs/Security.md
#include <doctest/doctest.h>

#include <algorithm>

#include "support/TestSupport.hpp"

#if defined(_WIN32)
#include <cstdlib>
#endif

using namespace archivoryta;
using namespace testsupport;

namespace {

bool directoryIsEmpty(const fs::path& p) {
    return !fs::exists(p) || fs::is_empty(p);
}

// 대상 폴더 밖에 아무것도 생기지 않았는지 — tmp 아래 파일 이름 목록
std::vector<std::string> listAll(const fs::path& root) {
    std::vector<std::string> out;
    for (auto& e : fs::recursive_directory_iterator(root)) {
        out.push_back(fs::relative(e.path(), root).generic_string());
    }
    std::ranges::sort(out);
    return out;
}

Bytes zipOfZeros(u64 size) {
    MemoryOutput out;
    auto w = ArchiveWriter::create(out, ArchiveFormat::Zip);
    REQUIRE(w);
    Bytes zeros(static_cast<size_t>(size), std::byte{0});
    EntryOptions eo;
    eo.level = 9;
    REQUIRE(w->addBuffer("zeros.bin", zeros, eo));
    REQUIRE(w->finish());
    return out.take();
}

} // namespace

TEST_CASE("Zip Slip — '..' · 절대 경로 · 드라이브 경로 엔트리는 열 때 거부") {
    for (const char* name : {"../evil.txt", "a/../../evil.txt", "/etc/evil", "C:\\evil.txt", "..\\evil.txt",
                             "\\\\server\\share\\x"}) {
        INFO(name);
        auto zip = buildZip({storedEntry(name, bytes("pwned"))});
        auto r = ArchiveReader::openMemory(zip);
        REQUIRE_FALSE(r);
        CHECK(codeOf(r) == ErrorCode::UnsafePath);
        auto tar = buildTar({{name, bytes("pwned")}});
        auto t = ArchiveReader::openMemory(tar);
        REQUIRE_FALSE(t);
        CHECK(codeOf(t) == ErrorCode::UnsafePath);
    }
}

TEST_CASE("Zip Slip — tolerateUnsafeNames 로 열어도 추출 · 읽기는 거부되고 밖에 쓰지 않는다") {
    TempDir tmp;
    auto zip = buildZip({storedEntry("ok.txt", bytes("ok")), storedEntry("../../evil.txt", bytes("pwned"))});
    ArchiveOptions o;
    o.tolerateUnsafeNames = true;
    auto r = ArchiveReader::openMemory(zip, o);
    REQUIRE(r);
    REQUIRE(r->entries().size() == 2);
    CHECK(r->entries()[1].path.empty());
    CHECK(r->entries()[1].rawPath == "../../evil.txt");
    CHECK(codeOf(r->openEntry(r->entries()[1])) == ErrorCode::UnsafePath);
    auto s = r->extractAll(tmp / "a/b/out");
    REQUIRE_FALSE(s);
    CHECK(codeOf(s) == ErrorCode::UnsafePath);
    CHECK_FALSE(fs::exists(tmp / "evil.txt"));
    CHECK_FALSE(fs::exists(tmp / "a/evil.txt"));
    auto rep = r->verify();
    REQUIRE(rep);
    CHECK_FALSE(rep->ok());
}

TEST_CASE("Windows 예약 이름 · 이식할 수 없는 이름 · 잘못된 UTF-8 엔트리") {
    for (const char* name : {"aux.txt", "dir/CON", "x:y", "trailing."}) {
        INFO(name);
        auto r = ArchiveReader::openMemory(buildZip({storedEntry(name, bytes("x"))}));
        REQUIRE_FALSE(r);
        CHECK(codeOf(r) == ErrorCode::UnsafePath);
    }
    auto bad = storedEntry("bad\xFF\xFE.txt", bytes("x")); // UTF-8 플래그가 있는데 UTF-8 이 아님
    auto r = ArchiveReader::openMemory(buildZip({bad}));
    REQUIRE_FALSE(r);
    CHECK(codeOf(r) == ErrorCode::EncodingError);
}

TEST_CASE("링크 엔트리 — 기본 거부, Skip 이면 건너뛰고 링크를 만들지 않는다") {
    TempDir tmp;
    RawTarEntry link{"escape", {}, '2', "../../../../etc"};
    RawTarEntry through{"escape/passwd", bytes("pwned")}; // 링크를 통해 쓰려는 시도
    auto tar = buildTar({link, through});
    auto r = ArchiveReader::openMemory(tar);
    // 'escape' 가 링크이자 디렉터리 부모 — 구조 충돌로 열기 실패하거나, 추출에서 거부돼야 한다
    if (r) {
        auto s = r->extractAll(tmp / "out");
        REQUIRE_FALSE(s);
        CHECK((s.error().code == ErrorCode::UnsafePath || s.error().code == ErrorCode::DuplicateEntry));
    } else {
        CHECK(codeOf(r) == ErrorCode::DuplicateEntry);
    }

    auto onlyLink = ArchiveReader::openMemory(buildTar({{"l", {}, '2', "/etc/passwd"}, {"f.txt", bytes("f")}}));
    REQUIRE(onlyLink);
    auto s1 = onlyLink->extractAll(tmp / "o1");
    REQUIRE_FALSE(s1);
    CHECK(codeOf(s1) == ErrorCode::UnsafePath);
    ExtractOptions skip;
    skip.links = LinkPolicy::Skip;
    auto s2 = onlyLink->extractAll(tmp / "o2", skip);
    REQUIRE(s2);
    CHECK(s2->entriesSkipped == 1);
    CHECK(s2->filesWritten == 1);
    CHECK_FALSE(fs::exists(fs::symlink_status(tmp / "o2/l")));

    // ZIP 심볼릭 링크 (UNIX 모드 0120777 · 데이터 = 대상)
    auto zl = storedEntry("zlink", bytes("../../outside"));
    zl.externalAttributes = 0120777u << 16;
    auto zr = ArchiveReader::openMemory(buildZip({zl}));
    REQUIRE(zr);
    CHECK(zr->find("zlink")->type == EntryType::Symlink);
    CHECK(zr->find("zlink")->linkTarget == "../../outside");
    CHECK(codeOf(zr->extractAll(tmp / "o3")) == ErrorCode::UnsafePath);
}

TEST_CASE("대상 폴더 안의 기존 심볼릭 링크 · 정션을 통한 이탈을 막는다") {
    TempDir tmp;
    fs::create_directories(tmp / "outside");
    fs::create_directories(tmp / "dest");
    std::error_code ec;
    fs::create_directory_symlink(tmp / "outside", tmp / "dest/link", ec);
#if defined(_WIN32)
    if (ec) {
        // 심볼릭 링크 권한이 없으면 정션 (관리자 권한 불필요)
        const std::string cmd = "cmd /c mklink /J \"" + (tmp / "dest/link").string() + "\" \"" +
                                (tmp / "outside").string() + "\" >NUL 2>&1";
        ec = std::system(cmd.c_str()) == 0 ? std::error_code{} : std::make_error_code(std::errc::not_supported);
    }
#endif
    if (ec) {
        MESSAGE("심볼릭 링크 · 정션을 만들 수 없어 건너뜀");
        return;
    }
    auto zip = makeArchive(ArchiveFormat::Zip, {{"link/payload.txt", bytes("pwned")}});
    auto r = ArchiveReader::openMemory(zip);
    REQUIRE(r);
    auto s = r->extractAll(tmp / "dest");
    REQUIRE_FALSE(s);
    CHECK(codeOf(s) == ErrorCode::UnsafePath);
    CHECK(directoryIsEmpty(tmp / "outside"));

    // 대상 파일 자리에 링크가 있어도 그 링크를 따라 쓰지 않는다
    writeFile(tmp / "outside/target.txt", "original");
    fs::create_symlink(tmp / "outside/target.txt", tmp / "dest/file.txt", ec);
    if (!ec) {
        auto zip2 = makeArchive(ArchiveFormat::Zip, {{"file.txt", bytes("pwned")}});
        ExtractOptions replace;
        replace.overwrite = OverwritePolicy::Replace;
        auto s2 = ArchiveReader::openMemory(zip2)->extractAll(tmp / "dest", replace);
        REQUIRE_FALSE(s2);
        CHECK(str(loadFile(tmp / "outside/target.txt")) == "original");
    }
}

TEST_CASE("Zip bomb — 압축률 · 엔트리 크기 · 전체 크기 제한") {
    const Bytes zip = zipOfZeros(32 * kMiB); // DEFLATE 로 수십 KiB
    REQUIRE(zip.size() < 200 * kKiB);
    ArchiveOptions o;
    o.limits.maxCompressionRatio = 100.0;
    auto r = ArchiveReader::openMemory(zip, o);
    REQUIRE(r);
    auto d = r->readEntry("zeros.bin");
    REQUIRE_FALSE(d);
    CHECK(codeOf(d) == ErrorCode::LimitExceeded);
    auto rep = r->verify();
    REQUIRE(rep);
    REQUIRE_FALSE(rep->ok());
    CHECK(rep->issues[0].code == ErrorCode::LimitExceeded);

    ArchiveOptions small;
    small.limits.maxTotalSize = 1 * kMiB;
    TempDir tmp;
    auto r2 = ArchiveReader::openMemory(zip, small);
    REQUIRE(r2);
    auto s = r2->extractAll(tmp / "out");
    REQUIRE_FALSE(s);
    CHECK(codeOf(s) == ErrorCode::LimitExceeded);
    CHECK(listAll(tmp.path()).size() <= 1); // out 폴더만 (임시 파일 없음)

    ArchiveOptions entrySize;
    entrySize.limits.maxEntrySize = 1 * kMiB;
    auto r3 = ArchiveReader::openMemory(zip, entrySize);
    if (r3) {
        CHECK(codeOf(r3->readEntry("zeros.bin")) == ErrorCode::LimitExceeded);
    } else {
        CHECK(codeOf(r3) == ErrorCode::LimitExceeded);
    }
}

TEST_CASE("Zip bomb — 헤더가 크기를 속이면 선언 크기를 넘는 순간 멈춘다") {
    const Bytes zip = zipOfZeros(8 * kMiB);
    auto r = ArchiveReader::openMemory(zip);
    REQUIRE(r);
    const auto* e = r->find("zeros.bin");
    REQUIRE(e);
    // 중앙 디렉터리의 원본 크기를 16 으로 바꾼다
    Bytes patched = zip;
    // 중앙 디렉터리 시그니처를 찾아 uncompressed size (offset +24) 를 고친다
    for (size_t i = 0; i + 4 < patched.size(); ++i) {
        if (patched[i] == std::byte{0x50} && patched[i + 1] == std::byte{0x4b} && patched[i + 2] == std::byte{0x01} &&
            patched[i + 3] == std::byte{0x02}) {
            patched[i + 24] = std::byte{16};
            patched[i + 25] = patched[i + 26] = patched[i + 27] = std::byte{0};
            break;
        }
    }
    auto r2 = ArchiveReader::openMemory(patched);
    if (r2) {
        auto d = r2->readEntry("zeros.bin");
        REQUIRE_FALSE(d);
        CHECK(codeOf(d) == ErrorCode::CorruptedArchive);
    } else {
        CHECK(codeOf(r2) == ErrorCode::CorruptedArchive);
    }
}

TEST_CASE("Decompression bomb — TAR.GZ 외곽 압축률 제한") {
    MemoryOutput out;
    auto w = ArchiveWriter::create(out, ArchiveFormat::TarGzip);
    REQUIRE(w);
    REQUIRE(w->addBuffer("zeros.bin", Bytes(24 * kMiB, std::byte{0})));
    REQUIRE(w->finish());
    ArchiveOptions o;
    o.limits.maxCompressionRatio = 50.0;
    auto r = ArchiveReader::openMemory(out.data(), o);
    REQUIRE_FALSE(r);
    CHECK(codeOf(r) == ErrorCode::LimitExceeded);
    ArchiveOptions total;
    total.limits.maxTotalSize = 4 * kMiB;
    auto r2 = ArchiveReader::openMemory(out.data(), total);
    REQUIRE_FALSE(r2);
    CHECK(codeOf(r2) == ErrorCode::LimitExceeded);
    MemoryInput in(out.data());
    auto sr = ArchiveStreamReader::open(in, o);
    if (sr) {
        Result<const ArchiveEntryInfo*> e = sr->next();
        bool failed = !e;
        if (e && *e) {
            failed = !readAll(sr->entryData(), 64 * kMiB);
        }
        CHECK(failed);
    }
}

TEST_CASE("잘린 아카이브 — 모든 길이에서 크래시 없이 오류") {
    const auto zip = makeArchive(ArchiveFormat::Zip, {{"a.txt", compressibleBytes(3000)}, {"b/", {}},
                                                      {"b/c.bin", randomBytes(2000)}});
    const auto tgz = makeArchive(ArchiveFormat::TarGzip, {{"a.txt", compressibleBytes(3000)}, {"b.bin", randomBytes(2000)}});
    for (const Bytes* full : {&zip, &tgz}) {
        for (size_t n = 0; n < full->size(); n += 13) {
            Bytes cut(full->begin(), full->begin() + static_cast<std::ptrdiff_t>(n));
            auto r = ArchiveReader::openMemory(cut);
            if (r) {
                // 앞부분만으로 열 수 있는 경우 (TAR) — 읽기 · 검증이 실패해야 한다
                auto rep = r->verify();
                CHECK((!rep || !rep->ok() || r->entries().size() < 2));
            }
        }
    }
}

TEST_CASE("손상된 오프셋 · 크기 — 범위 밖 · 겹침 · 64 비트 넘침") {
    auto e = storedEntry("a.txt", bytes("data"));
    e.centralOffsetOverride = 0x7FFFFFF0u;
    auto r = ArchiveReader::openMemory(buildZip({e}));
    if (r) {
        auto d = r->readEntry("a.txt");
        REQUIRE_FALSE(d);
        CHECK((d.error().code == ErrorCode::CorruptedArchive || d.error().code == ErrorCode::TruncatedArchive));
    } else {
        CHECK((r.error().code == ErrorCode::CorruptedArchive || r.error().code == ErrorCode::TruncatedArchive));
    }

    // 두 중앙 엔트리가 같은 로컬 데이터를 가리킨다 (겹침 — 비선형 zip bomb 기법)
    auto a = storedEntry("a.txt", bytes("shared"));
    auto c = storedEntry("c.txt", bytes("shared"));
    c.centralOffsetOverride = 0;
    c.localName = "c.txt";
    auto overlapped = buildZip({a, c});
    auto ro = ArchiveReader::openMemory(overlapped);
    REQUIRE_FALSE(ro);
    CHECK(codeOf(ro) == ErrorCode::CorruptedArchive);

    // 압축 크기가 아카이브보다 크다
    auto big = storedEntry("big.txt", bytes("x"));
    big.centralCompressedOverride = 0xFFFFFFF0u;
    auto rb = ArchiveReader::openMemory(buildZip({big}));
    if (rb) {
        CHECK_FALSE(rb->readEntry("big.txt"));
    } else {
        CHECK((rb.error().code == ErrorCode::CorruptedArchive || rb.error().code == ErrorCode::TruncatedArchive));
    }

    // TAR 크기 필드가 거대함 (8 진 11 자리 최대)
    RawTarEntry huge{"huge.bin", bytes("x")};
    huge.sizeOverride = 077777777777ull;
    auto rt = ArchiveReader::openMemory(buildTar({huge}), ArchiveOptions{.format = ArchiveFormat::Tar});
    REQUIRE_FALSE(rt);
    CHECK((rt.error().code == ErrorCode::TruncatedArchive || rt.error().code == ErrorCode::LimitExceeded));
}

TEST_CASE("과도한 엔트리 수 · 경로 길이 · 깊이 · 메타데이터 · 메모리 제한") {
    std::vector<std::pair<std::string, Bytes>> files;
    for (int i = 0; i < 50; ++i) {
        files.push_back({"f" + std::to_string(i), bytes("x")});
    }
    for (auto fmt : {ArchiveFormat::Zip, ArchiveFormat::Tar, ArchiveFormat::TarGzip}) {
        INFO(formatName(fmt));
        auto data = makeArchive(fmt, files);
        ArchiveOptions o;
        o.limits.maxEntryCount = 10;
        auto r = ArchiveReader::openMemory(data, o);
        REQUIRE_FALSE(r);
        CHECK(codeOf(r) == ErrorCode::LimitExceeded);
    }
    auto deep = makeArchive(ArchiveFormat::Zip, {{"a/b/c/d/e/f.txt", bytes("x")}});
    ArchiveOptions d;
    d.limits.maxPathDepth = 3;
    CHECK(codeOf(ArchiveReader::openMemory(deep, d)) == ErrorCode::LimitExceeded);
    ArchiveOptions len;
    len.limits.maxPathLength = 5;
    CHECK(codeOf(ArchiveReader::openMemory(deep, len)) == ErrorCode::LimitExceeded);

    auto commented = buildZip({storedEntry("a", bytes("a"))}, std::string(5000, 'c'));
    ArchiveOptions meta;
    meta.limits.maxMetadataSize = 1000;
    CHECK(codeOf(ArchiveReader::openMemory(commented, meta)) == ErrorCode::LimitExceeded);

    auto big = makeArchive(ArchiveFormat::Zip, {{"big", randomBytes(2 * kMiB)}}); // 압축 안 됨 → 아카이브도 2 MiB
    ArchiveOptions mem;
    mem.limits.maxMemoryUsage = 1 * kMiB;
    auto rm = ArchiveReader::openMemory(ConstByteSpan(big), mem); // 빌린 메모리 — 크기 제한은 읽기에만
    REQUIRE(rm);
    CHECK(codeOf(rm->readEntry("big")) == ErrorCode::LimitExceeded);
    CHECK(codeOf(ArchiveReader::openMemory(Bytes(big), mem)) == ErrorCode::LimitExceeded);
}

TEST_CASE("중복 파일명 · 파일/디렉터리 충돌 · 대소문자 충돌") {
    TempDir tmp;
    auto dup = buildZip({storedEntry("same.txt", bytes("first")), storedEntry("same.txt", bytes("second"))});
    CHECK(codeOf(ArchiveReader::openMemory(dup)) == ErrorCode::DuplicateEntry);
    ArchiveOptions keep;
    keep.duplicates = DuplicatePolicy::KeepLast;
    auto r = ArchiveReader::openMemory(dup, keep);
    REQUIRE(r);
    CHECK(r->entries().size() == 2);
    CHECK(*r->readEntry("same.txt") == bytes("second"));
    REQUIRE(r->extractAll(tmp / "keep"));
    CHECK(str(loadFile(tmp / "keep/same.txt")) == "second");

    auto conflict = buildZip({storedEntry("a", bytes("file")), storedEntry("a/b", bytes("child"))});
    CHECK(codeOf(ArchiveReader::openMemory(conflict)) == ErrorCode::DuplicateEntry);

    auto cases = buildZip({storedEntry("Readme.txt", bytes("1")), storedEntry("README.TXT", bytes("2"))});
    auto rc = ArchiveReader::openMemory(cases);
    REQUIRE(rc); // 기본은 열 때 허용
    auto s = rc->extractAll(tmp / "case");
    REQUIRE_FALSE(s);
    CHECK(codeOf(s) == ErrorCode::DuplicateEntry);
    CHECK(directoryIsEmpty(tmp / "case")); // 사전 검사로 아무것도 쓰지 않는다
    ArchiveOptions strict;
    strict.rejectCaseCollisions = true;
    CHECK(codeOf(ArchiveReader::openMemory(cases, strict)) == ErrorCode::DuplicateEntry);
}

TEST_CASE("덮어쓰기 정책 — Reject (기본) · Skip · Replace · Rename") {
    TempDir tmp;
    auto zip = makeArchive(ArchiveFormat::Zip, {{"a.txt", bytes("new")}, {"dir/b.txt", bytes("newb")}});
    auto r = ArchiveReader::openMemory(zip);
    REQUIRE(r);
    writeFile(tmp / "o/a.txt", "old");

    auto rej = r->extractAll(tmp / "o");
    REQUIRE_FALSE(rej);
    CHECK(codeOf(rej) == ErrorCode::AlreadyExists);
    CHECK(str(loadFile(tmp / "o/a.txt")) == "old");

    ExtractOptions skip;
    skip.overwrite = OverwritePolicy::Skip;
    auto s = r->extractAll(tmp / "o", skip);
    REQUIRE(s);
    CHECK(s->entriesSkipped == 1);
    CHECK(str(loadFile(tmp / "o/a.txt")) == "old");

    ExtractOptions ren;
    ren.overwrite = OverwritePolicy::Rename;
    auto rn = r->extractAll(tmp / "o", ren);
    REQUIRE(rn);
    CHECK(rn->renamed.size() == 2);
    CHECK(str(loadFile(tmp / "o/a (1).txt")) == "new");
    CHECK(str(loadFile(tmp / "o/dir/b (1).txt")) == "newb");

    ExtractOptions rep;
    rep.overwrite = OverwritePolicy::Replace;
    REQUIRE(r->extractAll(tmp / "o", rep));
    CHECK(str(loadFile(tmp / "o/a.txt")) == "new");

    // 파일 자리에 디렉터리가 있으면 정책과 무관하게 실패
    fs::create_directories(tmp / "p/a.txt");
    CHECK(codeOf(r->extractAll(tmp / "p", rep)) == ErrorCode::AlreadyExists);
}

TEST_CASE("CRC 불일치 엔트리는 대상 경로에 남지 않는다 (임시 파일 정리)") {
    TempDir tmp;
    auto e = storedEntry("x.txt", bytes("payload"));
    e.crc ^= 0xFFu;
    auto r = ArchiveReader::openMemory(buildZip({storedEntry("ok.txt", bytes("ok")), e}));
    REQUIRE(r);
    auto s = r->extractAll(tmp / "out");
    REQUIRE_FALSE(s);
    CHECK(codeOf(s) == ErrorCode::ChecksumMismatch);
    CHECK(listAll(tmp / "out") == std::vector<std::string>{"ok.txt"});

    ExtractOptions noCrc;
    noCrc.verifyChecksums = false;
    REQUIRE(r->extractAll(tmp / "out2", noCrc));
    CHECK(str(loadFile(tmp / "out2/x.txt")) == "payload");
}

TEST_CASE("추출 대상 폴더 생성 정책") {
    TempDir tmp;
    auto r = ArchiveReader::openMemory(makeArchive(ArchiveFormat::Zip, {{"a", bytes("a")}}));
    REQUIRE(r);
    ExtractOptions no;
    no.createDestination = false;
    CHECK_FALSE(r->extractAll(tmp / "missing", no));
    CHECK_FALSE(fs::exists(tmp / "missing"));
    CHECK(r->extractEntry("a", tmp / "single"));
    CHECK(codeOf(r->extractEntry("zzz", tmp / "single")) == ErrorCode::NotFound);
}
