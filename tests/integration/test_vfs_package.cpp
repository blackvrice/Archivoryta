#include <doctest/doctest.h>

#include "support/TestSupport.hpp"

using namespace archivoryta;
using namespace testsupport;

TEST_CASE("ArchiveFileSystem — 암시적 디렉터리 · 탐색 · 읽기") {
    auto data = makeArchive(ArchiveFormat::Zip, {{"textures/ui/a.png", bytes("A")},
                                                 {"textures/b.png", bytes("BB")},
                                                 {"data/", {}},
                                                 {"readme.txt", bytes("R")}});
    auto reader = ArchiveReader::openMemory(std::move(data));
    REQUIRE(reader);
    auto fs = ArchiveFileSystem::mount(std::move(*reader));
    REQUIRE(fs);
    auto& v = **fs;
    CHECK(v.exists(""));
    CHECK(v.isDirectory("/"));
    CHECK(v.isDirectory("textures"));
    CHECK(v.isDirectory("textures/ui"));
    CHECK(v.isDirectory("data"));
    CHECK(v.isFile("textures\\ui\\a.png"));
    CHECK_FALSE(v.exists("nope"));
    CHECK_FALSE(v.exists("../readme.txt"));
    CHECK(codeOf(v.stat("../readme.txt")) == ErrorCode::InvalidArgument);
    CHECK(v.stat("textures/ui")->implicitDirectory);
    CHECK_FALSE(v.stat("data")->implicitDirectory);
    CHECK(v.fileCount() == 3);
    CHECK(v.directoryCount() == 3);

    auto root = v.enumerate("");
    REQUIRE(root);
    std::vector<std::string> names;
    for (const auto& e : *root) names.push_back(e.name);
    CHECK(names == std::vector<std::string>{"data", "readme.txt", "textures"});
    auto all = v.enumerate("textures", true);
    REQUIRE(all);
    CHECK(all->size() == 3);
    CHECK(codeOf(v.enumerate("readme.txt")) == ErrorCode::InvalidArgument);

    CHECK(*v.readFile("textures/b.png") == bytes("BB"));
    auto f = v.openFile("./textures/ui/a.png");
    REQUIRE(f);
    CHECK((*f)->size() == 1);
    CHECK(*readAll(**f, 10) == bytes("A"));
    CHECK(codeOf(v.openFile("textures")) == ErrorCode::InvalidArgument);
    CHECK(codeOf(v.readFile("missing")) == ErrorCode::NotFound);
    auto dir = v.openDirectory("textures");
    REQUIRE(dir);
    CHECK(dir->children.size() == 2);

    // ReadOnlyFileSystem 인터페이스로
    const ReadOnlyFileSystem& base = v;
    CHECK(base.exists("readme.txt"));
    auto s = base.openStream("readme.txt");
    REQUIRE(s);
}

TEST_CASE("ArchiveFileSystem — 파일 마운트 · TAR.ZST") {
    TempDir tmp;
    WriterOptions wo;
    auto w = ArchiveWriter::create(tmp / "a.tar.zst", ArchiveFormat::TarZstd, wo);
    REQUIRE(w);
    REQUIRE(w->addBuffer("x/y.txt", bytes("Y")));
    REQUIRE(w->finish());
    auto fs = ArchiveFileSystem::mount(tmp / "a.tar.zst");
    REQUIRE(fs);
    CHECK(*(*fs)->readFile("x/y.txt") == bytes("Y"));
}

#if ARCHIVORYTA_HAS_PACKAGE
TEST_CASE("PackageManifest — JSON 왕복 · 검증") {
    PackageManifest m;
    m.id = "com.example.tool";
    m.name = "Tool";
    m.version = "1.2.0-beta.1+build.5";
    m.description = "설명";
    m.platform = "windows";
    m.architecture = "x64";
    m.dependencies.push_back({"com.example.lib", "^1.0", false});
    m.files.push_back({"bin/tool.exe", 3, sha256Hex(bytes("abc"))});
    auto json = m.toJson();
    REQUIRE(json);
    auto back = PackageManifest::fromJson(*json);
    REQUIRE(back);
    CHECK(back->id == m.id);
    CHECK(back->version == m.version);
    CHECK(back->description == m.description);
    CHECK(back->dependencies.size() == 1);
    CHECK(back->files[0].sha256 == m.files[0].sha256);
    CHECK(*back->toJson() == *json);

    PackageManifest bad = m;
    bad.version = "1.2";
    CHECK_FALSE(bad.validate());
    bad = m;
    bad.id = "Bad ID";
    CHECK_FALSE(bad.validate());
    bad = m;
    bad.files.push_back(bad.files[0]);
    CHECK(codeOf(bad.validate()) == ErrorCode::DuplicateEntry);
    bad = m;
    bad.files[0].path = "../x";
    CHECK_FALSE(bad.validate());
    CHECK_FALSE(PackageManifest::fromJson("{not json"));
    CHECK_FALSE(PackageManifest::fromJson(R"({"format": 1, "id": "a"})"));
    CHECK(PackageManifest::fromJson(R"({"format": 2, "id": "a", "name": "b", "version": "1.0.0"})").error().code ==
          ErrorCode::UnsupportedFeature);
    CHECK(codeOf(PackageManifest::fromJson(*json, 10)) == ErrorCode::LimitExceeded);
}

TEST_CASE("PackageBuilder · readPackageManifest · verifyPackage") {
    TempDir tmp;
    writeFile(tmp / "src/bin/tool.exe", randomBytes(5000));
    writeFile(tmp / "src/share/readme.txt", "readme");
    fs::create_directories(tmp / "src/empty");
    PackageManifest m;
    m.id = "com.example.tool";
    m.name = "Tool";
    m.version = "0.1.0";
    {
        auto w = ArchiveWriter::create(tmp / "tool.zip", ArchiveFormat::Zip);
        REQUIRE(w);
        PackageBuilder b(*w, m);
        REQUIRE(b.addDirectory(tmp / "src"));
        REQUIRE(b.addBuffer("generated/info.txt", bytes("gen")));
        CHECK(codeOf(b.addBuffer(kPackageManifestPath, bytes("x"))) == ErrorCode::InvalidArgument);
        REQUIRE(b.finish());
    }
    auto r = ArchiveReader::open(tmp / "tool.zip");
    REQUIRE(r);
    auto pm = readPackageManifest(*r);
    REQUIRE(pm);
    CHECK(pm->files.size() == 3);
    CHECK(pm->files[0].path == "bin/tool.exe");
    CHECK(pm->files[0].sha256 == sha256Hex(randomBytes(5000)));
    auto rep = verifyPackage(*r, *pm);
    REQUIRE(rep);
    CHECK(rep->ok());
    CHECK(rep->filesChecked == 3);
    CHECK(rep->unlisted.empty());

    // 매니페스트와 다른 내용
    PackageManifest tampered = *pm;
    tampered.files[1].sha256 = std::string(64, '0');
    tampered.files.push_back({"missing.txt", 1, std::string(64, 'a')});
    auto rep2 = verifyPackage(*r, tampered);
    REQUIRE(rep2);
    CHECK(rep2->issues.size() == 2);

    // 매니페스트 없는 아카이브
    auto plain = ArchiveReader::openMemory(makeArchive(ArchiveFormat::Zip, {{"a", bytes("a")}}));
    CHECK(codeOf(readPackageManifest(*plain)) == ErrorCode::NotFound);
}
#endif
