"""以現有公開案例重測不含 rustc 的建置環境。"""
import hashlib
import os
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
from collections import Counter
from tempfile import TemporaryDirectory
from unittest.mock import patch

import m7_public_cases


SUITES = ("M7例外", "M7十進位", "M7字串", "M7容器", "M7格式化",
          "M7直接等待", "M7結構", "公開語言缺口")


def sources(cli):
    cases = {}
    for suite in SUITES:
        def collect(_, rows, modules=None):
            for program, expected in rows:
                key = program, tuple(sorted((modules or {}).items()))
                previous, _ = cases.setdefault(key, (expected, suite))
                if previous != expected:
                    raise ValueError(f"{suite} 的重複來源預期值不同")

        with patch.object(m7_public_cases, "verify", collect), patch.object(sys, "argv", ["", str(cli)]):
            runpy.run_path(str(Path(__file__).with_name(f"核對{suite}.py")))
    return cases


def invoke(args, env):
    result = subprocess.run(args, env=env, capture_output=True, encoding="utf-8", timeout=60)
    return result.returncode, result.stdout, result.stderr


def measure(cli, source, expected, env):
    reference = invoke([cli, "run", source], env)
    executable = source.with_name("app")
    built = invoke([cli, "build", source, "-o", executable], env)
    if expected == "reject":
        assert reference[0] == 1 and not reference[1] and reference[2], reference
        assert built == reference and not executable.exists(), built
        return "靜態拒絕"
    if expected == "runtime":
        assert reference[0] == 1 and not reference[1] and "main.voil:" in reference[2], reference
        wanted = reference
    else:
        assert reference == (0, f"{expected}\n", ""), reference
        wanted = (expected % 256, "", "")
    if built[0] == 1 and not built[1] and "無法啟動 rustc" in built[2] and not executable.exists():
        return "需相容後端"
    assert built == (0, "", ""), built
    actual = invoke([executable], env)
    assert actual == wanted, (actual, wanted)
    packed = source.with_name("packed")
    assert invoke([cli, "pack", source, "-o", packed], env) == (0, "", "")
    assert invoke([packed], env) == wanted
    return "原生一致"


def main():
    cli = Path(sys.argv[1]).resolve(strict=True)
    cases = sources(cli)
    counts = Counter()
    with TemporaryDirectory() as tmp:
        root = Path(tmp)
        drivers = root / "bin"
        drivers.mkdir()
        for name in ("cc", "as", "ld"):
            (drivers / name).symlink_to(Path(shutil.which(name)).resolve())
        env = dict(os.environ, PATH=str(drivers))
        for (program, modules), (expected, suite) in cases.items():
            with TemporaryDirectory(dir=root) as work:
                source = Path(work) / "main.voil"
                source.write_text(program, encoding="utf-8")
                for name, code in modules:
                    (source.parent / name).write_text(code, encoding="utf-8")
                outcome = measure(cli, source, expected, env)
                identity = hashlib.sha256(repr((program, modules)).encode("utf-8")).hexdigest()[:12]
                print(suite, identity, outcome, flush=True)
                counts[outcome] += 1
    print(dict(counts), flush=True)
    if counts["需相容後端"]:
        raise SystemExit("公開矩陣有來源仍依賴 rustc")


if __name__ == "__main__":
    main()
