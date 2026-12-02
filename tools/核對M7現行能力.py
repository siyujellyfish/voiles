"""以現行 CLI 重跑 P31 原始案例，並獨立核對凍結的舊單檔入口。"""
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from m7_public_cases import verify, public_matrix_value


cli = Path(sys.argv[1]).resolve(strict=True)
matrix = Path(__file__).resolve().parents[1] / "tests" / "m7" / "preview1.json"
cases = json.loads(matrix.read_text(encoding="utf-8"))
with TemporaryDirectory() as directory:
    guard = Path(directory) / "rustc"
    guard.write_text("#!/bin/sh\nexit 97\n", encoding="utf-8")
    guard.chmod(0o755)
    os.environ["PATH"] = directory + os.pathsep + os.environ["PATH"]
    path = Path(directory) / "main.voil"
    for case in cases:
        path.write_text(case["source"], encoding="utf-8")
        result = subprocess.run([cli, path], encoding="utf-8", capture_output=True, timeout=30)
        expected = case["legacy"]
        assert result.returncode == (0 if expected else 1), (case["id"],result)
        assert not result.stdout and bool(result.stderr) != expected, (case["id"],result)
        value = public_matrix_value(case)
        assert value is not None, case["id"]
        verify(cli, [(case["source"],value)])
        print(case["id"], "通過")
