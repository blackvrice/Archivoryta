// CLI 테스트용 손상 · 악성 아카이브를 만든다: cli_fixtures <dir>
#include "support/TestSupport.hpp"

using namespace testsupport;

int main(int argc, char** argv) {
    if (argc != 2) {
        return 2;
    }
    const fs::path dir = fs::path(argv[1]);
    auto bad = storedEntry("bad.txt", bytes("payload"));
    bad.crc ^= 0x1234u;
    writeFile(dir / "badcrc.zip", buildZip({storedEntry("good.txt", bytes("good")), bad}));
    writeFile(dir / "slip.zip", buildZip({storedEntry("../evil.txt", bytes("pwned"))}));
    writeFile(dir / "link.tar", buildTar({{"l", {}, '2', "/etc/passwd"}, {"f.txt", bytes("f")}}));
    writeFile(dir / "dup.zip", buildZip({storedEntry("d.txt", bytes("1")), storedEntry("d.txt", bytes("2"))}));
    return 0;
}
