"""區域宣告以宣告身分區分，同名內層不能修改外層的可寫與初始化狀態。"""
from pathlib import Path
import subprocess
import sys
import tempfile

cases = [
    ('var n:int\nmatch(1){case 1{n=42} case _{n=0}}\nreturn n', True),
    ('var n:int\nmatch(1){case 1{n=42}}\nreturn n', False),
    ('var n:int\nmatch(true){case true{n=42} case false{return 0}}\nreturn n', True),
    ('var n:int\nmatch(true){case true{n=42} case false{var n:int=1}}\nreturn n', False),
    ('var n:int\ntry{n=42} except EvaluationError{n=1}\nreturn n', True),
    ('var n:int\ntry{n=42} except EvaluationError{var n:int=1}\nreturn n', False),
    ('var n:int\ntry{return 1} except EvaluationError{n=42}\nreturn n', True),
    ('var n:int\nwhile(false){n=42}\nreturn n', False),
    ('var n:int\nif(true){var inner:int\nn=42}else{n=0}\nreturn n', True),
    ('var n:int\nvar m:int\nif(true){n=42}else{m=0}\nreturn n+m', False),
    ('var n:int\nvar m:int\nif(true){n=42\nm=0}else{m=40\nn=2}\nreturn n+m', True),
    ('const x:int=42\nif(true){ var x:int=0\nx=1 }\nreturn x', True),
    ('var x:int=0\nif(true){ const x:int=1 }\nx=42\nreturn x', True),
    ('const x:int=0\nif(true){ var x:int=1 }\nx=42\nreturn x', False),
    ('var x:int=0\nif(true){ const x:int=1\nx=42 }\nreturn x', False),
    ('var x:int=0\nvar x:int=42\nreturn x', False),
    ('var x:bool=true\nconst x:int=42\nreturn x', False),
    ('const b:bool=true\nb=false\nreturn 42', False),
    ('var b:bool\nb=true\nif(b){return 42}else{return 0}', True),
    ('var x:int\nif(true){var x:int=42\nx=1}\nreturn x', False),
    ('var x:int\nif(true){x=42}else{x=41}\nreturn x', True),
    ('var x:int\nif(true){x=42}else{return 1}\nreturn x', True),
    ('var x:int\nif(true){return 42}else{x=1}\nreturn x', True),
    ('var x:int\nif(true){x=42}\nreturn x', False),
    ('var x:int\nif(true){return 42}\nreturn x', False),
]
def verify(path, body, valid):
    results = []
    for compiler in sys.argv[1:]:
        run = subprocess.run([compiler, 'check', path], capture_output=True, encoding='utf-8', timeout=10)
        if run.returncode != int(not valid) or run.stdout or bool(run.stderr) == valid:
            raise AssertionError((body, run))
        results.append(run.stderr)
    if len(set(results)) != 1:
        raise AssertionError((body, results))

with tempfile.TemporaryDirectory() as directory:
    path = Path(directory) / 'main.voil'
    for body, valid in cases:
        path.write_text('fn main()->int{\n' + body + '\n}\n', encoding='utf-8')
        verify(path, body, valid)

    for kind in ('var', 'const', 'share'):
        declaration = f'{kind} s:str="*"\n'
        entry = 'fn main()->int{\n'
        prefix = declaration + entry if kind == 'share' else entry + declaration
        borrowed = 'const a:str=s.borrow()'
        for body, valid in [
            (borrowed, True),
            ('var a:str=s.borrow()', kind != 'const'),
            ('const a:str=s.move()', kind != 'share'),
            (borrowed + '\nconst b:str=a.borrow()', False),
            (borrowed + '\nconst b:str=a.move()', False),
        ]:
            path.write_text(prefix + body + '\nreturn a[0][0]\n}\n', encoding='utf-8')
            verify(path, prefix + body, valid)
