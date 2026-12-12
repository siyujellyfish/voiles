"""區域宣告以宣告身分區分，同名內層不能修改外層的可寫與初始化狀態。"""
from pathlib import Path
import subprocess
import sys
import tempfile

cases = [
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
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory) / 'main.voil'
    for body, valid in cases:
        path.write_text('fn main()->int{\n' + body + '\n}\n', encoding='utf-8')
        results = []
        for compiler in sys.argv[1:]:
            run = subprocess.run([compiler, 'check', path], capture_output=True, encoding='utf-8', timeout=10)
            if run.returncode != int(not valid) or run.stdout or bool(run.stderr) == valid:
                raise AssertionError((body, run))
            results.append(run.stderr)
        if len(set(results)) != 1:
            raise AssertionError((body, results))
