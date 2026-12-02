"""以四個公開入口驗證完整來源，並執行原生及封裝產物。"""
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


def verify(cli, cases, modules=None):
    with TemporaryDirectory() as temporary:
        root = Path(temporary)
        for name, source in (modules or {}).items():
            (root / name).write_text(source, encoding="utf-8")
        for i, (program, expected) in enumerate(cases):
            source = root / "main.voil"
            source.write_text(program, encoding="utf-8")
            reference = None
            for mode in ["check", "run", "build", "pack"]:
                exe = root / f"{mode}{i}"
                args = [cli, mode, source] + (["-o", exe] if mode in ["build", "pack"] else [])
                result = subprocess.run(args, capture_output=True, encoding="utf-8", timeout=60)
                if expected == "reject":
                    assert result.returncode == 1 and result.stderr and not result.stdout and not exe.exists(), (program, result)
                    if reference is None:
                        reference = result.stderr
                    else:
                        assert result.stderr == reference, (program, mode, result)
                    continue
                if mode == "run" and expected == "runtime":
                    assert result.returncode == 1 and not result.stdout and "main.voil:" in result.stderr, (program, result)
                    reference = result.stderr
                    continue
                assert result.returncode == 0 and not result.stderr, (program, result)
                if mode != "run":
                    assert not result.stdout, (program, mode, result)
                if mode == "run":
                    assert result.stdout == f"{expected}\n", result
                if mode in ["build", "pack"]:
                    process = subprocess.run([exe], capture_output=True, encoding="utf-8", timeout=30)
                    assert not process.stdout, (program, mode, process)
                    assert (process.returncode, process.stderr) == (
                        (1, reference) if expected == "runtime" else (expected % 256, "")), (program, process)


PUBLIC_UPDATES = {
    "借用衝突": "reject",
    "回傳型別錯誤": "reject",
    "Optional元素": 2,
    "字串插值": 0,
    "例外": "reject",  # 原始案例缺少具名 except，合法形式另有四入口測試。
    "命令列與檔案": 0,
}


def public_matrix_value(case):
    return PUBLIC_UPDATES.get(case["id"], case["value"])
