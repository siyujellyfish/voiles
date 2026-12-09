"""以 Rust 種子或上一代 voiles 編出下一代工具鏈。每代使用獨立的新目錄。"""
import argparse
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]


def build(output, previous=None, *, standalone=False):
    output = output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    try:
        with TemporaryDirectory(dir=output) as scratch:
            staging = Path(scratch)
            compile_stage(staging, previous, standalone)
            for name in ["digits.rs", "compiler.rs", "libvoiles_core.rlib", "voiles"]:
                if (staging / name).exists():
                    (staging / name).rename(output / name)
    except BaseException:
        # 目錄由本次操作獨占建立；只清理由本次建置發布的產物。
        for name in ["digits.rs", "compiler.rs", "libvoiles_core.rlib", "voiles"]:
            (output / name).unlink(missing_ok=True)
        output.rmdir()
        raise
    return output / "voiles"


def compile_stage(output, previous, standalone):
    flags = ["rustc", "--edition=2021", "-C", "strip=debuginfo",
             "--remap-path-prefix", f"{ROOT}=/voiles",
             "--remap-path-prefix", f"{output}=/voiles-stage"]
    if standalone:
        flags.extend(["-C", "target-feature=+crt-static", "--target", "x86_64-unknown-linux-gnu"])
    env = os.environ.copy()
    kernel = []
    if previous:
        compiler_source = output / "compiler.rs"
        compiler_input = ROOT / "bootstrap/compiler.voil"
        scanner_input = ROOT / "bootstrap/lexer/main.voil"
        token_file = output / "compiler.tokens"
        abi = subprocess.run([previous, "--bootstrap-abi"], capture_output=True, encoding="utf-8")
        if abi.returncode == 0 and abi.stdout.strip() == "native-scanner-v1":
            scanner = output / "scanner"
            subprocess.run([previous, "bootstrap-build", scanner_input, "-o", scanner],
                           cwd=ROOT, check=True)
            with token_file.open("w", encoding="utf-8") as tokens:
                subprocess.run([scanner, compiler_input, "--compact"], cwd=ROOT, stdout=tokens, check=True)
        elif abi.returncode == 2:
            rows = subprocess.check_output([previous, "bootstrap-run", scanner_input,
                                            "--", compiler_input, "--compact"], cwd=ROOT, encoding="utf-8")
            stream, status = rows.rsplit("\n", 2)[:2]
            if status != "0":
                raise ValueError("自舉掃描器未成功返回")
            token_file.write_text(stream + "\n", encoding="utf-8")
        else:
            raise ValueError(f"無法辨識前一代的自舉 ABI：{abi.stdout} {abi.stderr}")
        compiled = subprocess.check_output([previous, "bootstrap-compiler", compiler_input,
                                            "--tokens", token_file],
                                            cwd=ROOT, encoding="utf-8")
        compiler_source.write_text(compiled, encoding="utf-8")
        env["VOILES_COMPILER_RS"] = str(compiler_source)
        generated = subprocess.check_output([previous, "bootstrap-digits", ROOT / "bootstrap/digits.voil"],
                                            cwd=ROOT, encoding="utf-8")
        source = output / "digits.rs"
        source.write_text(generated, encoding="utf-8")
        kernel = ["--cfg", "voiles_bootstrap"]
        env["VOILES_DIGITS_RS"] = str(source)
    else:
        seed_dir = output / "stage0"
        subprocess.run(["sh", ROOT / "tools/bootstrap-stage0.sh", seed_dir], check=True)
        compiler_source = output / "compiler.rs"
        compiler_input = ROOT / "bootstrap/compiler.voil"
        token_file = output / "compiler.tokens"
        with token_file.open("w", encoding="utf-8") as tokens:
            subprocess.run([seed_dir / "lexer", compiler_input, "--compact"], stdout=tokens, check=True)
        with compiler_source.open("w", encoding="utf-8") as generated:
            subprocess.run([seed_dir / "compiler", "emit-rust", compiler_input, "--tokens", token_file],
                           stdout=generated, check=True)
        env["VOILES_COMPILER_RS"] = str(compiler_source)
        kernel = ["--cfg", "voiles_source_seed"]
    lib = output / "libvoiles_core.rlib"
    subprocess.run([*flags, "--crate-name", "voiles_core", "--crate-type", "rlib", *kernel,
                    "src/lib.rs", "-o", lib], cwd=ROOT, env=env, check=True)
    cli = output / "voiles"
    subprocess.run([*flags, "--crate-name", "voiles", "--extern", f"voiles_core={lib}",
                    "src/main.rs", "-o", cli], cwd=ROOT, check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--previous", type=Path)
    args = parser.parse_args()
    build(args.output, args.previous.resolve(strict=True) if args.previous else None)
