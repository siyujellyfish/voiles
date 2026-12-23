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

    def check_body(body, *, header='', valid=True, public=False, rust=False, execute=True, module=False):
        source = header + 'fn main()->int{\n' + body + '\n}\n'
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
            raise AssertionError((body, old[0], old[2], new[0], new[2]))
        if lexer and not module:
            tokens = path.with_suffix('.tokens')
            with tokens.open('w', encoding='utf-8') as stream:
                subprocess.run([lexer, path, '--compact'], stdout=stream, check=True, timeout=10)
            compact = result(rebuilt, 'emit-c', '--tokens', tokens)
            if compact != new:
                raise AssertionError((body, '精簡記號', compact[2], new[2]))
        if rust:
            reference = result(seed, 'emit-rust')
            if reference[0] or not reference[1] or reference != result(rebuilt, 'emit-rust'):
                raise AssertionError((body, 'Rust 產碼', reference[2]))
        if valid and execute:
            actual = result(rebuilt, 'run')
            if actual != (0, '42\n', ''):
                raise AssertionError((body, actual))

    # 同一算式內的更新必須按來源順序發生，替換鍵值不能增加字典大小。
    xs = 'var xs:list[int]=[1]\n'
    table = 'var d:dict{str,int}={"甲":1}\n'
    check_body(xs + 'return xs.append(40)+xs.pop()', public=True)
    check_body(xs + 'return add(a=xs.append(40),b=xs.pop())',
               header='fn add(a:int,b:int)->int{return a+b}\n', public=True)
    check_body(table + 'return d.set("甲",9)+d.set("乙",2)+39', public=True)
    check_body(table + 'var n:int=d.set("甲",41)\nwith d["甲"] as x{return n+x}', public=True)
    check_body(xs + 'try{return xs.append(1/0)}except EvaluationError{return len(xs)+41}', public=True)
    for body in (
        xs + 'return xs.append(true)',
        xs + 'return xs.append(xs.pop())',
        xs + 'with xs[0] as x{return xs.append(x)}',
        table + 'return d.set(1,2)',
        table + 'return d.set("甲",true)',
        table + 'with d["甲"] as x{return d.set("甲",x)}',
        'const xs:list[int]=[1]\nreturn xs.append(1)',
        'const d:dict{str,int}={}\nreturn d.set("乙",2)',
    ):
        check_body(body, valid=False, public=True)

    # 一般入口指向實際失敗的運算子，公開入口沿用語句起點。
    # 同一個失敗若在 try 內，必須能交給 EvaluationError。
    overflow = '自舉編譯整數溢位'
    division = '自舉編譯整數除法錯誤'
    faults = (
        ('9223372036854775807 + 1', '+', overflow),
        ('0 - (0 - -9223372036854775808)', '- -', overflow),
        ('3037000500 * 3037000500', '*', overflow),
        ('1 + (6 / 0)', '/', division),
        ('1 + (6 // 0)', '//', division),
        ('1 + (6 % 0)', '%', division),
        ('(-9223372036854775808) / -1', '/', division),
        ('(-9223372036854775808) // -1', '//', division),
        ('2 ** 63', '**', overflow),
        ('2 ** (-1)', '**', '整數指數不可為負數'),
        ('-(-9223372036854775808)', '-(', overflow),
    )
    for public in (False, True):
        env = dict(os.environ)
        env.pop('VOILES_PUBLIC_CLI', None)
        if public:
            env['VOILES_PUBLIC_CLI'] = '1'
        for expression, operator, reason in faults:
            body = 'return ' + expression
            check_body(body, public=public, execute=False)
            expected = (f'{path}:2:1: 執行期錯誤：運算失敗\n' if public else
                        f'{path.name}:2:{body.index(operator)+1}: {reason}\n')
            actual = subprocess.run([rebuilt, 'run', path], env=env, capture_output=True,
                                    encoding='utf-8', timeout=20)
            if (actual.returncode, actual.stdout, actual.stderr) != (1, '', expected):
                raise AssertionError((body, public, expected, actual))
            check_body('try{' + body + '}except EvaluationError{return 42}', public=public)
        for expression in (
            '(-7)/3+44', '7/(-3)+44', '(-7)//3+45', '7//(-3)+45',
            '(-7)%3+40', '7%(-3)+44', '(-9223372036854775808) % -1 + 42',
            '2**3**2-470', '-2**2+46', '(-2)**2+38', '0**0+41',
        ):
            check_body('return ' + expression, public=public)

    # 具名尾項、巢狀加減及乘除的續讀須保留各自的暫存位置。
    for count in (2047, 2048, 2049, 4097):
        for expression in ('42' + '+0' * count, '(42' + '-0' * count + ')', '42' + '*1' * count):
            check_body('return ' + expression, execute=False)
            check_body('return ' + expression + '+', valid=False, execute=False)

    # 兩個引數都會失敗時，先求值的左項決定錯誤位置。函式返回後必須立即傳遞錯誤，
    # 不能等到下一次運算，否則直接返回或離開 try 都可能跳過處理器。
    decimals = ('fn divide(a:float,b:float)->float{\n    return a/b\n}\n'
                'fn reverse(a:float,b:float)->float{\n    return b/a\n}\n'
                'fn relay(a:float,b:float)->float{return divide(a,b)}\n')
    left = 'divide(1.0,0.0)'
    right = 'reverse(0.0,1.0)'
    for public in (False, True):
        for expr in (left, 'relay(1.0,0.0)', 'divide(' + left + ',1.0)',
                     'divide(1.0,' + right + ')', 'divide(' + left + ',' + right + ')'):
            check_body('try{const n:float=' + expr + '\nreturn 0}except EvaluationError{return 42}',
                       header=decimals, public=public)
        check_body('try{if(' + left + '!=0.0){return 0}else{return 1}}except EvaluationError{return 42}',
                   header=decimals, public=public)
        check_body('try{const n:float=divide(divide(12.0,2.0),reverse(2.0,4.0))\n'
                   'if(n!=3.0){return 0}else{return 42}}except EvaluationError{return 1}',
                   header=decimals, public=public)

    for first, second, line in ((left, right, 2), (right, left, 5)):
        body = 'const n:float=divide(' + first + ',' + second + ')\nreturn 0'
        check_body(body, header=decimals, public=True, execute=False)
        actual = subprocess.run([rebuilt, 'run', path], env=dict(os.environ, VOILES_PUBLIC_CLI='1'),
                                capture_output=True, encoding='utf-8', timeout=20)
        if (actual.returncode, actual.stdout, actual.stderr) != (1, '', f'{path}:{line}:5: 執行期錯誤：運算失敗\n'):
            raise AssertionError((body, actual))

    # 索引及鍵各只求值一次。中途失敗時應退出 with，釋放已取得的值並保留原容器。
    selections = [
        'var a:list[int]=[0,41]\nvar ids:list[int]=[8,1]\nwith a[ids.pop()] as x{return x+len(ids)}',
        'var d:dict{int,int}={1:41}\nvar ids:list[int]=[8,1]\nwith d[ids.pop()] as x{return x+len(ids)}',
        'var d:dict{bool,bool}={false:true,true:false}\nwith d[false] as x{if(x){return 42}else{return 0}}',
        'var d:dict{str,int}={"a":0,"a\\0b":1}\nconst k:str="a\\0b"\nd.set(k,42)\nwith d[k] as x{return x}',
        'var d:dict{str,list[int]}={"甲":[40,2]}\nwith d["甲"] as row{with row[0] as x{with row[1] as y{return x+y}}}',
        'var a:list[Optional[int]]=[none,42]\nwith a[1] as x{if(x!=none){return x}}\nreturn 0',
        'var a:list[int]=[42]\ntry{with a[1] as x{return 0}}except EvaluationError{return a.pop()}',
        'var a:list[int]=[42]\ntry{with a[-1] as x{return 0}}except EvaluationError{return a.pop()}',
        'var d:dict{str,int}={"甲":42}\ntry{with d["乙"] as x{return 0}}except EvaluationError{with d["甲"] as x{return x}}',
        'var d:dict{int,int}={1:42}\ntry{with d[1/0] as x{return 0}}except EvaluationError{with d[1] as x{return x}}',
    ]
    for public in (False, True):
        for body in selections:
            check_body(body, public=public)

    def check_condition(expr, **options):
        check_body('if(' + expr + '){return 42}else{return 0}', **options)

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

    # 單一來源另從精簡記號重建。呼叫過程不得覆寫外層的引數槽位。
    text_fn = 'fn read(s:str)->int{return s[0][0]}\n'
    cell = 'struct Cell{var n:int}\n'
    diff = 'fn diff(a:int,b:int)->int{return a-b}\n'
    ident = 'fn id(n:int)->int{return n}\n'
    for header, body in [
        ('', 'const x:int=41\nvar y:int=x+1\nreturn y'),
        ('', 'var x:int=41\nif(true){const x:int=x+1\nreturn x}else{return 0}'),
        ('', 'var x:int\nif(false){return 0}else{x=42}\nreturn x'),
        ('', 'var xs:list[int]=[1,42]\nreturn xs.pop()'),
        ('', 'var xs:list[int]=[1,2]\nreturn len(xs)+40'),
        ('', 'var s:str="42"\nreturn s.to_int()'),
        ('', 'const s:str="*"\nreturn s[0][0]'),
        ('', 'const s:str="**"\nreturn len(s)+40'),
        ('share n:int=42\n', 'return n'),
        (cell, 'var x:Cell=Cell(n=42)\nreturn x.n'),
        (cell + 'fn read(c:Cell)->int{return c.n}\n', 'var x:Cell=Cell(n=42)\nreturn read(x.move())'),
        (text_fn, 'const s:str="*"\nreturn read(s)+s[0][0]-42'),
        (text_fn, 'var s:str="*"\nreturn read(s=s.move())'),
        (text_fn + 'fn star()->str{return "*"}\n', 'return read(star())'),
        (diff, 'return diff(b=diff(a=10,b=2),a=50)'),
        (diff + ident, 'return diff(id(50),id(8))'),
        ('async fn answer()->int{return 42}\n', 'return await answer()'),
        ('fn ok()->bool{return true}\n', 'if(ok()){return 42}else{return 0}'),
        (text_fn, 'return ' + '+'.join(['read("*")'] * 33) + '-1344'),
    ]:
        check_body(body, header=header)
    for header, body in [
        ('', 'var x:int=x\nreturn x'),
        ('', 'const x:int=42\nvar x:int=1\nreturn x'),
        ('', 'var x:int\nif(true){x=42}\nreturn x'),
        ('', 'var x:Optional[int]=42\nreturn x'),
        ('', 'var x:float=42.0\nreturn x'),
        ('', 'var s:str="42"\nreturn s.unknown()'),
        ('', 'const xs:list[int]=[42]\nreturn xs.pop()'),
        ('', 'var xs:list[bool]=[true]\nreturn xs.pop()'),
        ('', 'return host.at_end()'),
        ('', 'return missing'),
        (text_fn, 'var s:str="*"\nvar n:int=read(s.move())\nreturn s[0][0]'),
        (text_fn, 'return read(bad="*")'),
        (diff, 'return diff(b=2,a=diff(b=3,b=4))'),
        (ident, 'return await id(42)'),
        ('async fn answer()->int{return 42}\n', 'return answer()'),
        ('fn f()->none{return none}\n', 'return f()'),
        ('fn f()->Optional[int]{return 42}\n', 'return f()'),
        ('fn f()->str{return "*"}\n', 'return f()'),
    ]:
        check_body(body, header=header, valid=False)
    for body in ['var x:int=41\nconst y:int=x+1\nreturn y', 'return id(42)', 'return id(40)+2']:
        check_body(body, header=ident, rust=True)
    for call in ['host.at_end()', 'host.at("x")']:
        check_body('return ' + call, header='import host\n', rust=True, execute=False)

    # 模組匯入僅支援來源輸入。限定名稱的權限不可延伸至下一次普通呼叫。
    path.with_name('lib.voil').write_text(
        'share n:int=42\nshare t:str="*"\nfn value()->int{return 42}\nfn _hidden()->int{return 0}\n',
        encoding='utf-8')
    for directive, expr, valid in [
        ('lib', 'lib.value()', True),
        ('lib', 'lib.n', True),
        ('lib', 'lib.t[0][0]', True),
        ('lib', 'lib._hidden()', False),
        ('lib', 'lib.missing()', False),
        ('lib', 'lib.value()+value()', False),
        ('value from lib as answer', 'answer()', True),
        ('value from lib as answer', 'value()', False),
        ('n from lib as answer', 'answer', True),
    ]:
        check_body('return ' + expr, header='import ' + directive + '\n', valid=valid, module=True)

    # 賦值先完成右側求值。溢位時維持原值，移交後只能藉新值恢復持有者。
    for header, body in [
        ('', 'var n:int\nn=40\nn=n+2\nreturn n'),
        ('', 'var n:int\nif(true){n=42}else{n=0}\nreturn n'),
        ('', 'var b:bool\nb=true\nif(b){return 42}else{return 0}'),
        ('', 'var f:float\nf=1.5\nf=f+0.5\nif(f!=1.5){return 42}else{return 0}'),
        ('', 'var n:int=21\nreturn n+=n'),
        ('', 'var n:int=40\nreturn n += 1+1'),
        ('', 'var n:int=40\nreturn n + 2'),
        ('', 'var n:int=9223372036854775807\ntry{return n+=1}except EvaluationError{return n-9223372036854775765}'),
        ('', 'var n:int=42\ntry{n=1/0}except EvaluationError{return n}\nreturn 0'),
        ('share n:int=40\n', 'return n+=2'),
        ('share n:int=10\n', 'var n:int=41\nreturn n+=1'),
        ('', 'var s:str="x"\ns="*"\nreturn s[0][0]'),
        ('', 'var s:str="x"\ns[0]="*"\nreturn s[0][0]'),
        ('', 'var s:str="x"\nconst t:str="*"\ns[0]=t\nreturn s[0][0]'),
        ('', 'var s:str="x"\nvar b:str=s.borrow()\nb[0]="*"\nreturn b[0][0]'),
        ('', 'var s:str="x"\nvar old:str=s.move()\ns="*"\nreturn s[0][0]'),
        ('', 'var a:Optional[int]=none\na=42\nif(a!=none){return a}\nreturn 0'),
        ('', 'var a:Optional[int]=1\nvar b:Optional[int]=a.move()\na=42\nif(a!=none){return a}\nreturn 0'),
        (cell, 'var c:Cell=Cell(n=1)\nc.n=42\nreturn c.n'),
    ]:
        check_body(body, header=header)
    for header, body in [
        ('', 'const n:int=40\nn=42\nreturn n'),
        ('', 'const n:int=40\nreturn n+=2'),
        ('', 'var n:int\nreturn n+=2'),
        ('', 'var n:int\nn=n+1\nreturn n'),
        ('', 'var n:int=40\nn+=2\nreturn n'),
        ('', 'var n:float=1.0\nreturn n+=1'),
        ('', 'var n:Optional[int]=40\nreturn n+=2'),
        ('', 'var n:str="40"\nreturn n+=2'),
        ('', 'var n:list[int]=[40]\nreturn n+=2'),
        ('', 'var s:str="x"\nvar old:str=s.move()\ns=s[0]\nreturn 42'),
        ('', 'var s:str="x"\nvar b:str=s.borrow()\nb="*"\nreturn 42'),
        ('', 'var s:str="x"\nconst b:str=s.borrow()\nb[0]="*"\nreturn 42'),
        ('', 'var s:str="x"\nconst b:str=s.borrow()\ns[0]="*"\nreturn b[0][0]'),
        ('', 'const s:str="x"\ns[0]="*"\nreturn 42'),
        ('', 'const a:Optional[int]=1\na=42\nreturn 42'),
        (cell, 'const c:Cell=Cell(n=1)\nc.n=42\nreturn c.n'),
        (cell, 'var c:Cell=Cell(n=1)\nreturn c+=42'),
    ]:
        for public in [False, True]:
            check_body(body, header=header, valid=False, public=public)
