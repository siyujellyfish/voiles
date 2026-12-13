"""對照兩代命令分派、公開標準函式與錯誤時的輸出。"""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

seed, compiler = (Path(p).resolve(strict=True) for p in sys.argv[1:])
env = dict(os.environ, VOILES_PUBLIC_CLI='1')


def run(binary, *args):
    p = subprocess.run([binary, *args], capture_output=True, timeout=30, env=env, cwd=directory)
    return p.returncode, p.stdout, p.stderr


def compare(args, code):
    old, new = (run(binary, *args) for binary in (seed, compiler))
    if old != new or new[0] != code or bool(new[2]) != bool(code) or (code and new[1]):
        raise AssertionError((args, old[0], old[2], new[0], new[2]))
    return new[1]


with TemporaryDirectory() as directory:
    source = Path(directory) / 'main.voil'
    source.write_text('fn main()->int{return 42}\n', encoding='utf-8')
    for args in [[], ['--bad'], ['check', 'bad.txt'], ['check', source, '--tokens', 'none'],
                 ['build', source, '--', 'out'], ['pack', source, '-o'],
                 ['run', source, 'extra'], ['emit-c', source, '-o', 'out'],
                 ['emit-rust', source, '--tokens'], ['test', directory, 'extra']]:
        compare(args, 2)
    for args in [[source], ['check', source], ['check-single', source]]:
        if compare(args, 0):
            raise AssertionError(args)
    for args in [['--version'], ['--help'], ['emit-c', source]]:
        if not compare(args, 0):
            raise AssertionError(args)

    for body in [
        'return argc()', 'return stdout(arg(0))', 'return stderr("x")',
        'return file_len(path_join("a","b"))', 'return file_byte("a",1+2)',
        'return write_utf8("a",read_utf8("b"))',
        'return write_bytes("a")', 'return write_bytes("a",1,2,3)',
        'return process_run("tool")', 'return process_run("tool","one","two")',
        'var a:list[int]=read_bytes("a")\nreturn len(a)',
        'var s:str="x"\nreturn write_utf8(s,s)',
    ]:
        source.write_text('fn main()->int{\n' + body + '\n}\n', encoding='utf-8')
        if not compare(['emit-c', source], 0):
            raise AssertionError(body)

    for expr, reason in [('argc(1)', '過多'), ('arg()', '缺少'), ('file_byte("a")', '缺少'),
                         ('write_utf8("a","b",1)', '過多'), ('write_bytes()', '缺少'),
                         ('process_run()', '缺少'), ('stdout()', '缺少')]:
        body = 'var s:str=arg()\nreturn 0' if expr == 'arg()' else 'return ' + expr
        source.write_text('fn main()->int{\n' + body + '\n}\n', encoding='utf-8')
        compare(['emit-c', source], 1)
        if reason.encode('utf-8') not in run(compiler, 'check', source)[2]:
            raise AssertionError(expr)

    for program, args in [
        ('fn main()->int{return argc()+40}', ['--', 'a', 'b']),
        ('fn main()->int{return process_run("/bin/sh","-c","exit 42")}', []),
        ('fn main()->int{return argc()}\nfn argc()->int{return 42}', []),
        ('fn main()->int{\nwrite_bytes("a",40,42)\nreturn file_byte("a",1)\n}', []),
        ('fn main()->int{\nwrite_bytes("a")\nreturn file_len("a")+42\n}', []),
    ]:
        source.write_text(program + '\n', encoding='utf-8')
        compare(['emit-c', source], 0)
        result = run(compiler, 'run', source, *args)
        if result != (0, b'42\n', b''):
            raise AssertionError((program, result))
