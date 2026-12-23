"""不提供 rustc，實測兩代封裝、完整交付清單與缺件拒絕。"""
from hashlib import sha256
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
from tempfile import TemporaryDirectory

from native_delivery import EXECUTABLES, FILES, delivery
from release import NATIVE_NAME, ROOT, output


def check_layout(seed, temp):
    sample = temp / "不完整工具鏈"
    shutil.copytree(seed, sample)
    delivery(sample)
    entry = sample / "lexer"
    saved = entry.rename(temp / "原始詞法器")

    def reject():
        try:
            delivery(sample)
        except AssertionError:
            return
        raise AssertionError("錯誤交付內容通過檢查")

    reject()
    entry.symlink_to(saved)
    reject()
    entry.unlink()
    entry.touch(mode=0o755)
    reject()
    entry.unlink()
    saved.rename(entry)
    entry.chmod(0o644)
    reject()
    entry.chmod(0o755)
    (sample / "額外檔案").touch()
    reject()


def check_release(seed, temp):
    drivers = temp / "bin"
    drivers.mkdir()
    for name in ("git", "readelf", "cc", "as", "ld", "sh", "mkdir", "dirname",
                 "mktemp", "cmp", "rm", "rmdir", "cp", "mv"):
        (drivers / name).symlink_to(Path(shutil.which(name)).resolve(strict=True))
    dest = temp / "開發包"
    command = [sys.executable, ROOT / "tools/release.py", "--native", "--seed", seed / "voiles", dest]
    env = {"PATH": str(drivers), "LC_ALL": "C.UTF-8", "PYTHONUTF8": "1"}
    subprocess.run(command, env=env, cwd=temp, check=True, timeout=420)
    filename = NATIVE_NAME + ".tar.xz"
    archive = dest / filename
    sums = dest / "SHA256SUMS"
    contents = archive.read_bytes()
    digest = sha256(contents).hexdigest()
    assert sums.read_text(encoding="utf-8") == f"{digest}  {filename}\n"
    with tarfile.open(archive, "r:xz") as packed:
        expected = FILES | {"SOURCE", "TOOLCHAIN", "使用說明.md", "變更紀錄.md"}
        expected.update(filter(None, output("git", "ls-files", "-z", "--", "examples").split("\0")))
        names = [f"{NATIVE_NAME}/{name}" for name in sorted(expected)]
        assert packed.getnames() == names, packed.getnames()
        for name in expected:
            item = packed.getmember(f"{NATIVE_NAME}/{name}")
            assert item.isfile() and item.size and item.mtime == item.uid == item.gid == 0, name
            assert item.mode == (0o755 if name in EXECUTABLES else 0o644), name
            if name in FILES:
                assert packed.extractfile(item).read() == (seed / name).read_bytes(), name
        assert packed.extractfile(f"{NATIVE_NAME}/SOURCE").read().decode("utf-8").strip() == output("git", "rev-parse", "HEAD")
        packed.extractall(temp / "安裝", filter="data")
    # 由解包後的 CLI 重跑相容性驗收。M8 的隔離根目錄沿用 CI／本機各自的工具。
    cli = temp / "安裝" / NATIVE_NAME / "voiles"
    for suite, args in (("核對P22單檔命令.py", ("--cli",)), ("核對M7現行能力.py", ()), ("核對M8詞數統計.py", ())):
        subprocess.run([sys.executable, ROOT / "tools" / suite, *args, cli],
                       cwd=temp, check=True, timeout=180)
    # 失敗時不可覆寫既有壓縮包與校驗碼。
    again = subprocess.run(command, env=env, cwd=temp, capture_output=True, encoding="utf-8", timeout=30)
    assert again.returncode != 0 and "FileExistsError" in again.stderr, again
    assert archive.read_bytes() == contents
    assert sums.read_text(encoding="utf-8") == f"{digest}  {filename}\n"
    print(f"原生開發包驗收通過，{len(names)} 個封裝成員，含 {len(FILES)} 個工具鏈檔案")


if __name__ == "__main__":
    stage = Path(sys.argv[1]).resolve(strict=True)
    with TemporaryDirectory() as directory:
        check_layout(stage, Path(directory))
        check_release(stage, Path(directory))
