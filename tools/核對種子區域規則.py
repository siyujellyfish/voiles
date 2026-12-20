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
def verify(path, body, valid, mode='check', *, error=None):
    results = []
    for compiler in sys.argv[1:]:
        run = subprocess.run([compiler, mode, path], capture_output=True, encoding='utf-8', timeout=10)
        if run.returncode != int(not valid) or run.stdout or bool(run.stderr) == valid:
            raise AssertionError((body, run))
        if error is not None and run.stderr != f'{path}:{error}\n':
            raise AssertionError((body, run.stderr, error))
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

    for body, valid in [
        ('var x:float\nx=4.2\nvar y:float=x\nreturn 42', True),
        ('var x:float\nvar y:float=x\nreturn 42', False),
        ('const x:float=4.2\nx=0.0\nreturn 42', False),
        ('var x:float=4.2\nvar x:float=0.0\nreturn 42', False),
        ('var b:bool\nif(true){b=true}else{b=false}\nif(b){return 42}else{return 0}', True),
        ('var b:bool\nif(true){b=true}\nif(b){return 42}else{return 0}', False),
        ('var b:bool=true\nb=false\nreturn 42', True),
        ('var b:bool=true\nb==false\nreturn 42', False),
        ('var x:Optional[int]=42\nvar x:Optional[int]=none\nreturn 0', False),
        ('const x:Optional[int]=42\nconst b:bool=x!=none\nif(b){return x}\nreturn 0', True),
        ('var x:Optional[int]=42\nvar b:bool=x==none\nif(not b){return x}\nreturn 0', True),
        ('var x:Optional[int]=42\nvar b:bool=x!=none\nb=false\nif(b){return x}\nreturn 0', False),
        ('var x:Optional[int]=42\nvar y:Optional[int]=x.move()\nconst b:bool=x!=none\nreturn 0', False),
        ('var x:Optional[int]=42\nvar b:bool=true\nvar b:bool=x!=none\nreturn 0', False),
        ('var x:Optional[int]=42\nconst b:bool=x!=none\nif(not false){return 42}\nreturn 0', True),
    ]:
        path.write_text('fn main()->int{\n' + body + '\n}\n', encoding='utf-8')
        verify(path, body, valid)

    for declarations, valid in [
        ('var a:int=42\nconst b:int=a', True),
        ('const a:bool=true\nvar b:bool=a', True),
        ('var a:int\nconst b:int=a', False),
        ('var a:int=1\nconst a:bool=false', False),
        ('var a:int=false', False),
        ('const b:bool=42', False),
        ('var b:int=missing', False),
        ('const a:int', False),
        ('var a:float=1.0', False),
        ('var a:int=1 var b:int=2', False),
        ('var a:int=1 # comment\nvar b:int=a', True),
    ]:
        path.write_text(declarations + '\nfn main()->int{\nreturn 42\n}\n', encoding='utf-8')
        verify(path, declarations, valid, 'check-single')

    # 全域待初始化、參照型別及區域預讀須在相同來源位置拒絕。
    for newline in ('\r', '\n', '\r\n'):
        for text, reason in [
            ('var a:int\nfn main()->int{\na=42\nreturn a\n}', None),
            ('const g:bool=true\nvar a:bool=g\nfn main()->int{return 42}', None),
            ('var a:bool #註解\nconst b:bool=a\nfn main()->int{return 42}',
             '2:14: 靜態錯誤: 找不到已宣告且可讀取的具名變數'),
            ('var a:int=42\nconst b:bool=a\nfn main()->int{return 42}',
             '2:14: 靜態錯誤: 宣告初值與標註型別不一致'),
            ('var a:int=42 """註解""" const b:int=a\nfn main()->int{return 42}',
             '1:27: 語法錯誤: 頂層宣告必須以換行分隔'),
            ('fn main()->int{\nconst x:int \t # end\nreturn 42\n}',
             '2:15: 語法錯誤: const 宣告時必須立即初始化'),
            ('fn main()->int{\nconst x  =42\nreturn x\n}',
             '2:10: 語法錯誤: 一般變數宣告必須標註型別'),
            ('fn main()->int{return 42}\nvar main:int=1', '2:9: 重複頂層名稱'),
        ]:
            path.write_text(text.replace('\n', newline), encoding='utf-8')
            verify(path, text, reason is None, 'check-single', error=reason)
