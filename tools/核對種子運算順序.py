"""比較兩代 C 輸出，並真的執行後代產物，檢查求值順序與短路。"""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

chain = ' + '.join(['1'] * 300)
cases = [
    '''var n:int=40
    for i in 0..5 {
        if(i==0){continue}
        if(i==3){break}
        n=n+1
    }
    return n''',
    '''var n:int=0
    for i in 0..3 {
        match(i){case 0 {continue} case 1 {n=42} case _ {break}}
    }
    return n''',
    '''var n:int=0
    while(true){
        try{n=1 / 0} except EvaluationError{n=42}
        break
    }
    return n''',
    '''var total:int=0
    for i in 0..3 {
        var n:int
        if(i==0){n=12}else{n=14}
        total=total+n
    }
    var k:int=0
    while(k<2){total=total+1
    k=k+1}
    return total''',
    f'return {chain} - 258',
    f'if({chain} == 300){{return 42}}else{{return 0}}',
    f'if(300 == {chain}){{return 42}}else{{return 0}}',
    'return 50 - 3 * 4 + 8 // 2',
    'return (50 - 8) * (9 % 4)',
    'return 84 / 2 * 3 // 3',
    'return 50 - 5 - 3',
    'return 2 ** 3 ** 2 - 470',
    'return -2 ** 2 + 46',
    'return -9223372036854775808 + 9223372036854775807 + 43',
    'var x:int = 1 + (2 + 3) * 8\nreturn x + 1',
    'if(true or 1 / 0 == 1 and false){return 42}else{return 1}',
    'if(false and 1 / 0 == 1 or true){return 42}else{return 1}',
    'if(not (false or false) and true){return 42}else{return 1}',
]
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory) / 'main.voil'
    seed, rebuilt, *extra = sys.argv[1:]
    lexer = extra[0] if extra else None
    for body in cases:
        path.write_text('fn main()->int{\n' + body + '\n}\n', encoding='utf-8')
        def invoke(compiler, mode):
            p = subprocess.run([compiler, mode, path], capture_output=True, encoding='utf-8', timeout=20)
            if p.returncode or p.stderr:
                raise AssertionError((body, p))
            return p.stdout
        if invoke(seed, 'emit-c') != invoke(rebuilt, 'emit-c'):
            raise AssertionError(('兩代 C 輸出不一致', body))
        if invoke(rebuilt, 'run') != '42\n':
            raise AssertionError(('求值順序不符', body))

    for expression, error in [
        ('(' * 127 + '42' + ')' * 127, ''),
        ('(' * 128 + '42' + ')' * 128, '151: 整數運算巢狀過深'),
        ('-9223372036854775808 ** 2', '43: 冪次底數超出整數上限'),
        ('1 + (2 * 3', '33: )'),
    ]:
        path.write_text('fn main()->int{return ' + expression + '}\n', encoding='utf-8')
        for compiler in (seed, rebuilt):
            run = subprocess.run([compiler, 'check', path], capture_output=True, encoding='utf-8', timeout=10)
            expected = f'{path}:1:{error}\n' if error else ''
            if (run.returncode, run.stdout, run.stderr) != (int(bool(error)), '', expected):
                raise AssertionError((expression, run))

    def check_condition(expr, *, header='', valid=True, public=False, rust=False, execute=True):
        source = header + 'fn main()->int{\nif(' + expr + '){return 42}else{return 0}\n}\n'
        path.write_text(source, encoding='utf-8')
        env = dict(os.environ)
        if public:
            env['VOILES_PUBLIC_CLI'] = '1'

        def result(binary, mode, *args):
            p = subprocess.run([binary, mode, path, *args], capture_output=True, encoding='utf-8',
                               timeout=20, env=env)
            return p.returncode, p.stdout, p.stderr

        old = result(seed, 'emit-c')
        new = result(rebuilt, 'emit-c')
        if old != new or new[0] != int(not valid) or bool(new[1]) != valid or bool(new[2]) == valid:
            raise AssertionError((expr, old[0], old[2], new[0], new[2]))
        if lexer:
            tokens = path.with_suffix('.tokens')
            with tokens.open('w', encoding='utf-8') as stream:
                subprocess.run([lexer, path, '--compact'], stdout=stream, check=True, timeout=10)
            compact = result(rebuilt, 'emit-c', '--tokens', tokens)
            if compact != new:
                raise AssertionError((expr, '精簡記號', compact[2], new[2]))
        if rust:
            reference = result(seed, 'emit-rust')
            if reference[0] or not reference[1] or reference != result(rebuilt, 'emit-rust'):
                raise AssertionError((expr, 'Rust 產碼', reference[2]))
        if valid and execute:
            actual = result(rebuilt, 'run')
            if actual != (0, '42\n', ''):
                raise AssertionError((expr, actual))

    for expr in ['1<2', '2>1', '1<=1', '1>=1', '1==1', '1!=2', 'not not true',
                 'not not not false', '1<2 and true', '1>2 or true']:
        check_condition(expr, rust=True)
    for expr in ['(2+3)*2==10', 'not (false and 1/0==0)', 'true or (1/0==0)',
                 '1.0!=2.0', 'false or true and true', 'not (true and (false or false))']:
        check_condition(expr)
    for arg in ['")"', '"("', '"a\\"("']:
        check_condition('(ok(' + arg + '))', header='fn ok(s:str)->bool{return true}\n')
    for expr in ['true!=false', 'not true!=true', 'false!=true and 2>1']:
        check_condition(expr, public=True)
    for expr in ['1', '1<2<3', 'not (true', '1==', 'true!=false']:
        check_condition(expr, valid=False)
    for expr in ['true!=none', 'false!=1', '1==2==3']:
        check_condition(expr, valid=False, public=True)
    for depth in [128, 129]:
        check_condition('(' * depth + 'true' + ')' * depth, valid=depth == 128, execute=False)
