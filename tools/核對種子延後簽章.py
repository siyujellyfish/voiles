"""比較初代 C 驗證與重建後的 Voiles 驗證，含多個錯誤的優先順序。"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

compilers = sys.argv[1:3]
lexer = sys.argv[3] if len(sys.argv) > 3 else None
text_fn = 'fn f(n:str)->int{return 42}'
int_fn = 'fn f()->int{return 42}'
bool_fn = 'fn f()->bool{return true}'
branch = 'if(f()){return 1}else{return 0}'
cases = [
    (text_fn, 'return f(n="a")', ''),
    (text_fn, 'return f("a") + f(n="b")', ''),
    (bool_fn, branch, ''),
    (int_fn, 'return f()', ''),
    (int_fn, branch, '呼叫需要 bool 返回函式'),
    (bool_fn, 'return f(1)', '呼叫需要 int 返回函式'),
    (text_fn, 'return f()', '實參數量不符'),
    (int_fn, 'return f(1)', '實參數量不符'),
    (text_fn, 'return f(x=1)', '未知具名參數'),
    (text_fn, 'return f(n=1)', '實參型別不符'),
    (text_fn, 'return f("a") + f(1)', '實參型別不符'),
    (text_fn, 'return missing() + f(1)', '實參型別不符'),
    (int_fn, 'return missing()', '呼叫未宣告函式'),
    (int_fn, 'return missing(1)', '實參數量不符'),
]
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory) / 'main.voil'
    for fn, body, message in cases:
        main = 'fn main()->int{' + body + '}'
        for lines in ((main, fn), (fn, main)):
            path.write_text('\n'.join(lines) + '\n', encoding='utf-8')
            expected = f'{path}:3:1: {message}\n' if message else ''
            for compiler in compilers:
                result = subprocess.run([compiler, 'check', path], capture_output=True,
                                        encoding='utf-8', timeout=10)
                if (result.returncode, result.stdout, result.stderr) != (int(bool(message)), '', expected):
                    raise AssertionError((lines, expected, result))

    # 每層呼叫各自記錄已指定的槽位。混用位置與具名引數時也需檢查重複。
    for args, diagnostic in [
        ('right=8,left=50', ''),
        ('50,right=8', ''),
        ('50,left=8', '36: 重複具名引數'),
        ('right=8,50', '36: 具名引數之後需要參數名稱'),
        ('right=8,right=50', '42: 重複具名引數'),
        ('a=8,left=50', '30: 未知具名引數'),
        ('left=50,a=8', '38: 未知具名引數'),
        ('left=50,right=diff(right=2,left=10)', ''),
        ('right=diff(10,2),left=50', ''),
        ('left=50,right=diff(right=2,10)', '55: 具名引數之後需要參數名稱'),
    ]:
        path.write_text('fn diff(left:int,right:int)->int{return left-right}\n'
                        'fn main()->int{return diff(' + args + ')}\n', encoding='utf-8')
        for compiler in compilers:
            # 初代解析器在隔離驗收中已移離執行期，僅由後代實際執行。
            mode = 'run' if not diagnostic and compiler == compilers[-1] else 'check'
            result = subprocess.run([compiler, mode, path], capture_output=True, encoding='utf-8', timeout=15)
            expected = (1, '', f'{path}:2:{diagnostic}\n') if diagnostic else (0, '42\n' if mode == 'run' else '', '')
            if (result.returncode, result.stdout, result.stderr) != expected:
                raise AssertionError((args, expected, result))

    # 同名目標、跨越擴容邊界、前向呼叫與巢狀實參必須指回正確的 return。
    public = dict(os.environ, VOILES_PUBLIC_CLI='1')
    for count in (0, 31, 32, 33, 65):
        before = ''.join(f'var n{i}:int = convert("42")\n' for i in range(count))
        for expr in ('convert(1)', 'convert()', 'convert(make(1))', 'flag()'):
            source = ('fn main()->int{\n' + before + '  return ' + expr + '\n}\n'
                      'fn convert(s:str)->int{return s.to_int()}\n'
                      'fn make()->str{return "42"}\nfn flag()->bool{return true}\n')
            path.write_text(source, encoding='utf-8')
            expected = (1, '', f'{path}:{count+2}:3: 靜態錯誤: 需要已驗證的 int 返回值\n')
            for compiler in compilers:
                result = subprocess.run([compiler, 'emit-c', path], env=public, capture_output=True,
                                        encoding='utf-8', timeout=15)
                assert (result.returncode, result.stdout, result.stderr) == expected, (expr, expected, result)

    def verify_signature(lines, accepted, *, compact=False):
        path.write_text('\n'.join(lines) + '\n', encoding='utf-8')
        outputs = [subprocess.run([c, 'emit-c', path], capture_output=True, encoding='utf-8', timeout=15)
                   for c in compilers]
        if compact and lexer:
            rows = path.with_suffix('.tokens')
            with rows.open('w', encoding='utf-8') as stream:
                subprocess.run([lexer, path, '--compact'], stdout=stream, check=True, timeout=10)
            outputs.append(subprocess.run([compilers[-1], 'emit-c', path, '--tokens', rows],
                                          capture_output=True, encoding='utf-8', timeout=15))
        for result in outputs:
            if (result.returncode != int(not accepted) or bool(result.stderr) == accepted or
                    bool(result.stdout) != accepted or
                    (result.stdout, result.stderr) != (outputs[0].stdout, outputs[0].stderr)):
                raise AssertionError((lines, [r.stderr for r in outputs]))
        if accepted:
            actual = subprocess.run([compilers[-1], 'run', path], capture_output=True, encoding='utf-8', timeout=15)
            if (actual.returncode, actual.stdout, actual.stderr) != (0, '42\n', ''):
                raise AssertionError((lines, actual))

    # 單一等號才是名稱分隔。註解、跨行及巢狀呼叫不能改變辨識或拒絕位置。
    predicate = 'fn f(b:bool,n:int)->int{if(b){return n}else{return 0}}'
    for args, valid in [
        ('x==1,n=42', True), ('x!=0,n=42', True), ('n=42,b=x==1', True),
        ('x # 註解\r\n ==1,n # 註解\r\n=42', True),
        ('x """ 註解 """ ==1,n=42', True), ('x==1,n=f(x==1,n=42)', True),
        ('n=42,x==1', False), ('b=x==1,b=42', False), ('x = = 1,n=42', False),
    ]:
        main = 'fn main()->int{\nvar x:int=1\nreturn f(' + args + ')\n}'
        for lines in ((main, predicate), (predicate, main)):
            verify_signature(lines, valid, compact=True)
    for arg, valid in [
        ('n # 註解\r\n="a"', True), ('s # 註解\r\n', True), ('s.move()', True),
        ('n=="a"', False), ('x="a"', False),
    ]:
        main = 'fn main()->int{\nvar s:str="a"\nreturn f(' + arg + ')\n}'
        for lines in ((main, text_fn), (text_fn, main)):
            verify_signature(lines, valid, compact=True)

    # 比對前向與一般宣告的實際產碼，涵蓋布林不佔用一般槽位的情形。
    for fn, body in [
        ('fn f(b:bool,n:int)->int{if(b){return n}else{return 0}}', 'return f(n=42,b=true)'),
        ('fn f(a:int,b:bool,c:int)->int{if(b){return a+c}else{return 0}}', 'return f(40,true,2)'),
        ('fn f(a:int,)->int{return a}', 'return f(42,)'),
        ('fn f(a:int)->bool{return a==1}', 'if(f(1)){return 42}else{return 0}'),
        ('fn f(a:float,b:int)->int{return b}', 'return f(0.5,42)'),
        ('fn f(a:bool,b:list[int],c:int)->int{if(a){return len(b)+c}else{return 0}}',
         'var xs:list[int]=[1,2]\nreturn f(true,xs.move(),40)'),
        ('fn f(a:Optional[int])->int{if(a!=none){return a}\nreturn 0}', 'return f(42)'),
        ('fn f(a:int)->Optional[int]{return a}', 'var x:Optional[int]=f(42)\nif(x!=none){return x}\nreturn 0'),
        ('fn f(a:int,b:int)->list[int]{var xs:list[int]=[a+b]\nreturn xs.move()}',
         'var xs:list[int]=f(b=2,a=40)\nreturn xs.pop()'),
        ('fn f()->list[int]{var xs:list[int]=[42]\nreturn xs.move()}\n'
         'fn wrap()->list[int]{return f()}', 'var xs:list[int]=wrap()\nreturn xs.pop()'),
        ('fn f()->Optional[int]{return 42}\nfn wrap()->Optional[int,bool]{return f()}',
         'var x:Optional[int,bool]=wrap()\nif(x!=none){return 42}\nreturn 0'),
        ('fn f()->list[int]{var x:list[int]=[42]\nreturn x.move()}', 'var xs:list[int]=f()\nreturn xs.pop()'),
        ('fn f(a:dict{str,int})->int{with a["x"] as n {return n}}',
         'var d:dict{str,int}={"x":42}\nreturn f(d.move())'),
        ('fn f(a:int,b:int)->none{return none}\nfn relay()->none{return f(b=2,a=40)}',
         'relay()\nreturn 42'),
        ('fn f(a:int,b:int)->none{return none}\nfn relay()->none{if(true){return f(40,2)}\nreturn none}',
         'relay()\nreturn 42'),
        ('fn f(a:int)->none{return none}', 'f(1)\nreturn 42'),
        ('fn f(a:int)->str{return "*"}', 'return 42'),
    ]:
        main = 'fn main()->int{\n' + body + '\n}'
        for lines in ((main, fn), (fn, main)):
            verify_signature(lines, True, compact=True)

    # 簽章與實參可以用不同的候選順序。先預掃描再重讀宣告，型別必須一致。
    for fn, body, valid in [
        ('fn f(x:list[Optional[bool,int]])->int{return len(x)+40}',
         'var v:list[Optional[int,bool]]=[1,true]\nreturn f(v.move())', True),
        ('fn f(x:dict{str,Optional[str,bool]})->int{return len(x)+40}',
         'var v:dict{str,Optional[bool,str]}={"a":true,"b":"b"}\nreturn f(x=v.move())', True),
        ('fn f(x:Optional[bool,int])->int{if(x!=none){return 42}\nreturn 0}',
         'return f(x=42)', True),
        ('fn f(x:list[Optional[float]])->int{return len(x)+40}',
         'var v:list[Optional[float]]=[1.2,none]\nreturn f(x=v.move())', True),
        ('fn f(x:Optional[int,bool])->Optional[bool,int]{return x.move()}',
         'var v:Optional[bool,int]=f(1)\nreturn 42', True),
        ('fn f(x:list[Optional[int]])->int{return len(x)+40}',
         'var v:list[Optional[bool]]=[true,false]\nreturn f(x=v.move())', False),
        ('fn f(x:Optional[int,str])->int{return 42}', 'return f(x=1)', False),
    ]:
        main = 'fn main()->int{\n' + body + '\n}'
        for lines in ((main, fn), (fn, main)):
            verify_signature(lines, valid, compact=True)

    # 兩個擁有資源的引數與布林、整數混合，依來源順序求值再按簽章傳入。
    fn = 'fn f(x:int,y:bool,z:list[int],v:Optional[int])->int{if(y){return x+len(z)}else{return 0}}'
    for args, valid in [
        ('40,true,xs.move(),42', True),
        ('v=42,z=xs.move(),y=true,x=40', True),
        ('40,v=42,y=true,z=xs.move()', True),
        ('40,true,xs,42', False),
        ('40,true,xs.move(),xs.move()', False),
        ('40,true,xs.move(),v=42,v=1', False),
        ('40,true,xs.move()', False),
    ]:
        main = 'fn main()->int{\nvar xs:list[int]=[1,2]\nreturn f(' + args + ')\n}'
        for lines in ((fn, main), (main, fn)):
            verify_signature(lines, valid)

    # 具名呼叫按來源順序讀取，後續實參不可再讀取或移交同一個容器。
    fn = 'fn f(a:list[int],b:list[int],n:int)->int{return len(a)+len(b)+n}'
    for args, valid in [
        ('n=len(xs)+38,b=ys.move(),a=xs.move()', True),
        ('xs.move(),ys.move(),len(xs)+38', False),
        ('b=xs.move(),n=39,a=xs.move()', False),
        ('xs.move(),ys.move(,39', False),
        ('xs.move(),ys.copy(),39', False),
    ]:
        main = 'fn main()->int{\nvar xs:list[int]=[1]\nvar ys:list[int]=[2,3]\nreturn f(' + args + ')\n}'
        for lines in ((fn, main), (main, fn)):
            verify_signature(lines, valid)

    # 內部種子的字串混合多參數仍須先宣告。公開入口另由核對種子公開簽章.py 驗證。
    for params, expr, args, valid in [
        ('a:str,b:int', 'b', '"a",42', True),
        ('a:int,b:str', 'a', '42,"a"', True),
        ('a:str,b:str', '42', '"a","b"', True),
        ('a:str,b:int', 'b', 'b=42,a="a"', True),
        ('a:str,b:bool', '42', '"a",true', False),
        ('a:str,a:int', '42', '"a",42', False),
    ]:
        fn = f'fn f({params})->int{{return {expr}}}'
        main = f'fn main()->int{{return f({args})}}'
        for lines, accepted in [((fn, main), valid), ((main, fn), False)]:
            verify_signature(lines, accepted)

    # 借用以持有者為準，獨立呼叫之間不得共用暫存。比較實際 C 或完整診斷。
    pair = 'fn f(a:str,b:str)->int{return 42}'
    prefix = 'fn main()->int{\nvar x:str="*"\nvar y:str="*"\n'
    for args, valid in [
        ('x,x', True), ('b=y,a=x.move()', True), ('b=y.move(),a=x', True),
        ('b=x,a=x.move()', False), ('a=x.move(),b=x', False),
        ('x,x[0]', False), ('x,y[0]', True), ('x,x[0]="*"', False),
        ('b=x,a=alias.move()', False), ('alias,x.move()', False),
        ('x.move(),alias', False), ('x,alias', True), ('x # 註解\r\n, y', True),
    ]:
        alias = 'const alias:str=x.borrow()\n' if 'alias' in args else ''
        verify_signature((pair, prefix + alias + 'return f(' + args + ')\n}'), valid)
    verify_signature((pair, prefix + 'var n:int=f(x,y)\nreturn f(x.move(),y.move())\n}'), True)
    consumer = 'fn f(a:str,b:int)->int{var z:str=a.move()\nreturn b}'
    for arg, valid in [('x', False), ('x.move()', True), ('"*"', True)]:
        verify_signature((consumer, prefix + 'return f(' + arg + ',42)\n}'), valid)

    for mask in ('int', 'bool', 'int,bool', 'str', 'float'):
        fn = 'fn f(a:Optional[' + mask + '],b:int)->int{return b}'
        for arg in ('true', 'false'):
            main = 'fn main()->int{\nreturn f(b=42,a=' + arg + ')\n}'
            verify_signature((fn, main), mask in ('bool', 'int,bool'))

    # 先掃描所有簽章再解析函式體。略過完整註解、字串、巢狀區塊及非函式宣告。
    for function in [
        'fn f(n:int)->int{if(true){return n}else{return 0}}',
        'fn """fn f(n:int)->int{}""" f(n:int)->int{return n}',
        'fn f(n:int)->int{var s:str="fn f(x:int,x:int)->int{ " \nreturn n}',
        'fn f(n:int)->int{if(n==0){return 42}else{return f(n-n)}}',
    ]:
        verify_signature(('fn main()->int{return f(42)}', function), True)
    for function in [
        'fn f(n:int,n:int)->int{return n}',
        'fn f(n:int)->int{return n}\nfn f(n:int)->int{return 0}',
        'fn f(n:int)->int{return n}\nfn g(n:int)->int{return missing(n)}',
        'fn f(n:int)->int{return n}\nfn g(n:int)->int{if(true){return n}',
    ]:
        verify_signature((function, 'fn main()->int{return 42}'), False)
    verify_signature(('fn answer()->bool{return true}', 'fn text()->str{return "*"}',
                      'fn main()->int{return 42}'), True)
    verify_signature(('fn f(n:int)->int{if(n==0){return 42}else{return g(n-n)}}',
                      'fn g(n:int)->int{return f(n)}', 'fn main()->int{return f(1)}'), True)


    # 多個預掃描簽章，依不同宣告位置查詢並保持具名參數對應。
    headers = tuple(f'fn helper{i}(n:int)->int{{return n}}' for i in range(65))
    verify_signature(('fn main()->int{return helper64(n=40)+helper0(2)}',) + headers, True)
    verify_signature(headers + ('fn main()->int{return helper64(n=40)+helper0(2)}',), True)
    verify_signature(headers + ('fn main()->int{return helper64(other=42)}',), False)
    verify_signature(headers + ('fn main()->int{return helper65(42)}',), False)


    # 多形參跨過一般小表規模，具名反序仍依宣告位置傳入。
    params = ','.join(f'p{i}:int' for i in range(65))
    fn = f'fn wide({params})->int{{return p0+p64}}'
    args = ','.join(f'p{i}={40 if i==0 else 2 if i==64 else 0}' for i in reversed(range(65)))
    verify_signature((fn, 'fn main()->int{return wide(' + args + ')}'), True)
    verify_signature(('fn main()->int{return wide(' + args + ')}', fn), True)
    verify_signature((fn, 'fn main()->int{return wide(' + args.replace('p0=40','p1=40') + ')}'), False)
    verify_signature((fn, 'fn main()->int{return wide(' + args.replace('p0=40','missing=40') + ')}'), False)

    # 形參掃描中斷後仍查到首項，同名函式則要保留前一段已登錄的簽章。
    def reject_header(text, location):
        path.write_text(text, encoding='utf-8')
        commands = [[compiler, 'emit-c', path] for compiler in compilers]
        if lexer:
            rows = path.with_suffix('.tokens')
            with rows.open('w', encoding='utf-8') as stream:
                subprocess.run([lexer, path, '--compact'], stdout=stream, check=True, timeout=30)
            commands.append([compilers[-1], 'emit-c', path, '--tokens', rows])
        expected = (1, '', f'{path}:{location}\n')
        for command in commands:
            result = subprocess.run(command, capture_output=True, encoding='utf-8', timeout=30)
            if (result.returncode, result.stdout, result.stderr) != expected:
                raise AssertionError((command, location, result.returncode, result.stderr[:200]))

    for count in (2047, 2048, 2049, 4097):
        params = ','.join(f'p{i}:int' for i in range(count))
        end = 'fn main()->int{return 42}\n'
        reject_header('fn wide(' + params + ',\r\n p0:bool)->int{return 0}\n' + end, '2:9: 重複形參')
        first = 'fn entry(n:int)->int{return n}\n'
        middle = ''.join(f'fn g{i}()->int{{return 0}}\n' for i in range(count))
        reject_header(first + middle + first + end, f'{count + 2}:21: 重複函式')
