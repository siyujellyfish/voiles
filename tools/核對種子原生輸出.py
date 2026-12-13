"""逐位元組比對普通、公開、宿主及數字核心的 C 輸出，並實際執行普通入口。"""
from pathlib import Path
from tempfile import TemporaryDirectory
import os
import subprocess
import sys

seed, rebuilt = sys.argv[1:]
root = Path(__file__).resolve().parents[1]


def invoke(binary, mode, source, public):
    env = os.environ.copy()
    env.pop('VOILES_PUBLIC_CLI', None)
    if public:
        env['VOILES_PUBLIC_CLI'] = '1'
    result = subprocess.run([binary, mode, source], env=env, capture_output=True, timeout=30)
    if result.returncode or result.stderr or not result.stdout:
        raise AssertionError((source, public, mode, result.stderr.decode('utf-8')))
    return result.stdout


def compare(source, mode='emit-c'):
    for public in (False, True):
        original = invoke(seed, mode, source, public)
        generated = invoke(rebuilt, mode, source, public)
        if generated != original:
            raise AssertionError((source, mode, public, '兩代輸出不同'))
    return original


programs = [
    ('', 'return 6*7'),
    ('', 'try{return 1/0} except EvaluationError{return 42}'),
    ('', 'const value:float=4.2\nreturn 42'),
    ('', 'var s:str="*"\nreturn s[0][0]'),
    ('', 'var a:list[int]=[42]\nreturn a.pop()'),
    ('', 'var a:list[int]=[42]\ntry{return a.pop()} except EvaluationError{return 1}'),
    ('share a:str="*"\nshare b:str="test"\n', 'return a[0][0]'),
    ('struct Empty{}\n', 'return 42'),
    ('struct Pair{var value:int}\nfn read(p:Pair)->int{return p.value}\n',
     'var p:Pair=Pair(value=42)\nreturn read(p.move())'),
    ('struct Box{var s:str="*"\nvar n:int=0\nvar t:str="乙"}\n',
     'var a:Box=Box()\nvar b:Box=a.move()\nreturn b.s[0][0]'),
    ('fn take_text(s:str)->int{return s[0][0]}\n', 'return take_text("*")'),
    ('fn choose(b:bool,x:int)->int{if(b){return x}else{return 0}}\n', 'return choose(true,42)'),
    ('fn make()->list[int]{var a:list[int]=[42]\nreturn a.move()}\n', 'var a:list[int]=make()\nreturn a.pop()'),
    ('fn wrap(x:int)->Optional[int]{return x}\n', 'var x:Optional[int]=wrap(42)\nif(x!=none){return x}\nreturn 0'),
]

with TemporaryDirectory() as directory:
    path = Path(directory) / '來源 "test".voil'
    for prefix, body in programs:
        path.write_text(prefix + 'fn main()->int{\n' + body + '\n}\n', encoding='utf-8')
        output = compare(path)
        if prefix.startswith('share'):
            assert output.index(b'init_0();') < output.index(b'init_1();')
            assert output.rindex(b'release(&local_1);') < output.rindex(b'release(&local_0);')
        if invoke(rebuilt, 'run', path, False) != b'42\n':
            raise AssertionError((prefix, body))

    # 作業系統函式僅於公開入口可用。
    path.write_text('fn main()->int{\nreturn file_len("input.txt")\n}\n', encoding='utf-8')
    original = invoke(seed, 'emit-c', path, True)
    if b'#include "native_os.c"' not in original or original != invoke(rebuilt, 'emit-c', path, True):
        raise AssertionError('作業系統函式庫輸出不符')

    compare(root / 'bootstrap/digits.voil', 'emit-digits-c')
    compare(root / 'bootstrap/compiler.voil')

    digits = (root / 'bootstrap/digits.voil').read_text(encoding='utf-8')
    for source, reason in [
        (digits.replace('fn binary(', 'fn other('), '缺少整數累加函式'),
        (digits.replace('fn hexadecimal(', 'fn other('), '缺少整數累加函式'),
        (digits.replace('var digit:int = 0', 'var digit:int = 0\n    var extra:int = 0'),
         '數字核心需要兩個整數欄位'),
    ]:
        path.write_text(source, encoding='utf-8')
        errors = []
        for binary in (seed, rebuilt):
            run = subprocess.run([binary, 'emit-digits-c', path], capture_output=True,
                                 encoding='utf-8', timeout=15)
            if run.returncode != 1 or run.stdout or reason not in run.stderr:
                raise AssertionError((reason, run.returncode, run.stderr))
            errors.append(run.stderr)
        if errors[0] != errors[1]:
            raise AssertionError(errors)
