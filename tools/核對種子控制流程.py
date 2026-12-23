"""兩代產碼與診斷必須相同，並實際執行後代正例。"""
from pathlib import Path
import os
import subprocess
import sys
import tempfile


def main(body, prefix=''):
    return prefix + '\nfn main()->int{\n' + body + '\n}\n'


def invoke(binary, mode, path):
    result = subprocess.run([binary, mode, path], capture_output=True, encoding='utf-8', timeout=20)
    return result.returncode, result.stdout, result.stderr


def verify(source, expected=42, reason=""):
    path.write_text(source, encoding='utf-8')
    mode = 'check' if expected is None else 'emit-c'
    first = invoke(seed, mode, path)
    second = invoke(rebuilt, mode, path)
    code, out, err = second
    if (first != second or reason not in err or code != int(expected is None) or bool(out) != (expected is not None)
            or bool(err) != (expected is None)):
        raise AssertionError((source, first[0], first[2], code, err))
    if expected is not None:
        actual = invoke(rebuilt, 'run', path)
        if actual != (0, f'{expected}\n', ''):
            raise AssertionError((source, actual))


job = 'async fn job(n:int)->int{return n+1}'
methods = '''struct Cell{
var n:int
fn get()->int{return self.n}
fn get(k:int)->int{return self.n+k}
fn get(k:bool)->bool{return k}
}
'''
cell = 'var c:Cell=Cell(n=40)\n'
seed, rebuilt, *extra = sys.argv[1:]
lexer = extra[0] if extra else None
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory) / 'main.voil'
    verify(main('try{try{return 1/0} except TypeConversationError{return 1}} '
                'except EvaluationError as msg{return len(msg)+38}'))
    verify(main('try{try{return 1/0} except EvaluationError{return 2/0}} '
                'except EvaluationError{return 42}'))
    verify(main('var n:int\ntry{n=42} except EvaluationError{n=0}\nreturn n'))
    verify(main('var n:int\ntry{n=42} except EvaluationError{}\nreturn n'), None)
    verify(main('try{return 0} except Unknown{return 1}'), None)
    verify(main('var e:int=1\ntry{return 0} except EvaluationError as e{return 2}'), None)
    verify(main('try{return 0} except EvaluationError as e{}\nreturn len(e)'), None)
    verify(main('return await job(41)', job))
    verify(main('return job(41)', job), None)
    verify(main('return await job(41)', job.removeprefix('async ')), None)
    verify(main('try{return await bad()} except EvaluationError{return 42}',
                'async fn bad()->int{return 1/0}'))
    verify('async fn main()->int{return 42}', None, 'main 必須是同步入口')
    verify(main('return 42', 'async fn bad()->str{return "x"}'), None, '需要整數入口')
    verify(main('return 42', 'async fn bad()->bool{return true}'), None, '種子僅支援整數等待結果')
    verify(main('return 42', 'async fn bad(x:int,y:str)->int{return x}'), None, '直接等待限單一參數')
    verify(main('return 42', 'struct Box{var x:int}\nasync fn bad()->Box{return Box(x=1)}'),
           None, '結構工廠需要無參數函式')
    param_errors = {'list[int]': '容器形參型別不符或跨等待', 'Optional[int]': 'Optional 形參不符或跨等待'}
    for kind in ('bool', 'str', 'float', 'list[int]', 'Optional[int]'):
        verify(main('return 42', f'async fn bad(n:{kind})->int{{return 0}}'), None,
               param_errors.get(kind, '直接等待引數需要 int'))
    result_errors = {'bool': '種子僅支援整數等待結果', 'list[int]': '容器返回型別不符或跨等待',
                     'Optional[int]': 'Optional 返回不符或跨等待'}
    for kind, expr in [('bool', 'true'), ('str', '"x"'), ('none', 'none'),
                       ('Optional[int]', 'none'), ('list[int]', 'xs.move()')]:
        verify(main('return 42', f'async fn bad(xs:int)->{kind}{{return {expr}}}'), None,
               result_errors.get(kind, '直接等待結果需要 int'))
    verify(main(cell + 'return c.get()+2', methods))
    verify(main(cell + 'if(c.get(true)){return c.get(2)}else{return 1}', methods))
    verify(main(cell + 'return c.get(true)', methods), None)
    verify(main(cell + 'return c.other()', methods), None)
    verify(main('return 42', methods.replace('get(k:bool)', 'get(k:int)')), None)
    lib = path.with_name('lib.voil')
    lib.write_text('fn f()->int{return 40}\nfn h()->int{return 2}\n', encoding='utf-8')
    verify(main('return g()+h()', 'import f from lib as g\nimport h from lib'))
    verify(main('return lib.f()+lib.h()', 'import lib'))
    verify(main('return f()', 'import f from lib\nimport h from other'), None)
    verify(main('return f()', 'import f from lib\nimport h'), None)
    # 匯入字串先經具名別名查找，區域同名值必須優先，離域再恢復共享來源。
    lib.write_text('share item:str="*"\nfn f()->int{return 42}\n', encoding='utf-8')
    imported = 'import item from lib as g'
    for body in (
        'return g[0][0]',
        'var g:str="!"\nreturn g[0][0]+9',
        'var g:int=42\nreturn g',
        'if(true){var g:str="!"\nconst n:int=g[0][0]}\nreturn g[0][0]',
        'var g:str="*"\nconst a:str=g.borrow()\nreturn a[0][0]',
    ):
        verify(main(body, imported))
    lib.write_text('import nested\nfn f()->int{return 42}\n', encoding='utf-8')
    verify(main('return f()', 'import f from lib'), None)

    # 方法的欄位寫入與回傳各自決定運算元型別，整數運算由左至右。
    counter = '''struct Counter{
var n:int = 40
var ok:bool = false
fn adjust(k:int)->int{self.n = self.n - 3 + k
self.ok = true
return self.n + 1 - 1}
fn ready()->bool{return self.ok}
}
'''
    init = 'var c:Counter=Counter()\n'
    verify(main(init + 'var n:int=c.adjust(5)\nif(c.ready()){return n}else{return 0}', counter))
    call = init + 'return c.adjust(5)'
    verify(main(call, counter.replace('self.n - 3 + k', '  50 - 5 - 3')))
    verify(main(call, counter.replace('self.n - 3 + k', 'self.ok')), None, '方法欄位型別不符')
    def verify_diagnostics(source, primary, detail):
        verify(source, None, primary)
        for binary in (seed, rebuilt):
            code, out, err = invoke(binary, 'emit-c', path)
            if code != 1 or out or detail not in err:
                raise AssertionError((source, err))

    # 尾端與提前返回都必須完整讀完 none 或呼叫，不得接受後接的純量算式。
    sink = 'fn drop(a:int,b:int)->none{return none}\n'
    for nested in (False, True):
        def effect(value):
            body = 'return ' + value
            if nested:
                body = 'if(true){' + body + '}\nreturn none'
            return main('relay()\nreturn 42', sink + 'fn relay()->none{' + body + '}')
        for value in ('none', 'drop(b=2,a=40)', 'drop(40,2)'):
            verify(effect(value))
        for value in ('42', 'true', 'unknown()'):
            verify_diagnostics(effect(value),
                               ':2:27: 靜態錯誤: 回傳型別不符' if nested else ':2:18: 靜態錯誤: 回傳型別不符',
                               '需要 none 返回值')
        for value in ('none + 1', 'drop(1,2) + 1'):
            verify(effect(value), None, 'none 返回後需要結束區塊')
        verify(effect('drop(a=1,a=2)'), None, '重複具名引數')

    # 相同的 Optional 證明只有在 int 返回時才可走直接取值路徑。
    def pick(kind, alternative):
        return f'fn pick(x:Optional[int])->{kind}{{if(x!=none){{return x}}\nreturn {alternative}}}'
    verify(main('return pick(42)', pick('int', '0')))
    verify(main('var x:Optional[int]=pick(42)\nif(x!=none){return x}\nreturn 0',
                pick('Optional[int]', 'none')))
    verify_diagnostics(main('return 42', pick('none', 'none')), '回傳型別不符', '需要 none 返回值')
    for kind, fallback in [('bool', 'false'), ('str', '"text"')]:
        verify(main('return 42', pick(kind, fallback)), None, '種子迴圈不支援此陳述')

    verify_diagnostics(main(call, counter.replace('self.ok = true', 'self.ok = k')),
                        ':4:1: 靜態錯誤: 方法簽章重複，或方法本體的型別與簽章不符', '方法引數型別不符')
    verify(main(call, counter.replace('var n:int', 'const n:int')), None, '不可修改常數欄位')
    verify(main(call, counter.replace('return self.ok', 'return self.ok + 1')), None)
    verify_diagnostics(main(call.replace('var c:', 'const c:'), counter),
                        ':12:1: 靜態錯誤: 需要已驗證的 int 返回值', '方法回傳型別或可變性不符')

    verify(main('var n:int=0\nfor i in 1..4{for j in 0..2{n=n+i+5}}\nreturn n'))
    verify(main('var n:int=0\nfor i in 0..4{if(i==1){continue}\nn=n+14}\nreturn n'))
    verify(main('var n:int=42\nfor i in 0..0{n=i}\nreturn n'))
    verify(main('for i in 0..1{}\nreturn i'), None)
    verify(main('var i:int=0\nfor i in 0..1{}\nreturn i'), None, '重複索引名稱')
    verify_diagnostics(main('var n:int\nwhile(false){n=42}\nreturn n'),
                       ':5:1: 靜態錯誤: 回傳型別不符', '讀取前必須初始化')
    verify(main('var x:Optional[int]=none\nwhile(x==none){x=42}\nif(x!=none){return x}\nreturn 0'))
    loop = ('var owner:str="20"\nconst a:str=owner.borrow()\nvar n:int=0\n'
            'while(n<2){var before:int=a.to_int()\nowner="42"\nn=n+1\nEXIT}\nreturn owner.to_int()')
    verify(main(loop.replace('EXIT', 'break')))
    for exit_kind in ('continue', ''):
        verify_diagnostics(main(loop.replace('EXIT', exit_kind)),
                           ':7:1: 靜態錯誤: 區域字串仍有有效借用', '迴圈下一次迭代會讀到失效的借用')

    moved = 'var x:Optional[int]=1\nvar old:Optional[int]=x.move()\n'
    read = '\nif(x!=none){return x}\nreturn 0'
    for branch, expected in [
        ('if(false){x=1}else if(true){x=42}else{x=2}', 42),
        ('if(true){x=42}else{return 0}', 42),
        ('if(false){return 0}else{x=42}', 42),
        ('if(false){x=1}else if(true){x=42}', None),
        ('if(true){x=42}else{x=2\nvar lost:Optional[int]=x.move()}', None),
    ]:
        verify(main(moved + branch + read), expected)

    # 三條續行路徑同時檢查延後初始化及重新取得持有權。退出路徑可略過兩項。
    def joined(parts):
        left, middle, right = parts
        branch = f'if(false){{{left}}}else if(true){{{middle}}}else{{{right}}}'
        return main(moved + 'var n:int\n' + branch + '\nif(x!=none){return x}\nreturn n')

    ready = 'n=2\nx=42'
    for mask in range(7):
        arms = ['return 7' if mask & (1 << i) else ready for i in range(3)]
        verify(joined(arms), 7 if mask & 2 else 42)
        for index, arm in enumerate(arms):
            if arm == ready:
                for incomplete in ('n=2', 'x=42', 'n=2\nx=42\nvar lost:Optional[int]=x.move()'):
                    verify(joined(arms[:index] + [incomplete] + arms[index+1:]), None)

    for body, expected, reason in [
        ('match(42){case 0{return 0} case 0x2a{return 42} case _{return 1}}',42,''),
        ('match(true){case false{return 0} case true{return 42}}',42,''),
        ('match(false){case _{return 42}}',42,''),
        ('match(-9223372036854775808){case -9223372036854775808{return 42} case _{return 0}}',42,''),
        ('var n:int\nmatch(true){case true{n=42} case false{n=0}}\nreturn n',42,''),
        ('var n:int\nmatch(1){case 0{return 1} case _{n=42}}\nreturn n',42,''),
        ('match(1){case 0{return 0}}\nreturn 42',42,''),
        ('match(1){case 1{match(false){case true{return 1} case false{return 42}}} case _{return 0}}',42,''),
        ('match(1){case 1{return 0} case 0x1{return 1} case _{return 2}}',None,'重複模式'),
        ('match(false){case true{return 1} case true{return 0}}',None,'重複模式'),
        ('match(1){case _{return 1} case 2{return 2}}',None,'萬用模式必須是最後一臂'),
        ('match(1){}',None,'缺少模式'),
        ('var n:int\nmatch(1){case 1{n=42}}\nreturn n',None,''),
    ]:
        if reason == '重複模式':
            verify_diagnostics(main(body), ':3:1: 靜態錯誤: 此模組語句缺少共享存取證明', reason)
        else:
            verify(main(body), expected, reason)

    optional = 'var x:Optional[int]=42\n'
    for body, expected in [
        ('if(x!=none){return x}\nreturn 0', 42),
        ('if(x==none){return 0}else{return x}', None),
        ('if(not (x==none)){return x}\nreturn 0', 42),
        ('if(not (x!=none)){return 0}else{return x}', None),
        ('var ok:bool=x!=none\nif(ok){return x}\nreturn 0', 42),
        ('const missing:bool=x==none\nif(not missing){return x}\nreturn 0', 42),
        ('const ok:bool=x!=none\nif(not false){return 42}\nreturn 0', 42),
        ('if(x!=none){if(x is int){return x}}\nreturn 0', 42),
        ('if(x is int){return x}\nreturn 0', None),
        ('if(x!=none){if(x is str){return 42}}\nreturn 0', None),
        ('var y:Optional[int]=x.move()\nif(x!=none){return 1}\nreturn 0', None),
        ('if(x==none){return x}\nreturn 0', None),
        ('while(x!=none){return x}\nreturn 0', None),
    ]:
        verify(main(optional + body), expected)

    # 初代及重建版逐字比對產碼或診斷，預掃描後再從精簡記號核對游標。
    def probe(body, valid=True, *, public=False, prefix='', compact=True, execute=True, reason=''):
        source = main(body, prefix)
        path.write_text(source, encoding='utf-8')
        env = dict(os.environ)
        if public:
            env['VOILES_PUBLIC_CLI'] = '1'

        def result(binary, mode, *args):
            run = subprocess.run([binary, mode, path, *args], capture_output=True,
                                 encoding='utf-8', timeout=20, env=env)
            return run.returncode, run.stdout, run.stderr

        reference = result(seed, 'emit-c')
        actual = result(rebuilt, 'emit-c')
        code, out, err = actual
        if (actual != reference or code != int(not valid) or bool(out) != valid
                or bool(err) == valid or reason not in err):
            raise AssertionError((source[:500], len(source), reference[0], reference[2], code, err))
        if compact and lexer:
            rows = path.with_suffix('.tokens')
            with rows.open('w', encoding='utf-8') as stream:
                subprocess.run([lexer, path, '--compact'], stdout=stream, check=True, timeout=10)
            for binary in (seed, rebuilt):
                packed = result(binary, 'emit-c', '--tokens', rows)
                if packed != actual:
                    raise AssertionError((source[:500], len(source), binary, '精簡記號', packed[0], packed[2], code, err))
        if valid and execute:
            executed = result(rebuilt, 'run')
            if executed != (0, '42\n', ''):
                raise AssertionError((source, executed))

    # 離域的借用不得綁定到重用槽位，移交後重新賦值也不可復活舊別名。
    for public in (False, True):
        for body, prefix in [
            ('const a:str=x.borrow()\nreturn a[0][0]', 'share x:str="*"'),
            ('var s:str="!"\nvar a:str=s.borrow()\na[0]="*"\nreturn s[0][0]', ''),
            ('var s:str="!"\nif(true){const a:str=s.borrow()\nconst n:int=a[0][0]}\n'
             'var a:str=s.borrow()\na[0]="*"\nreturn a[0][0]', ''),
            ('var s:str="!"\nconst a:str=s.borrow()\nconst n:int=a[0][0]\n'
             'var t:str=s.move()\ns="*"\nconst b:str=s.borrow()\nreturn b[0][0]', ''),
            ('var s:str="!"\nvar x:str=s.move()\ns="?"\nvar y:str=s.move()\n'
             's="*"\nreturn s[0][0]', ''),
        ]:
            probe(body, public=public, prefix=prefix)
        for body, prefix in [
            ('var y:str=x.move()\nreturn y[0][0]', 'share x:str="*"'),
            ('var s:str="*"\nvar a:str=s.borrow()\nvar t:str=a.move()\nreturn 42', ''),
            ('var s:str="*"\nvar a:str=s.borrow()\nconst b:str=a.borrow()\nreturn 42', ''),
            ('var s:str="*"\nconst a:str=s.borrow()\nvar b:str=s.borrow()\nreturn 42', ''),
            ('var s:str="*"\nvar a:str=s.borrow()\nconst b:str=s.borrow()\nreturn 42', ''),
            ('var s:str="!"\nconst a:str=s.borrow()\nvar t:str=s.move()\n'
             's="*"\nconst b:str=s.borrow()\nreturn a[0][0]', ''),
        ]:
            probe(body, False, public=public, prefix=prefix)

    # 經兩層同步呼叫抵達等待點。只有等待前完成的最後一次讀取可以通過。
    relay = ('async fn job()->int{return 42}\nfn relay()->int{return await job()}\n'
             'fn step()->int{return relay()}')
    local_alias = 'var o:str="*"\nconst a:str=o.borrow()\n'
    shared_alias = 'const a:str=o.borrow()\n'
    for public in (False, True):
        for prefix, alias in ((relay, local_alias), ('share o:str="*"\n' + relay, shared_alias)):
            probe(alias + 'const i:int=a[0][0]\nreturn step()', prefix=prefix, public=public)
            probe(alias + 'const i:int=step()\nreturn a[0][0]', False, prefix=prefix, public=public)
        for body in (
            'try{const i:int=step()\nreturn a[0][0]}except EvaluationError{return 1}',
            'while(false){const i:int=step()}\nreturn a[0][0]',
            'var n:int=0\ntry{n=step()}except EvaluationError{n=a[0][0]}\nreturn n',
        ):
            probe(local_alias + body, False, prefix=relay, public=public,
                  reason='VB15-01-A' if public else '有效借用不能跨越等待')
        probe(local_alias + 'var n:int=0\ntry{n=1/0}except EvaluationError{n=a[0][0]}\nreturn n',
              prefix=relay, public=public)
        probe(local_alias + 'var n:int=0\ntry{n=step()}except EvaluationError{n=42}\nreturn n',
              prefix=relay, public=public)
        probe('var x:Optional[int]=42\nif(x!=none){return x}\nreturn step()',
              prefix=relay, public=public)

    # 移交後重綁、借用者的索引替換及參數消耗須在兩代保留相同順序。
    owner = 'var s:str="甲"\n'
    shared = owner + 'const a:str=s.borrow()\n'
    identity = 'fn identity(value:str)->str{return value.move()}'
    pair = 'fn pick(first:str,last:str)->str{return last.move()}'
    job = 'async fn job()->int{return 42}'
    for public in (False, True):
        for body, prefix in [
            (owner + 'var old:str=s.move()\ns="*"\nreturn s[0][0]', ''),
            (owner + 'var edit:str=s.borrow()\nvar rhs:str="*"\nedit[0]=rhs\nreturn s[0][0]', ''),
            (owner + 'var rhs:str="*"\nconst a:str=rhs.borrow()\ns[0]=a\nreturn s[0][0]', ''),
            (shared + 'var other:str="*"\nconst b:str=other.borrow()\ns="!"\nreturn b[0][0]', ''),
            (shared + 'const n:int=a[0][0]\nreturn await job()', job),
            ('var s:str="*"\ns=identity(value=s.move())\nreturn s[0][0]', identity),
            (owner + 'var t:str="*"\ns=pick(s.move(),t.move())\nreturn s[0][0]', pair),
        ]:
            probe(body, public=public, prefix=prefix)
        for body, prefix in [
            (shared + 's[0]="*"\nreturn a[0][0]', ''),
            (shared + 'var t:str=s.move()\ns="*"\nreturn a[0][0]', ''),
            (shared + 'var t:str=a.move()\nreturn 42', ''),
            (shared + 'const n:int=await job()\nreturn a[0][0]', job),
            (shared + 'const b:str=a.borrow()\nreturn 42', ''),
            (owner + 'var t:str=s.move()\nt[0]=s\nreturn 42', ''),
            (owner + 'var n:int=42\ns[0]=n\nreturn 42', ''),
            (owner + 'var t:str=identity(s)\nreturn 42', identity),
            (owner + 'var t:str=pick(s,s)\nreturn 42', pair),
        ]:
            probe(body, False, public=public, prefix=prefix)

    for body in [
        'if(false){return 1}\nreturn 42',
        'var n:int=0\nif(false){n=1}else if(true){n=42}else{n=3}\nreturn n',
        'var n:int=0\nif(true){if(false){n=3}else{n=42}}\nreturn n',
        'var n:int=0\nif(true){var text:str="{ # } \\" {"\nn=42}\nreturn n',
        'var n:int=0\nif(true){ # } else {\n n=42\n} # {\nreturn n',
        'var n:int=0\ntry{n=1/0}except EvaluationError{n=42}\nreturn n',
        'var n:int=0\nmatch(2){case 2{n=42} case _{n=1}}\nreturn n',
        'var xs:list[int]=[42]\nvar n:int=0\nwith xs[0] as value{n=value}\nreturn n',
        'var x:Optional[int]=42\nif(x!=none){return x}\nreturn 0',
        'var x:Optional[int]=none\nif(x==none){return 42}\nreturn 0',
        'var x:Optional[int]=42\nif(x!=none){return 40+2}\nreturn 0',
        'var x:Optional[int,bool]=42\nif(x!=none){if(x is int){return x}}\nreturn 0',
        'var x:Optional[int,bool]=true\nif(x!=none){if(x is bool){return 42}}\nreturn 0',
        'var x:Optional[str]="*"\nif(x!=none){return x[0][0]}\nreturn 0',
        'var x:Optional[int,str]="*"\nif(x!=none){if(x is str){return x[0][0]}}\nreturn 0',
        'var x:Optional[float]=0.5\nif(x!=none){if(x is float){return 42}}\nreturn 0',
        'var x:Optional[float]=1.0\nif(x!=none){if(x!=2.0){return 42}}\nreturn 0',
        'var n:int=40\nif(true){var n:int=0\nn=2}\nreturn n+2',
        'var n:int=0\nwhile(n<1){n=42}\nreturn n',
        'var n:int=0\nfor i in 0..2{n=n+21}\nreturn n',
    ]:
        probe(body, public=True)
    # 寫入位置和右側最後讀到的欄位可以不同，換段也要保留兩者。
    def method_source(body, header='fn step(k:int)->int'):
        return ('struct Meter{\r\nvar n:int=0\r\nvar base:int=40\r\nvar ok:bool=false\r\n'
                'const lock:int=1\r\nvar label:str="x"\r\nvar rate:float=1.0\r\n'
                + header + '{' + body + '}\r\n}')

    meter = 'var m:Meter=Meter()\n'
    step = meter + 'return m.step(2)'
    for public in (False, True):
        probe(step, prefix=method_source('self.n=self.base + k\r\nself.ok=true\r\nreturn self.n'), public=public)
        probe(meter + 'if(m.step(true)){return 42}else{return 0}',
              prefix=method_source('self.ok=k\r\nreturn self.ok', 'fn step(k:bool)->bool'), public=public)
        probe(step, prefix=method_source('return 50 - 10 + # 註解\r\n k'), public=public)
        for body, message in [
            ('self.lock=1\nreturn k', '不可修改常數欄位'),
            ('self.label=k\nreturn k', '方法欄位型別不支援'),
            ('self.rate=k\nreturn k', '方法欄位型別不支援'),
            ('self.ok=self.base\nreturn k', '方法欄位型別不符'),
            ('return self.ok', '方法欄位型別不符'),
            ('return self.base + other', '方法引數型別不符'),
            ('self.ok=k\nreturn k', '方法引數型別不符'),
        ]:
            probe(step, False, prefix=method_source(body), public=public,
                  reason='' if public else message)
        probe(meter + 'return m.step()', False, prefix=method_source('return missing', 'fn step()->int'),
              public=public, reason='' if public else '方法引數型別不符')
        probe(step.replace('var m', 'const m'), False, public=public,
              prefix=method_source('self.n=k\nreturn self.n'))
    for count in (2047, 2048, 2049):
        terms = 'self.base' + '+0' * (count - 1)
        probe(step, prefix=method_source('self.n=' + terms + '+k\nreturn self.n'), execute=False)
        probe(step, prefix=method_source('return ' + terms + '+k'), execute=False)
        probe(step, prefix=method_source('self.ok=false\n' * count + 'return self.base+k'), execute=False)
    probe(step, False, prefix=method_source('return self.base' + '+0' * 2047 + '+self.ok'),
          reason='方法欄位型別不符')
    # 舊版後代在單一方法中耗盡步數。只比較產碼，避免讓系統 cc 編譯巨型 C 檔。
    probe(step, prefix=method_source('return self.base' + '+0' * 250001 + '+k'), execute=False)

    # 具名建構與稍後寫入使用各自的公開診斷，錯誤位置要回到語句開頭。
    for kind, good, bad, construction, assignment in [
        ('int', '1', 'true', '整數', ' int '),
        ('bool', 'true', '42', '布林', ' bool '),
        ('str', '"x"', '42', '獨立字串', '獨立字串'),
        ('float', '1.5', 'true', ' decimal64 ', ' decimal64 '),
    ]:
        prefix = f'struct Cell{{var x:{kind}={good}}}'
        probe(f'var c:Cell=Cell(x={bad})\nreturn 42', False, prefix=prefix, public=True,
              reason=f':3:1: 靜態錯誤: 需要{construction}建構值')
        probe(f'var c:Cell=Cell()\r\nc.x={bad}\nreturn 42', False, prefix=prefix, public=True,
              reason=f':4:1: 靜態錯誤: 需要{assignment}欄位值')
    row = 'struct Row{var n:int\nvar b:bool=true\nvar d:float=4.2}'
    for public in (False, True):
        # 結構與結構清單共用宣告身分，只有檢查成功才可提交移交。
        partial = 'var a:Row=Row()\n'
        rows = 'var rows:list[Row]=[]\nrows.append(Row(n=42))\n'
        probe(partial + 'a.n=42\nvar b:Row=a.move()\nreturn b.n', prefix=row, public=public)
        moved_rows = rows + 'var other:list[Row]=rows.move()\nwith other[0] as a{return a.n}'
        probe(moved_rows, prefix=row, public=public)
        # 內部種子容許保留尾句，公開模組的 with 已退出則不得再接語句。
        probe(moved_rows + '\nreturn 0', not public, prefix=row, public=public,
              reason=':9:1: 靜態錯誤: 控制轉移後不可再有語句' if public else '')
        for body, reason in (
            (partial + 'var b:Row=a.move()\nreturn b.n', '結構仍有未初始化欄位'),
            (partial + 'a.n=42\nvar b:Row=a.move()\nvar c:Row=a.move()\nreturn c.n', '結構已移交'),
            (rows + 'with rows[0] as a{var b:Row=a.move()\nreturn b.n}\nreturn 42', '不可移交借用元素'),
            (rows + 'var other:list[Row]=rows.move()\nreturn len(rows)', '容器不存在或已移交'),
            (rows + 'with rows[0] as a{var other:list[Row]=rows.move()}\nreturn 42', '容器仍有元素借用'),
        ):
            probe(body, False, prefix=row, public=public, reason='' if public else reason)
        probe('var a:Optional[int]=1\nvar b:Optional[int]=a.move()\na=42\n'
              'if(a!=none){return a}\nreturn 0', public=public)
        probe('var a:Row=Row(n=1)\nvar b:Row=a\nb.n=42\nb.d=1.5\nb.b=true\n'
              'if(b.b){return b.n}else{return 0}', prefix=row, public=public)
        probe('var a:Row=make()\nreturn a.n', public=public,
              prefix=row + '\nfn make()->Row{var r:Row=Row(n=42)\nreturn r.move()}')
        probe('var rows:list[Row]=[]\nrows.append(Row(d=1.5,n=42,b=true))\n'
              'with rows[0] as r{if(r.b){return r.n}else{return 0}}', prefix=row, public=public)
        probe('var a:Text=Text()\na.s="*"\nvar b:Text=a.move()\nreturn b.s[0][0]',
              prefix='struct Text{var s:str="x"}', public=public)

    # 字串欄位先保存整段預設值，建構時才重讀。精簡記號不能拆開兩端引號。
    note = 'struct Note{const text:str = # 預設\r\n"*" \nvar n:int=42\nvar b:bool=true\nvar d:float=4.2}'
    make = 'var a:Note=Note()\n'
    for public in (False, True):
        probe(make + 'var b:Note=a.move()\nreturn b.text[0][0]', prefix=note, public=public)
        probe(make + 'if(a.b){return a.n}else{return 0}', prefix=note, public=public)
        probe(make + 'if(a.d!=4.2){return 0}else{return a.n}', prefix=note, public=public)
        probe(make + 'var b:Note=a\nreturn 0', False, prefix=note, public=public,
              reason='結構型別、具名欄位或建構值無效' if public else '字串結構需要顯式移交')
        probe(make + 'var b:Note=a.move()\nreturn a.n', False, prefix=note, public=public)
    for literal in ['""', '"甲"', r'"*\"\\\n"', '"# }"', '"??!"']:
        prefix = 'struct Note{var text:str=' + literal + '\nvar flag:bool=false\nconst tail:str="*"}'
        probe(make + 'var b:Note=Note()\nif(b.flag){return 0}else{return a.tail[0][0]}', prefix=prefix)
    for size in (2047, 2048, 2049):
        prefix = 'struct Note{var text:str="' + 'a' * size + r'\"*"}'
        probe(make + 'return 42', prefix=prefix, execute=False)
    for kind, bad in [('str', '1'), ('bool', '42'), ('float', 'true'), ('int', 'false')]:
        probe('return 0', False, prefix=f'struct Note{{var text:{kind}={bad}}}')
    probe('return 0', False, prefix='struct Note{var n:int=4.2}', public=True,
          reason='結構欄位型別或預設值缺少有效證明')

    probe('var c:Cell=Cell(n=1)\nc.n=42\nreturn c.n', prefix='struct Cell{var n:int}')
    probe('var text:str="x"\ntext[0]="*"\nreturn text[0][0]')
    probe('if(true){return 42}else{return 1}')
    probe('if(false){return 1}\nreturn 42', public=False)
    for body in [
        'if(true){return 42}',
        'if(true){return 42',
        'try{return 42}except EvaluationError{return 0',
        'var n:int\nif(true){n=42}\nreturn n',
        'if(true){var x:int=42}\nreturn x',
        'var x:Optional[int]=42\nif(x!=none){return x+0}\nreturn 0',
        'var x:Optional[str]="*"\nif(x!=none){return x[0][0]+1}\nreturn 0',
        'var x:Optional[int]=42\nif(x is int){return x}\nreturn 0',
        'var x:Optional[int]=42\nif(x!=none){if(x is str){return 1}}\nreturn 0',
        'var x:Optional[int]=42\nif(x!=none){var n:int=1\nif(x is int){return x}}\nreturn 0',
        'var n:int=1\nn==1\nreturn 42',
        'var text:str="*"\nif(false){var b:str=text.move()}\nreturn 42',
    ]:
        for public in (False, True):
            probe(body, False, public=public)
    probe('if(true){var s:str="}', False, compact=False, reason='字串未結束')
    for body in [
        '"""fn bad(x:int,x:int)->int { ( } #\r\n中\r}}"""\nreturn 42',
        '""""""return"""跨行\n單引號 " 雙引號 "" 結束"""42',
        'if(true){""" } else { """return 42}else{return 0}',
        'var text:str="a\\"b"\n"""# {"""\nreturn 42',
    ]:
        for public in (False, True):
            probe(body, public=public)
    probe('var n:int=42\n"""不吞掉實際換行"""return n', public=True)
    probe('var n:int=42"""不插入\n語句換行"""return n', False, public=True, reason='語句之間必須換行')
    probe('try{return await bad()} except EvaluationError{return 42}',
          prefix='async fn bad()->int{return 1/0}')
    probe('try{try{return await bad()} except EvaluationError{return 1/0}} '
          'except EvaluationError{return 42}', prefix='async fn bad()->int{return 1/0}')
    for tail in ('"""', '"""abc""', '"""中\r\n# }'):
        probe(tail, False, reason=':3:1: 語法錯誤: 多行註解缺少結束標記')
    for depth in (190, 191):
        probe('while(false){' * depth + '}' * depth + '\nreturn 42', depth == 190,
              execute=False, reason='' if depth == 190 else '迴圈巢狀過深')

    # 裸檔語法以右大括號所在的位元組欄位標示空區塊。
    for body, location, message in [
        ('', '3:1', '語句區塊至少必須有一條語句'),
        ('if(true){}\nreturn 42', '2:10', '語句區塊至少必須有一條語句'),
        ('if(true){return 1}else{}\nreturn 42', '2:24', '語句區塊至少必須有一條語句'),
        ('if(true){\r\nif(false){ # } {\r\n}\r\n}\r\nreturn 42', '4:1', '語句區塊至少必須有一條語句'),
        ('var n:int=42', '3:2', '函式最外層最後一條語句必須為明確 return'),
        ('if true{return 42}else{return 0}', '2:4', 'if 與 else if 條件須有完整圓括號'),
    ]:
        path.write_text('fn main()->int{\n' + body + '\n}\n', encoding='utf-8')
        for binary in (seed, rebuilt):
            checked = invoke(binary, 'check-single', path)
            if checked != (1, '', f'{path}:{location}: 語法錯誤: {message}\n'):
                raise AssertionError((body, checked))

    # 一般模組與裸檔均保留來源身分，即使診斷跨行或切換來源。
    path.write_text('fn main()->int{\r\n"未閉合\r  """ }\n}', encoding='utf-8')
    for binary in (seed, rebuilt):
        expected = (f'{path}:1:15: 語法錯誤: 區塊左大括號缺少右大括號\n'
                    f'{path}:2:1: 語法錯誤: 字串缺少結束雙引號\n'
                    f'{path}:3:3: 語法錯誤: 多行註解缺少結束標記\n')
        if invoke(binary, 'check-single', path) != (1, '', expected):
            raise AssertionError(('錯誤順序', binary))
    path.write_text('import missing\nfn main()->int{return 42}', encoding='utf-8')
    missing = path.with_name('missing.voil')
    for binary in (seed, rebuilt):
        expected = f'{path}:1:1: 匯入失敗：{missing}: 檔案讀取錯誤（NotFound）\n'
        if invoke(binary, 'check', path) != (1, '', expected):
            raise AssertionError(('匯入診斷', binary))

    if lexer:
        # 即使註解文字形似關鍵字，也不能把其中一段冒充原始記號。
        path.write_text('#fn ( }\r\n"""fn fake() { #\n}"""fn main()->int{ # " }\rreturn 42\n}#尾端',
                        encoding='utf-8')
        rows = path.with_suffix('.tokens')
        data = subprocess.check_output([lexer, path, '--compact'], encoding='utf-8', timeout=10)
        for tokens, accepted in [(data, True), ('1 1 3\n' + data, False), ('1 12 14\n' + data, False),
                                 ('4 9 11\n' + data, False), (data.split('\n', 1)[1], False)]:
            rows.write_text(tokens, encoding='utf-8')
            result = subprocess.run([rebuilt, 'emit-c', path, '--tokens', rows],
                                    capture_output=True, encoding='utf-8', timeout=20)
            if accepted:
                if (result.returncode, result.stdout, result.stderr) != invoke(seed, 'emit-c', path):
                    raise AssertionError(('註解後的記號未對齊', result.stderr))
            elif result.returncode != 1 or result.stdout or '記號與來源位置不符' not in result.stderr:
                raise AssertionError(('不應接受註解內或缺失的記號', result))
