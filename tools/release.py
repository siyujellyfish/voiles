"""連建兩代並驗證 Linux x86-64 原生工具鏈。--reference 保留 P30 單檔格式。"""
import argparse
from hashlib import sha256
from io import BytesIO
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tarfile
from tempfile import TemporaryDirectory
from bootstrap import ROOT, build_native, build_reference
from native_delivery import EXECUTABLES, delivery

VERSION = (ROOT / "VERSION").read_text(encoding="utf-8").strip()
NAME = f"voiles-{VERSION}-linux-x86_64"
NATIVE_NAME = f"voiles-{VERSION}-native-linux-x86_64"


def output(*args):
    return subprocess.check_output(args, cwd=ROOT, encoding="utf-8").strip()


def package(binary, source, toolchain, dest, *, native=True):
    members = {"SOURCE": f"{source}\n".encode("utf-8"), "TOOLCHAIN": f"{toolchain}\n".encode("utf-8")}
    if native:
        base = NATIVE_NAME
        programs = EXECUTABLES
        for name, (data, _) in delivery(binary.parent).items():
            members[name] = data
        if members["Unicode-License.txt"] != (ROOT / "src/Unicode-License.txt").read_bytes():
            raise RuntimeError("原生工具鏈的 Unicode 授權檔與來源不同")
        members["使用說明.md"] = (ROOT / "release/原生工具鏈.md").read_bytes()
        members["變更紀錄.md"] = (ROOT / "release/變更紀錄.md").read_bytes()
        # 只納入版控內的範例，不夾帶使用者在範例目錄建置的產物。
        examples = output("git", "ls-files", "-z", "--", "examples").split("\0")
        for name in filter(None, examples):
            path = ROOT / name
            if path.is_symlink() or not path.is_file():
                raise RuntimeError(f"範例必須是一般檔案 {name}")
            members[name] = path.read_bytes()
    else:
        base = NAME
        programs = {"voiles"}
        members["voiles"] = binary.read_bytes()
        for path in ["release/使用說明.md", "release/變更紀錄.md", "src/Unicode-License.txt"]:
            members[Path(path).name] = (ROOT / path).read_bytes()
        for path in sorted((ROOT / "examples/入門").rglob("*.voil")):
            members[str(path.relative_to(ROOT))] = path.read_bytes()
    with tarfile.open(dest, "w:xz", format=tarfile.GNU_FORMAT) as archive:
        for name, data in sorted(members.items()):
            info = tarfile.TarInfo(f"{base}/{name}")
            info.mode = 0o755 if name in programs else 0o644
            info.size = len(data)
            archive.addfile(info, BytesIO(data))


def validate(archive, work):
    with tarfile.open(archive, "r:xz") as packed:
        packed.extractall(work, filter="data")
    release = work / NAME
    binary = release / "voiles"
    elf = output("readelf", "-lWd", binary)
    if "INTERP" in elf or "(NEEDED)" in elf:
        raise RuntimeError("發行 CLI 含動態相依")
    if os.environ.get("GITHUB_ACTIONS"):
        isolate = ["sudo", "-n", "chroot", release]
    else:
        isolate = ["bwrap", "--ro-bind", release, "/", "--chdir", "/", "--"]
    def verify(args, code, stdout):
        proc = subprocess.run(args, cwd=release, capture_output=True, encoding="utf-8", timeout=60)
        if (proc.returncode, proc.stdout, proc.stderr) != (code, stdout, ""):
            raise RuntimeError(str(proc))
    verify([*isolate, "/voiles", "--version"], 0, f"voiles {VERSION}\n")
    verify([*isolate, "/voiles", "check", "examples/入門/基本加法.voil"], 0, "")
    verify([*isolate, "/voiles", "run", "examples/入門/多檔/main.voil"], 0, "42\n")
    for action in ["build", "pack"]:
        exe = work / action
        verify([binary, action, "examples/入門/基本加法.voil", "-o", exe], 0, "")
        verify([exe], 5, "")


def validate_native(archive, work, source, toolchain):
    """解開開發包後只從搬移後的目錄取得工具、範例與執行期。"""
    with tarfile.open(archive, "r:xz") as packed:
        packed.extractall(work, filter="data")
    installed = (work / NATIVE_NAME).rename(work / "搬移後 原生工具鏈")
    for name, value in (("SOURCE", source), ("TOOLCHAIN", toolchain)):
        if (installed / name).read_text(encoding="utf-8") != value + "\n":
            raise RuntimeError(f"開發包來源資訊不符 {name}")
    if (installed / "Unicode-License.txt").read_bytes() != (ROOT / "src/Unicode-License.txt").read_bytes():
        raise RuntimeError("解包後的 Unicode 授權檔與來源不同")
    for name in EXECUTABLES:
        if not os.access(installed / name, os.X_OK):
            raise RuntimeError(f"安裝後無法執行 {name}")
    tools = work / "bin"
    tools.mkdir()
    for name in ("cc", "as", "ld"):
        (tools / name).symlink_to(Path(shutil.which(name)).resolve(strict=True))

    def verify(*args, stdout="", need_cc=False, cwd=work):
        env = {"PATH": str(tools) if need_cc else "/missing", "LC_ALL": "C.UTF-8"}
        proc = subprocess.run(args, cwd=cwd, capture_output=True, encoding="utf-8", env=env, timeout=60)
        if (proc.returncode, proc.stdout, proc.stderr) != (0, stdout, ""):
            raise RuntimeError(str(proc))

    cli = installed / "voiles"
    project = installed / "examples/詞數統計"
    entry = project / "main.voil"
    sample = project / "sample.txt"
    verify(cli, "--version", stdout=f"voiles {VERSION}\n")
    verify(cli, installed / "examples/入門/基本加法.voil")
    verify(cli, "check", entry)
    verify(cli, "run", installed / "examples/入門/多檔/main.voil", stdout="42\n", need_cc=True)
    verify(cli, "run", entry, "--", sample, stdout="3\n0\n", need_cc=True)
    verify(cli, "test", project, need_cc=True)
    verify(cli, "test", cwd=project, need_cc=True)
    data = work / "輸入.txt"
    shutil.copyfile(sample, data)
    for action in ("build", "pack"):
        verify(cli, action, entry, "-o", work / action, need_cc=True)
    # 移除暫存安裝複本，確認程式啟動時不讀取工具鏈或專案。
    shutil.rmtree(installed)
    for action in ("build", "pack"):
        verify(work / action, data, stdout="3\n")
    elf = output("readelf", "-lWd", work / "pack")
    if "INTERP" in elf or "(NEEDED)" in elf:
        raise RuntimeError("pack 產物含動態相依")
    print("原生開發包搬移、五個公開命令及兩個獨立產物通過")


def verify_delivery(directory, name, digest):
    """以建置期間的摘要回讀實際交付的檔案，避免只核對暫存壓縮包。"""
    expected = f"{digest}  {name}\n".encode("utf-8")
    if (directory / "SHA256SUMS").read_bytes() != expected:
        raise RuntimeError("交付校驗碼或檔名不符")
    if sha256((directory / name).read_bytes()).hexdigest() != digest:
        raise RuntimeError("交付壓縮包與驗收版本不同")


def release(seed, directory, *, native=True):
    if platform.system() != "Linux" or platform.machine() != "x86_64":
        raise RuntimeError("此發行目標需要 Linux x86-64")
    if output("git", "status", "--porcelain", "--untracked-files=normal"):
        raise RuntimeError("發行包須對應可追溯的來源提交，請使用乾淨 checkout")
    source = output("git", "rev-parse", "HEAD")
    if os.path.lexists(directory):
        raise FileExistsError(directory)
    toolchain = output("cc", "--version").splitlines()[0] + "\n" + output("ld", "--version").splitlines()[0]
    if not native:
        toolchain = output("rustc", "-vV") + "\n" + toolchain
    with TemporaryDirectory() as tmp:
        root = Path(tmp)
        if native:
            first = build_native(root / "stage1", seed)
            second = build_native(root / "stage2", first)
            if delivery(first.parent) != delivery(second.parent):
                raise RuntimeError("兩代原生交付內容或權限不同")
        else:
            seed = seed or build_reference(root / "seed")
            first = build_reference(root / "stage1", seed, standalone=True)
            second = build_reference(root / "stage2", first, standalone=True)
        a, b = root / "a.tar.xz", root / "b.tar.xz"
        package(first, source, toolchain, a, native=native)
        package(second, source, toolchain, b, native=native)
        digest = sha256(b.read_bytes()).hexdigest()
        if sha256(a.read_bytes()).hexdigest() != digest:
            raise RuntimeError("兩代發行包 SHA-256 不同")
        if native:
            validate_native(b, root / "extracted", source, toolchain)
        else:
            validate(b, root / "extracted")
        if source != output("git", "rev-parse", "HEAD") or output("git", "status", "--porcelain"):
            raise RuntimeError("封裝期間來源提交或工作目錄已改變")
        directory.mkdir(parents=True, exist_ok=False)
        name = (NATIVE_NAME if native else NAME) + ".tar.xz"
        # 僅清理本次獨占建立的檔案，避免輸出失敗留下不完整的交付。
        created = []
        try:
            with (directory / name).open("xb") as stream:
                created.append(directory / name)
                stream.write(b.read_bytes())
            with (directory / "SHA256SUMS").open("x", encoding="utf-8") as stream:
                created.append(directory / "SHA256SUMS")
                stream.write(f"{digest}  {name}\n")
            verify_delivery(directory, name, digest)
        except BaseException:
            for path in created:
                path.unlink(missing_ok=True)
            directory.rmdir()
            raise
        print(f"{digest}  {name}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--seed", type=Path, help="上一代同模式的 voiles 或原生工具鏈目錄")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--native", dest="native", action="store_true", help="建立免 Rust 的原生工具鏈（預設）")
    mode.add_argument("--reference", dest="native", action="store_false", help="使用 Rust 重建 P30 單檔格式")
    parser.set_defaults(native=True)
    args = parser.parse_args()
    release(args.seed.resolve(strict=True) if args.seed else None, args.directory, native=args.native)
