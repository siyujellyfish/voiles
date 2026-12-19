"""逐位元組核對長語句區塊、分支證明與實際產碼座標。"""
import filecmp
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

first, rebuilt, lexer = sys.argv[1:]
public = dict(os.environ, VOILES_PUBLIC_CLI='1')
native = dict(os.environ)
native.pop('VOILES_PUBLIC_CLI', None)


def emit(binary, destination, env, *args):
    with destination.open('w', encoding='utf-8') as stream:
        result = subprocess.run([binary, 'emit-c', path, *args], env=env, stdout=stream,
                                stderr=subprocess.PIPE, encoding='utf-8', timeout=90)
    return result.returncode, result.stderr


def verify(body, *, valid=True, run=False, env=public, tokens=True, newline='\n'):
    source = 'fn main()->int{\n' + body + '\n}\n'
    path.write_text(source.replace('\n', newline), encoding='utf-8')
    result = emit(first, expected, env)
    code, error = result
    if code != int(not valid) or bool(error) == valid or bool(expected.stat().st_size) != valid:
        raise AssertionError((body[-120:], result))
    cases = [(rebuilt, ())]
    if tokens:
        with rows.open('w', encoding='utf-8') as output:
            subprocess.run([lexer, path, '--compact'], stdout=output, check=True, timeout=45)
        cases.extend((program, ('--tokens', rows)) for program in (first, rebuilt))
    for program, args in cases:
        actual_result = emit(program, actual, env, *args)
        filecmp.clear_cache()
        if actual_result != result or not filecmp.cmp(expected, actual, shallow=False):
            raise AssertionError((body[-120:], program, args, actual_result, result))
    if run:
        r = subprocess.run([rebuilt, 'run', path], env=public, capture_output=True,
                           encoding='utf-8', timeout=60)
        if (r.returncode, r.stdout, r.stderr) != (0, '42\n', ''):
            raise AssertionError((body[-120:], r.returncode, r.stdout, r.stderr[:180]))


with tempfile.TemporaryDirectory() as work:
    folder = Path(work)
    path, rows = folder / 'main.voil', folder / 'rows'
    expected, actual = folder / 'initial.c', folder / 'rebuilt.c'
    decl = 'var n:int=0\nvar x:Optional[int]=42\n'
    for n in (2047, 2048, 2049, 4097):
        repeated = 'n=1\n' * n
        verify('var n:int=0\n' + repeated + 'return n+41', run=n == 2048)
        verify(decl + 'if(true){\n' + repeated + 'return n+41}\nreturn 1', run=n == 2049)
        verify(decl + 'while(n==0){\n' + repeated + 'break}\nreturn n+41', run=n == 2048)
        verify(decl + 'if(x!=none){\n' + repeated + 'if(x is int){return x}}\nreturn 0', valid=False)
        verify(decl + 'if(true){\n' + repeated + 'n=true}\nreturn 0', valid=False)
    # 旗標恰好是第一段的末項。先前分段不得重複宣告，也不能清掉下一項的證明。
    verify(decl + 'if(true){\n' + 'n=1\n' * 2047 + 'const ready:bool=x!=none\n'
           'if(ready){return x}}\nreturn 0', run=True)
    for mutable in ('const', 'var'):
        for op in ('==', '!='):
            for inverse in (False, True):
                condition = 'not ready' if inverse else 'ready'
                arm = 'return x' if (op == '!=') != inverse else 'return 1'
                other = 'return 1' if arm == 'return x' else 'return x'
                verify(decl + f'{mutable} ready:bool=x{op}none\n# 緊鄰\n'
                       f'if({condition}){{{arm}}}else{{{other}}}\nreturn 0', run=True)
    for body in [
        'var x:Optional[int,bool]=42\nif(x!=none){if(x is bool){return 1}else if(x is int){return x}}',
        'var x:Optional[bool]=true\nif(x!=none){if(x is bool){return 42}}',
        'var x:Optional[str]="*"\nif(x!=none){if(x is str){return x[0][0]}}',
        'var x:Optional[float]=1.0\nif(x!=none){if(x is float){return 42}}',
        'var x:Optional[float]=1.0\nif(x!=none){if(x!=2.0){return 42}}',
        'var x:Optional[int]=none\nconst empty:bool=x==none\nif(empty){return 42}',
    ]:
        verify(body + '\nreturn 0', run=True)
    for body in [
        'const f:bool=x!=none\nx=none\nif(f){return x}',
        'const f:bool=x!=none\nif(f and true){return x}',
        'var f:bool=x!=none\nf=true\nif(f){return x}',
        'var y:Optional[int]=x.move()\nconst f:bool=x!=none',
        'if(x!=none){if(x is str){return 1}}',
        'if(x!=none){if(x is int and true){return x}}',
        'if(x!=none){x=none\nif(x is int){return x}}',
        'var y:Optional[int]=42\nif(x!=none){if(y is int){return y}}',
        'var y:Optional[float]=1.0\nif(y!=none){if(y!=false){return 1}}',
    ]:
        for env in (public, native):
            verify(decl + body + '\nreturn 0', valid=False, env=env)

    # 公開路徑標在語句起點。非公開運算子按後序輸出，乘法先於左邊的加法。
    for newline in ('\n', '\r', '\r\n'):
        body = 'var n:int=0\n#' + '甲' * 2731 + '\n  n=1+(2*3)-4\nreturn n+39'
        verify(body, newline=newline)
        sites = re.findall(r'^#define SEED_SITE .*?:(\d+:\d+)"', expected.read_text(encoding='utf-8'), re.M)
        assert sites == ['2:1', '4:3', '5:1'], sites
        verify(body, env=native, newline=newline)
        sites = re.findall(r'seed_site="[^"]*?:(\d+:\d+)"', expected.read_text(encoding='utf-8'))
        assert sites == ['4:9', '4:6', '4:12', '5:9'], sites

    # 跨越各自原有步數預算。只產碼，避免要求 cc 編譯百萬行的單一函式。
    verify('if(true){\nvar n:int=0\n' + 'n=1\n' * 250001 + 'return n+41}\nreturn 1', tokens=False)
    verify('var n:int=0\n' + 'n=1\n' * 500001 + 'return n+41', tokens=False)
