"""외부 도구 양방향 호환성 테스트.

  python -I interop.py <archivoryta-cli> <work-dir>

방향 1: Python 표준 라이브러리 (zipfile · tarfile) · 시스템 tar (bsdtar / GNU tar) 가 만든 아카이브를 archivoryta 가
        verify · extract 하고 내용을 비교한다.
방향 2: archivoryta 가 만든 아카이브를 Python 과 시스템 tar 가 읽고 내용을 비교한다.
tar.zst 는 Python 3.14+ (tarfile zst), tar.lz4 는 외부 도구가 없으면 건너뛴다 — 건너뛴 항목은 출력에 남긴다.
"""
import hashlib
import io
import json
import os
import shutil
import subprocess
import sys
import tarfile
import zipfile

CLI = sys.argv[1]
WORK = sys.argv[2]
FAILURES = []
SKIPPED = []
CHECKED = []

FILES = {
    "docs/readme.txt": b"hello interop\n",
    "data/zeros.bin": b"\0" * 200_000,
    "data/random.bin": hashlib.sha256(b"seed").digest() * 4000,
    "unicode/한글 파일.txt": "유니코드 내용".encode(),
    "empty.txt": b"",
    "deep/" + "n" * 120 + "/long-name.txt": b"long path",
}
DIRS = ["emptydir"]


def run(*args, expect=0):
    p = subprocess.run([CLI, *args], capture_output=True)
    if p.returncode != expect:
        FAILURES.append(f"archivoryta {' '.join(args)} -> {p.returncode}\n{p.stderr.decode(errors='replace')}")
    return p


# 라벨 → 이름이 ASCII 가 아닌 파일의 비교를 건너뛰는 이유 (도구가 UTF-8 이 아닌 레거시 인코딩으로 쓴 경우)
LEGACY_NAMES = {}


def compare_tree(root, label):
    CHECKED.append(label)
    for name, data in FILES.items():
        if label in LEGACY_NAMES and not name.isascii():
            continue
        path = os.path.join(root, *name.split("/"))
        if not os.path.isfile(path):
            FAILURES.append(f"{label}: missing {name}")
            continue
        with open(path, "rb") as f:
            if f.read() != data:
                FAILURES.append(f"{label}: content differs for {name}")
    for d in DIRS:
        if not os.path.isdir(os.path.join(root, d)):
            FAILURES.append(f"{label}: missing directory {d}")


def check_ours(archive, label):
    CHECKED.append(label)
    run("verify", archive)
    out = os.path.join(WORK, "x-" + label)
    run("extract", archive, out, "-q")
    compare_tree(out, label)


def src_tree():
    root = os.path.join(WORK, "src")
    for name, data in FILES.items():
        path = os.path.join(root, *name.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(data)
    for d in DIRS:
        os.makedirs(os.path.join(root, d), exist_ok=True)
    return root


def python_writers():
    # ZIP: Deflate + Stored + 디렉터리 + 비탐색 스트림 (Data Descriptor)
    path = os.path.join(WORK, "py.zip")
    with zipfile.ZipFile(path, "w") as z:
        for i, (name, data) in enumerate(FILES.items()):
            z.writestr(name, data, compress_type=zipfile.ZIP_DEFLATED if i % 2 == 0 else zipfile.ZIP_STORED)
        for d in DIRS:
            z.writestr(d + "/", b"")
    check_ours(path, "python-zip")

    class NonSeekable(io.RawIOBase):
        def __init__(self, f):
            self.f = f

        def writable(self):
            return True

        def write(self, b):
            return self.f.write(b)

    path = os.path.join(WORK, "py-stream.zip")
    with open(path, "wb") as raw:
        with zipfile.ZipFile(NonSeekable(raw), "w", zipfile.ZIP_DEFLATED) as z:
            for name, data in FILES.items():
                with z.open(name, "w") as e:
                    e.write(data)
            for d in DIRS:
                z.writestr(d + "/", b"")
    check_ours(path, "python-zip-descriptor")

    # ZIP64 extra (작은 파일에도 force_zip64 로 로컬 헤더에 ZIP64 extra 를 넣는다)
    path = os.path.join(WORK, "py-zip64.zip")
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in FILES.items():
            with z.open(name, "w", force_zip64=True) as e:
                e.write(data)
        for d in DIRS:
            z.writestr(d + "/", b"")
    check_ours(path, "python-zip64-extra")

    # ZIP64 EOCD: 70,000 엔트리 (> 65535) — Python 이 ZIP64 끝 레코드를 쓴다
    path = os.path.join(WORK, "py-many.zip")
    with zipfile.ZipFile(path, "w", zipfile.ZIP_STORED) as z:
        for i in range(70000):
            z.writestr("m/%05d.txt" % i, b"%d" % i)
    info = json.loads(run("info", path, "--json").stdout.decode())
    if info.get("entries") != 70000 or info.get("zip64") is not True:
        FAILURES.append(f"python-zip64-eocd: info {info.get('entries')} entries, zip64={info.get('zip64')}")
    run("verify", path, "-q")

    modes = [("tar", "w", tarfile.USTAR_FORMAT), ("gnu.tar", "w", tarfile.GNU_FORMAT),
             ("pax.tar", "w", tarfile.PAX_FORMAT), ("tar.gz", "w:gz", tarfile.PAX_FORMAT)]
    if "zst" in getattr(tarfile, "__all__", []) or hasattr(tarfile.TarFile, "zstopen"):
        modes.append(("tar.zst", "w:zst", tarfile.PAX_FORMAT))
    else:
        SKIPPED.append("python tar.zst writer (Python < 3.14)")
    for ext, mode, fmt in modes:
        path = os.path.join(WORK, "py." + ext)
        try:
            with tarfile.open(path, mode, format=fmt) as t:
                for d in DIRS:
                    ti = tarfile.TarInfo(d)
                    ti.type = tarfile.DIRTYPE
                    ti.mode = 0o755
                    t.addfile(ti)
                for name, data in FILES.items():
                    ti = tarfile.TarInfo(name)
                    ti.size = len(data)
                    ti.mtime = 1_700_000_000
                    t.addfile(ti, io.BytesIO(data))
        except ValueError as e:
            if ext == "tar" and "too long" in str(e):
                SKIPPED.append("USTAR writer cannot store the 120-char component (expected)")
                continue
            raise
        check_ours(path, "python-" + ext)


def zip64_ours():
    # 우리 writer 의 ZIP64 EOCD (엔트리 > 65535) 를 Python zipfile 이 읽는가
    src = os.path.join(WORK, "many-src")
    if not os.path.isdir(src):
        os.makedirs(src)
        for i in range(70000):
            with open(os.path.join(src, "%05d.txt" % i), "wb") as f:
                f.write(b"%d" % i)
    path = os.path.join(WORK, "ours-many.zip")
    created = json.loads(run("create", path, src, "--force", "--compression", "store", "--json").stdout.decode())
    if created.get("zip64") is not True:
        FAILURES.append(f"ours-zip64: writer did not report zip64: {created}")
    with zipfile.ZipFile(path) as z:
        names = z.namelist()
        if len([n for n in names if not n.endswith("/")]) != 70000:
            FAILURES.append(f"ours-zip64: python sees {len(names)} names")
        elif z.read("many-src/69999.txt") != b"69999":
            FAILURES.append("ours-zip64: content mismatch")
        elif z.testzip():
            FAILURES.append("ours-zip64: python testzip failed")


def python_readers():
    src = src_tree()
    for ext in ["zip", "tar", "tar.gz", "tar.zst", "tar.lz4"]:
        path = os.path.join(WORK, "ours." + ext)
        run("create", path, src, "--force", "-q")
        if ext == "zip":
            with zipfile.ZipFile(path) as z:
                bad = z.testzip()
                if bad:
                    FAILURES.append(f"python zipfile CRC failure in {bad}")
                for name, data in FILES.items():
                    if z.read("src/" + name) != data:
                        FAILURES.append(f"python zipfile: content differs {name}")
                if "src/emptydir/" not in z.namelist():
                    FAILURES.append("python zipfile: empty directory entry missing")
        elif ext == "tar.lz4":
            SKIPPED.append("python cannot read tar.lz4 (no stdlib LZ4)")
        else:
            mode = {"tar": "r:", "tar.gz": "r:gz", "tar.zst": "r:zst"}[ext]
            try:
                t = tarfile.open(path, mode)
            except (tarfile.CompressionError, ValueError) as e:
                SKIPPED.append(f"python cannot read {ext}: {e}")
                continue
            with t:
                for name, data in FILES.items():
                    if t.extractfile("src/" + name).read() != data:
                        FAILURES.append(f"python tarfile {ext}: content differs {name}")
                if not t.getmember("src/emptydir").isdir():
                    FAILURES.append(f"python tarfile {ext}: emptydir is not a directory")


def ansi_can_encode_names():
    # Windows bsdtar 는 이름을 ANSI 코드 페이지로 바꾼다. 영문 Windows (1252) 에는 한글이 없어 그 항목만 건너뛰고 종료 코드 1 을 준다
    if os.name != "nt":
        return True
    try:
        for name in FILES:
            name.encode("mbcs", "strict")
        return True
    except UnicodeEncodeError:
        return False


def system_tar():
    tar = shutil.which("tar")
    if os.name == "nt":
        sys32 = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32", "tar.exe")
        if os.path.exists(sys32):
            tar = sys32
    if not tar:
        SKIPPED.append("system tar not found")
        return
    version = subprocess.run([tar, "--version"], capture_output=True).stdout.decode(errors="replace").splitlines()
    print("system tar:", version[0] if version else tar)
    src = os.path.join(WORK, "src")
    bsd = "bsdtar" in " ".join(version)
    lz4_flags = ["--lz4"] if bsd else ["--use-compress-program=lz4"]
    create = [("tar", ["-cf"]), ("tar.gz", ["-czf"]), ("tar.zst", ["--zstd", "-cf"]),
              ("tar.lz4", lz4_flags + ["-cf"])]
    if bsd:
        create.append(("zip", ["--format", "zip", "-cf"]))
        if os.name == "nt":
            # Windows bsdtar 는 ZIP 이름을 ANSI 코드 페이지로 쓰고 UTF-8 플래그 (bit 11) · Unicode Path extra 를 넣지 않는다.
            # APPNOTE 상 그런 이름은 CP437 이므로 (Python 도 같다) 비 ASCII 이름은 원래 글자로 되돌릴 수 없다.
            LEGACY_NAMES["systar-zip"] = "bsdtar (Windows) writes ZIP names in the ANSI code page without the UTF-8 flag"
            SKIPPED.append("systar-zip: non-ASCII names not compared: " + LEGACY_NAMES["systar-zip"])
    for ext, flags in create:
        path = os.path.join(WORK, "sys." + ext)
        p = subprocess.run([tar, *flags, path, "-C", src, "."], capture_output=True)
        if p.returncode != 0 or not os.path.exists(path) or os.path.getsize(path) == 0:
            SKIPPED.append(f"system tar cannot create {ext}: {p.stderr.decode(errors='replace').strip()[:120]}")
            continue
        check_ours(path, "systar-" + ext)
    for ext in ["zip", "tar", "tar.gz", "tar.zst", "tar.lz4"]:
        out = os.path.join(WORK, "sysx-" + ext)
        shutil.rmtree(out, ignore_errors=True)
        os.makedirs(out, exist_ok=True)
        flags = ["-xf"]
        if ext == "tar.lz4" and not bsd:
            flags = ["--use-compress-program=lz4", "-xf"]
        if ext == "tar.zst" and not bsd:
            flags = ["--zstd", "-xf"]
        p = subprocess.run([tar, *flags, os.path.join(WORK, "ours." + ext), "-C", out], capture_output=True)
        if p.returncode != 0:
            err = p.stderr.decode(errors="replace")
            if ext == "zip" and not bsd:
                SKIPPED.append("GNU tar cannot read zip")
                continue
            if ext in ("tar.lz4", "tar.zst") and ("lz4" in err.lower() or "zstd" in err.lower()
                                                  or "not supported" in err.lower()):
                SKIPPED.append(f"system tar cannot read {ext}: {err.strip()[:120]}")
                continue
            if not ansi_can_encode_names() and "unreadable filename" in err:
                LEGACY_NAMES["systar-read-" + ext] = "the ANSI code page has no such characters"
                SKIPPED.append(f"systar-read-{ext}: non-ASCII names not compared: " + LEGACY_NAMES["systar-read-" + ext])
            else:
                FAILURES.append(f"system tar -x ours.{ext}: {err}")
                continue
        compare_tree(os.path.join(out, "src"), "systar-read-" + ext)


python_writers()
zip64_ours()
python_readers()
system_tar()
for s in SKIPPED:
    print("SKIPPED:", s)
for c in CHECKED:
    print("OK:", c)
for f in FAILURES:
    print("FAIL:", f)
print(f"interop: {len(FAILURES)} failure(s), {len(SKIPPED)} skipped")
sys.exit(1 if FAILURES else 0)
