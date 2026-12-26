"""不提供 rustc，實測兩代封裝、完整交付清單與缺件拒絕。"""
from hashlib import sha256
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
from tempfile import TemporaryDirectory

from native_delivery import EXECUTABLES, FILES, delivery
from release import NATIVE_NAME, ROOT, VERSION, output, verify_delivery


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
    command = [sys.executable, ROOT / "tools/release.py", "--seed", seed / "voiles", dest]
    env = {"PATH": str(drivers), "LC_ALL": "C.UTF-8", "PYTHONUTF8": "1"}
    conflict = subprocess.run([*command, "--reference", "--native"], env=env, cwd=temp,
                              capture_output=True, timeout=30)
    assert conflict.returncode == 2 and not dest.exists(), conflict
    subprocess.run(command, env=env, cwd=temp, check=True, timeout=420)
    filename = NATIVE_NAME + ".tar.xz"
    archive = dest / filename
    sums = dest / "SHA256SUMS"
    contents = archive.read_bytes()
    digest = sha256(contents).hexdigest()
    assert sums.read_text(encoding="utf-8") == f"{digest}  {filename}\n"
    # 僅以獨立副本模擬兩種損壞，正式驗收包不作改寫。
    damaged = temp / "損壞副本"
    damaged.mkdir()
    for data, manifest in ((contents[:-1], sums.read_bytes()), (contents, b"")):
        (damaged / filename).write_bytes(data)
        (damaged / "SHA256SUMS").write_bytes(manifest)
        try:
            verify_delivery(damaged, filename, digest)
        except RuntimeError:
            continue
        raise AssertionError("損壞的壓縮包或校驗碼通過驗收")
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
        for name, source in (("使用說明.md", "release/原生工具鏈.md"), ("變更紀錄.md", "release/變更紀錄.md"),
                             ("Unicode-License.txt", "src/Unicode-License.txt")):
            assert packed.extractfile(f"{NATIVE_NAME}/{name}").read() == (ROOT / source).read_bytes(), name
        toolchain = packed.extractfile(f"{NATIVE_NAME}/TOOLCHAIN").read().decode("utf-8")
        assert toolchain.splitlines() == [output(tool, "--version").splitlines()[0] for tool in ("cc", "ld")]
        packed.extractall(temp / "安裝", filter="data")
    # 由解包後的 CLI 重跑相容性驗收。M8 的隔離根目錄沿用 CI／本機各自的工具。
    moved = (temp / "安裝" / NATIVE_NAME).rename(temp / "已搬移 工具鏈")
    cli = moved / "voiles"
    version = subprocess.run([cli, "--version"], env=env, cwd=temp, check=True,
                             capture_output=True, encoding="utf-8", timeout=30)
    assert (version.stdout, version.stderr) == (f"voiles {VERSION}\n", ""), version
    # 實測只帶交付包和同版來源就能重建，並核對全部工具與執行期。
    rebuilt = temp / "重建工具鏈"
    subprocess.run(["sh", ROOT / "tools/bootstrap-cli.sh", "--from", moved, rebuilt],
                   env=env, cwd=temp, check=True, timeout=240)
    assert delivery(rebuilt) == delivery(seed), "搬移後重建的工具鏈不一致"
    for suite, args in (("核對P22單檔命令.py", ("--cli",)), ("核對M7現行能力.py", ()), ("核對M8詞數統計.py", ())):
        subprocess.run([sys.executable, ROOT / "tools" / suite, *args, cli],
                       cwd=temp, check=True, timeout=180)
    # 失敗時不可覆寫既有壓縮包與校驗碼。
    again = subprocess.run([*command, "--native"], env=env, cwd=temp, capture_output=True, encoding="utf-8", timeout=30)
    assert again.returncode != 0 and "FileExistsError" in again.stderr, again
    assert archive.read_bytes() == contents
    assert sums.read_text(encoding="utf-8") == f"{digest}  {filename}\n"
    print(f"原生開發包驗收通過，{len(names)} 個封裝成員，含 {len(FILES)} 個工具鏈檔案")


if __name__ == "__main__":
    stage = Path(sys.argv[1]).resolve(strict=True)
    with TemporaryDirectory() as directory:
        check_layout(stage, Path(directory))
        check_release(stage, Path(directory))
