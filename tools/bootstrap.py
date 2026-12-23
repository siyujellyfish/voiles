"""預設建立免 Rust 的原生工具鏈，也可明確選擇 Rust 參考版。每代使用獨立的新目錄。"""
import argparse
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]


def build_native(output, previous=None):
    """上一代可指定整個目錄，或沿用 build 回傳的 voiles 路徑。"""
    command = ["sh", ROOT / "tools/bootstrap-cli.sh"]
    if previous is not None:
        previous = previous.resolve(strict=True)
        if previous.is_file() and previous.name == "voiles":
            previous = previous.parent
        if not previous.is_dir():
            raise ValueError("原生上代須為工具鏈目錄或該目錄的 voiles")
        for tool in ("compiler", "lexer"):
            path = previous / tool
            if not path.is_file() or not os.access(path, os.X_OK):
                raise ValueError(f"原生上代缺少可執行的 {tool}")
        command.extend(["--from", previous])
    # 目的地須由建置腳本獨占建立。保留最後一段路徑，避免跟隨懸空連結。
    output = output.absolute()
    subprocess.run([*command, output], cwd=ROOT, check=True)
    return output / "voiles"


def build(output, previous=None, *, standalone=False, native=None):
    """一般建置預設原生。保留明示 native=False 及既有單檔發行介面。"""
    if native is None:
        native = not standalone
    if not native:
        return build_reference(output, previous, standalone=standalone)
    if standalone:
        raise ValueError("原生工具鏈須保留同目錄的編譯器及執行期")
    return build_native(output, previous)


def build_reference(output, previous=None, *, standalone=False):
    """P28 自舉基準與 P30 單檔發行專用的 Rust 建置路徑。"""
    output = output.absolute()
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
    parser.add_argument("--previous", type=Path, help="上一代 voiles，原生模式也可指定整個目錄")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--native", action="store_true", help="使用系統 cc 建置免 Rust 的原生工具鏈（預設）")
    mode.add_argument("--reference", action="store_true", help="使用 rustc 建置 Rust 參考版")
    args = parser.parse_args()
    try:
        build(args.output, args.previous.resolve(strict=True) if args.previous else None, native=not args.reference)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"建置失敗：{error}\n")
