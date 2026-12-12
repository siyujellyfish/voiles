"""比較兩代 C 輸出，並真的執行後代產物，檢查求值順序與短路。"""
from pathlib import Path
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
    seed, rebuilt = sys.argv[1:]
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
