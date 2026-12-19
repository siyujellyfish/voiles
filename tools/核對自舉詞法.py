"""從四個公開入口比對自舉來源的每個記號與原始位元組範圍。"""
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

root = Path(__file__).resolve().parents[1]
cli = Path(sys.argv[1]).resolve(strict=True)
entry = root / "bootstrap/lexer/main.voil"


def run(*args):
    result = subprocess.run(args, capture_output=True, timeout=90)
    if result.returncode:
        raise AssertionError((args, result.returncode, result.stderr.decode("utf-8", errors="replace")))
    return result.stdout


with TemporaryDirectory() as directory:
    output = Path(directory)
    oracle = output / "oracle"
    run("rustc", "--edition=2021", root / "tests/rust/bootstrap_tokens.rs",
        "--extern", f"voiles_core={cli.parent / 'libvoiles_core.rlib'}", "-o", oracle)
    run(cli, "check", entry)
    programs = []
    for mode in ("build", "pack"):
        exe = output / mode
        run(cli, mode, entry, "-o", exe)
        programs.append(exe)
    scanner = output / "bootstrap-scanner"
    run(cli, "bootstrap-build", entry, "-o", scanner)
    corpus = [root / "bootstrap/compiler.voil"]
    for index, data in enumerate((b'""""""fn"""( # } \r\n"" )"""name\r',
                                 '"""甲\n乙"""42""" # "" x"""'.encode("utf-8"),
                                 b'/09: @AZ[\\]^_`az{|}~ 0a 9Z _9 A0 fn0 a00 1234567890 ->',
                                 b'fn if is or and for not try var else none true async break const false '
                                 b'share while except import return struct continue _fn if0 AND and_ continuex',
                                 b'#fn ( }\r\n"#" # " \rname#tail', b"", b"fn abc()->int{ return 42 }",
                                 'a\r\n(\nb\r)\r甲'.encode("utf-8"),
                                 b'\xffa\xc0\xaf', b'"a\\\\" "b\\"c"')):
        path = output / str(index)
        path.write_bytes(data)
        corpus.append(path)
    for path in corpus:
        expected = run(oracle, path)
        arguments = [path]
        if path == corpus[0]:
            expected = b"".join(row for row in expected.splitlines(keepends=True)
                                if not row.startswith(b"7 "))
            arguments.append("--compact")
        command = "bootstrap-run" if path == corpus[0] else "run"
        assert run(cli, command, entry, "--", *arguments) == expected + b"0\n", path
        assert run(scanner, *arguments) == expected, path
        if path != corpus[0]:
            for exe in programs:
                assert run(exe, *arguments) == expected, (exe, path)

    # 與正式 lexer 對照後，再驗證自舉宿主只接受完整的註解間隙。
    commented = output / "commented.voil"
    commented.write_text('#fn ( }\r\n"""fn \r\n( } #"""' + corpus[0].read_text(encoding="utf-8") + "\n# end",
                         encoding="utf-8")
    rows = run(scanner, commented, "--compact").decode("utf-8")
    token_file = output / "commented.tokens"
    token_file.write_text(rows, encoding="utf-8")
    assert run(cli, "bootstrap-compiler", commented, "--tokens", token_file) == run(
        cli, "bootstrap-compiler", commented)
    for bad in ("1 1 3\n" + rows, "1 12 14\n" + rows, "4 9 11\n" + rows, rows.split("\n", 1)[1]):
        token_file.write_text(bad, encoding="utf-8")
        result = subprocess.run([cli, "bootstrap-compiler", commented, "--tokens", token_file],
                                capture_output=True, encoding="utf-8", timeout=90)
        assert result.returncode == 1 and not result.stdout and "自舉記號資料無效" in result.stderr, result
