#include <doctest/doctest.h>

#include "support/TestSupport.hpp"

using testsupport::codeOf;

using namespace archivoryta;

TEST_CASE("ArchivePath::normalize — 정규형") {
    CHECK(*ArchivePath::normalize("a/b/c.txt") == "a/b/c.txt");
    CHECK(*ArchivePath::normalize("./a//b/./c/") == "a/b/c");
    CHECK(*ArchivePath::normalize("a\\b\\c") == "a/b/c");
    CHECK(*ArchivePath::normalize("dir/") == "dir");
    CHECK(*ArchivePath::normalize("한글/파일.txt") == "한글/파일.txt");
    CHECK(*ArchivePath::normalize(".hidden/.x") == ".hidden/.x");
}

TEST_CASE("ArchivePath::normalize — 위험한 경로 거부 (Zip Slip · 절대 경로 · 드라이브)") {
    for (const char* p : {"../evil", "a/../../evil", "a/..", "..\\evil", "/etc/passwd", "\\\\server\\share\\x",
                          "C:\\Windows\\x", "c:x", "C:/x", "//x"}) {
        auto r = ArchivePath::normalize(p);
        INFO(p);
        REQUIRE_FALSE(r);
        CHECK(codeOf(r) == ErrorCode::UnsafePath);
    }
    CHECK(codeOf(ArchivePath::normalize("")) == ErrorCode::InvalidArgument);
    CHECK(codeOf(ArchivePath::normalize("./")) == ErrorCode::UnsafePath);
    CHECK(codeOf(ArchivePath::normalize("a\x01" "b")) == ErrorCode::UnsafePath);
    CHECK(codeOf(ArchivePath::normalize(std::string("a\0b", 3))) == ErrorCode::UnsafePath);
    CHECK(codeOf(ArchivePath::normalize("\xC3\x28")) == ErrorCode::EncodingError);       // 잘못된 UTF-8
    CHECK(codeOf(ArchivePath::normalize("\xC0\xAF")) == ErrorCode::EncodingError);       // 과잉 길이 '/'
    CHECK(codeOf(ArchivePath::normalize("\xED\xA0\x80")) == ErrorCode::EncodingError);   // 서로게이트
}

TEST_CASE("ArchivePath::normalize — Windows 예약 이름 · 이식성") {
    for (const char* p : {"CON", "con.txt", "dir/PRN", "aux.tar.gz", "NUL", "COM1", "lpt9.log", "COM\xC2\xB9",
                          "a:b", "x|y", "q?", "star*", "end.", "end "}) {
        INFO(p);
        auto r = ArchivePath::normalize(p);
        REQUIRE_FALSE(r);
        CHECK(codeOf(r) == ErrorCode::UnsafePath);
    }
    CHECK(ArchivePath::normalize("console.txt"));
    CHECK(ArchivePath::normalize("COM10"));
    PathPolicy loose;
    loose.portableNames = false;
    CHECK(ArchivePath::normalize("con.txt", loose));
    CHECK_FALSE(ArchivePath::normalize("../x", loose));
}

TEST_CASE("ArchivePath::normalize — 길이 · 깊이 제한") {
    PathPolicy p;
    p.maxPathLength = 10;
    p.maxPathDepth = 3;
    CHECK(ArchivePath::normalize("abcdefghij", p));
    CHECK(codeOf(ArchivePath::normalize("abcdefghijk", p)) == ErrorCode::LimitExceeded);
    CHECK(ArchivePath::normalize("a/b/c", p));
    CHECK(codeOf(ArchivePath::normalize("a/b/c/d", p)) == ErrorCode::LimitExceeded);
}

TEST_CASE("ArchivePath 도우미") {
    CHECK(ArchivePath::parent("a/b/c") == "a/b");
    CHECK(ArchivePath::parent("a") == "");
    CHECK(ArchivePath::fileName("a/b/c.txt") == "c.txt");
    CHECK(ArchivePath::join("a", "b/c") == "a/b/c");
    CHECK(ArchivePath::join("", "b") == "b");
    CHECK(ArchivePath::foldCase("ReadMe.TXT") == "readme.txt");
    CHECK(ArchivePath::isWithin("a/b", "a", false));
    CHECK_FALSE(ArchivePath::isWithin("a/b/c", "a", false));
    CHECK(ArchivePath::isWithin("a/b/c", "a", true));
    CHECK_FALSE(ArchivePath::isWithin("ab/c", "a", true));
    CHECK(ArchivePath::isWithin("x", "", false));
    CHECK(ArchivePath::split("a/b/c").size() == 3);
    CHECK(ArchivePath::isNormalized("a/b"));
    CHECK_FALSE(ArchivePath::isNormalized("a//b"));
}

TEST_CASE("globMatch") {
    CHECK(globMatch("*.png", "player.png"));
    CHECK(globMatch("*.png", "textures/ui/player.png")); // '/' 없는 패턴은 파일 이름에
    CHECK_FALSE(globMatch("*.png", "player.jpg"));
    CHECK(globMatch("textures/*.png", "textures/a.png"));
    CHECK_FALSE(globMatch("textures/*.png", "textures/ui/a.png"));
    CHECK(globMatch("textures/**.png", "textures/ui/a.png"));
    CHECK(globMatch("textures/**", "textures/ui/a.png"));
    CHECK(globMatch("file?.txt", "file1.txt"));
    CHECK_FALSE(globMatch("file?.txt", "file10.txt"));
    CHECK(globMatch("[a-c]*.txt", "b.txt"));
    CHECK_FALSE(globMatch("[!a-c]*.txt", "b.txt"));
    CHECK(globMatch("a/**/b", "a/x/y/b"));
}
