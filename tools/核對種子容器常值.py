"""比較兩代容器產碼、分段交界的錯誤及精簡記號，超大產物分塊讀取。"""
from pathlib import Path
from tempfile import TemporaryDirectory
import filecmp
import os
import subprocess
import sys

first, rebuilt, lexer = sys.argv[1:]


def verify(body, *, valid=True, public=False, reason='', execute=False, compact=True):
    path.write_text('fn main()->int{\n' + body + '\n}\n', encoding='utf-8')
    env = dict(os.environ)
    if public:
        env['VOILES_PUBLIC_CLI'] = '1'
    if compact:
        with rows.open('w', encoding='utf-8') as stream:
            subprocess.run([lexer, path, '--compact'], stdout=stream, check=True, timeout=30)

    def emit(compiler, output, *flags):
        with output.open('w', encoding='utf-8') as stream:
            run = subprocess.run([compiler, 'emit-c', path, *flags], stdout=stream, stderr=subprocess.PIPE,
                                 env=env, timeout=45, encoding='utf-8')
        return run.returncode, run.stderr

    reference = emit(first, expected)
    code, err = reference
    if (code != int(not valid) or bool(expected.stat().st_size) != valid or bool(err) == valid
            or reason not in err):
        raise AssertionError((body[-120:], code, err[:300]))
    commands = [(rebuilt, ())]
    if compact:
        commands.extend((compiler, ('--tokens', rows)) for compiler in (first, rebuilt))
    for compiler, flags in commands:
        result = emit(compiler, actual, *flags)
        filecmp.clear_cache()
        if result != reference or not filecmp.cmp(expected, actual, shallow=False):
            raise AssertionError((compiler, flags, body[-120:], result, reference))
    if execute:
        run = subprocess.run([rebuilt, 'run', path], capture_output=True, timeout=30,
                             env=env, encoding='utf-8')
        if (run.returncode, run.stdout, run.stderr) != (0, '42\n', ''):
            raise AssertionError((body[-120:], run.returncode, run.stdout, run.stderr[:300]))


with TemporaryDirectory() as directory:
    root = Path(directory)
    path, rows = root / 'main.voil', root / 'main.tokens'
    expected, actual = root / 'first.c', root / 'actual.c'

    # 一段恰好結束、需要續讀、跨兩段。字典的子清單續讀時不可重讀鍵。
    for count in (2047, 2048, 2049, 4097):
        values = '1,' * (count - 1) + '42'
        pairs = '1:2,' * (count - 1) + '3:42'
        execute = count == 2049
        verify('var a:list[int]=[' + values + ']\nreturn a.pop()', execute=execute)
        verify('var d:dict{int,int}={' + pairs + '}\nwith d[3] as x{return x}', execute=execute)
        verify('var d:dict{str,list[int]}={"a":[' + values + '],"b":[]}\n'
               'with d["a"] as row{with row[' + str(count - 1) + '] as x{return x}}', execute=execute)
    for item, start, end in [('1', 'list[int]=[', ']'), ('1:2', 'dict{int,int}={', '}'),
                             ('1', 'list[list[int]]=[[', ']]')]:
        # 超過單機 500000 步。不建置數十 MB 的 C 產物，直接逐位元組比較。
        verify('var a:' + start + (item + ',') * 500000 + item + end + '\nreturn 42', compact=False)
        verify('var a:' + start + (item + ',') * 2048 + end + '\nreturn 42', valid=False)
        verify('var a:' + start + (item + ',') * 2048 + item + '\nreturn 42', valid=False)

    for public in (False, True):
        for body in [
            'var a:list[int]=[]\na.append(42)\nreturn a.pop()',
            'var d:dict{bool,int}={true:40}\nd.set(false,42)\nwith d[false] as x{return x}',
            'var k:str="a"\nvar d:dict{str,bool}={k:true}\nwith d[k] as x{if(x){return 42}}\nreturn 0',
            'var a:list[list[int]]=[[],[42]]\nwith a[1] as row{with row[0] as x{return x}}',
            'var d:dict{str,Optional[int]}={"x":none}\nd.set("x",42)\n'
            'with d["x"] as x{if(x!=none){return x}}\nreturn 0',
        ]:
            verify(body, public=public, execute=True)
        for body in ['var a:list[int]=[true]', 'var a:list[Optional[int]]=[false]',
                     'var a:list[Optional[float]]=[1]', 'var a:list[Optional[bool]]=[1.5]',
                     'var a:list[Optional[int]]=[' + '1,' * 2048 + ' # 分段\n"錯"]']:
            verify(body + '\nreturn 42', public=public, valid=False,
                   reason='容器常值與宣告型別不符' if public else '')
    for sign in ('+', '-'):
        verify('var a:list[int]=[]\na.append(1) ' + sign + ' 2\nreturn 42',
               public=True, valid=False, reason='此語句需要完整的容器方法呼叫')
