"""比較完整公開 CLI 與 C 原始碼種子；差異不是驗收通過。"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

from 核對免Rust廣域矩陣 import sources


def invoke(args, root, env):
    try:
        p = subprocess.run(args, cwd=root, env=env, capture_output=True,
                           encoding="utf-8", timeout=60)
    except subprocess.TimeoutExpired:
        return (None, "", "逾時")
    except UnicodeDecodeError:
        return (None, "", "輸出不是有效 UTF-8")
    # 保留來源檔、行、列與原始診斷，只移除臨時根目錄。
    prefix = str(root) + "/"
    return (p.returncode, p.stdout.replace(prefix, ""), p.stderr.replace(prefix, ""))


def rejected(result):
    return result[0] == 1 and not result[1] and bool(result[2])


def classify_check(expected, reference, seed):
    if expected == "reject":
        if not rejected(reference):
            raise RuntimeError(f"公開反例基準失效：{reference!r}")
        if seed[0] == 0:
            return "反例誤接受"
        if not rejected(seed):
            return "檢查異常"
        return "靜態拒絕一致" if seed == reference else "拒絕診斷不同"
    if reference != (0, "", ""):
        raise RuntimeError(f"公開正例基準失效：{reference!r}")
    if seed == reference:
        return "檢查接受一致"
    if rejected(seed):
        return "正例遭拒絕"
    return "檢查異常"


def inspect(reference, seed, source, expected, env, all_modes):
    root = source.parent

    def call(cli, mode, exe=None):
        args = [cli, mode, source]
        if exe is not None:
            args += ["-o", exe]
        return invoke(args, root, env)

    baseline = call(reference, "check")
    actual = call(seed, "check")
    status = classify_check(expected, baseline, actual)
    detail = {"reference_check": baseline, "seed_check": actual}
    if not all_modes or status not in (
        "檢查接受一致", "靜態拒絕一致", "拒絕診斷不同"
    ):
        return status, detail
    if expected == "reject":
        equal = status == "靜態拒絕一致"
        for mode in ("run", "build", "pack"):
            exe = root / ("seed-" + mode) if mode != "run" else None
            got = call(seed, mode, exe)
            detail["seed_" + mode] = got
            if not rejected(got) or (exe is not None and exe.exists()):
                return "反例入口不一致", detail
            equal = equal and got == baseline
        return ("四入口靜態拒絕一致" if equal else "拒絕診斷不同"), detail

    ref_run = call(reference, "run")
    detail["reference_run"] = ref_run
    if expected == "runtime":
        if not rejected(ref_run):
            raise RuntimeError(f"公開執行期反例基準失效：{ref_run!r}")
        wanted = ref_run
    else:
        if ref_run != (0, f"{expected}\n", ""):
            raise RuntimeError(f"公開執行結果基準失效：{ref_run!r}")
        wanted = (expected % 256, "", "")
    seed_run = call(seed, "run")
    detail["seed_run"] = seed_run
    if seed_run != ref_run:
        return "執行結果或診斷不同", detail
    for mode in ("build", "pack"):
        exe = root / ("seed-" + mode)
        built = call(seed, mode, exe)
        detail["seed_" + mode] = built
        if built != (0, "", "") or not exe.is_file():
            return mode + " 建置落差", detail
        executed = invoke([exe], root, env)
        detail["product_" + mode] = executed
        if executed != wanted:
            return mode + " 產物落差", detail
    return "四入口及原生結果一致", detail


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="完整公開 CLI")
    parser.add_argument("seed", type=Path, help="C 原始碼種子 compiler")
    parser.add_argument("--all-modes", action="store_true",
                        help="另執行 run、build、pack 及兩種實體產物")
    parser.add_argument("--strict", action="store_true",
                        help="只允許四入口與診斷一致，須搭配 --all-modes")
    args = parser.parse_args()
    if args.strict and not args.all_modes:
        parser.error("--strict 必須搭配 --all-modes")
    reference = args.reference.resolve(strict=True)
    seed = args.seed.resolve(strict=True)
    cases = sources(reference)
    if not cases:
        raise RuntimeError("公開案例集合不可為空")
    counts = Counter()
    with TemporaryDirectory() as temporary:
        root = Path(temporary)
        drivers = root / "bin"
        drivers.mkdir()
        for name in ("cc", "as", "ld"):
            driver = shutil.which(name)
            if not driver:
                raise RuntimeError(f"缺少系統工具 {name}")
            (drivers / name).symlink_to(Path(driver).resolve())
        env = {"PATH": str(drivers), "LC_ALL": "C.UTF-8", "TMPDIR": str(root)}
        for (program, modules), (expected, suite) in cases.items():
            with TemporaryDirectory(dir=root) as work:
                source = Path(work) / "main.voil"
                source.write_text(program, encoding="utf-8")
                for name, code in modules:
                    target = source.parent / name
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_text(code, encoding="utf-8")
                outcome, detail = inspect(reference, seed, source, expected, env, args.all_modes)
                identity = hashlib.sha256(repr((program, modules)).encode("utf-8")).hexdigest()[:12]
                counts[outcome] += 1
                print(json.dumps({"suite": suite, "id": identity, "expected": expected,
                                  "outcome": outcome, "detail": detail},
                                 ensure_ascii=False), flush=True)
    print(json.dumps({"mode": "all" if args.all_modes else "check", "total": len(cases),
                      "counts": dict(counts)}, ensure_ascii=False), flush=True)
    if args.strict and counts["四入口靜態拒絕一致"] + counts["四入口及原生結果一致"] != len(cases):
        raise SystemExit("種子仍有公開來源差距")


if __name__ == "__main__":
    main()
