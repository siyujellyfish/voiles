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

    # 同名錯誤先於右側型別，未知結構清單回到宣告起點。跨段後只能提交一次。
    for body, reason in [
        ('var x:list[Unknown]=[]', ':2:1: 靜態錯誤: 容器需要具型別常值或有效的整筆移動來源'),
        ('var x:list[bool]=[true]\nvar x:list[Missing]=[]', ':3:6: 重複容器名稱'),
        ('var x:dict{int,Optional[int]}={}', ':2:24: Optional 容器型別尚未移植'),
        ('var x:list[int]=[' + '0,' * 2048 + '1]\nconst x:list[int]=[]', ':3:8: 重複容器名稱'),
    ]:
        verify(body + '\nreturn 42', public=True, valid=False, reason=reason)
    verify('var x:list[int]=[' + '0,' * 2048 + '1]\nx.append(42)\nreturn x.pop()',
           public=True, execute=True)

    # 第 2048 個逗號之後換段，註解和換行不得讓解析器把結尾當成空常值。
    for start, item, end, reason in [
        ('list[int]=[', '1,', ']', '逗號之後需要元素'),
        ('list[list[int]]=[[', '1,', ']]', '逗號之後需要元素'),
        ('dict{int,int}={', '{}:2,', '}', '逗號之後需要鍵值'),
    ]:
        values = ''.join(item.format(i) for i in range(2048))
        verify('var a:' + start + values + ' # 續讀\n' + end + '\nreturn 0',
               public=True, valid=False, reason=':3:1: 語法錯誤: ' + reason)

    # 公開入口每份常值獨立追蹤鍵。查詢和 set 仍可重用既有鍵。
    for declaration in (
        'var d:dict{str,int}={"甲":1,"甲":2}',
        'var d:dict{str,list[int]}={"x":[1],"x":[]}',
        'var d:dict{bool,int}={false:1,true:2,false:3}',
        'var d:dict{int,int}={' + ''.join(f'{i}:1,' for i in range(2048)) + '\n0:2}',
    ):
        verify(declaration + '\nreturn 0', public=True, valid=False,
               reason='靜態錯誤: 字典常值的鍵重複')
    verify('var a:dict{str,int}={"a":1}\nvar b:dict{str,int}={"a":2}\n'
           'a.set("a",40)\nwith a["a"] as x{with b["a"] as y{return x+y}}',
           public=True, execute=True)
    verify('var a:dict{str,int}={"a":1,"a":42}\nwith a["a"] as x{return x}', execute=True)
    long_key = '水' * 2049
    verify('var d:dict{str,int}={"' + long_key + '":1,"' + long_key + '":2}\nreturn 0',
           public=True, valid=False, reason='靜態錯誤: 字典常值的鍵重複')
    # 經過多段正常宣告與引號內的假關鍵字，仍只採真正的語句邊界。
    prefix = ''.join(f'var n{i}:int={i}\n' for i in range(410))
    verify(prefix + 'var label:str="} return var"\nvar x:str=42 return 0',
           public=True, valid=False, reason=':413:14: 語法錯誤: 語句之間必須換行')

    # 先填滿連續 2049 槽。8192 從第 0 槽開始，跨段後才找到空槽或同鍵。
    cluster = ''.join(f'{i}:1,' for i in range(2049))
    verify('var d:dict{int,int}={' + cluster + '8192:42}\nreturn 0', public=True)
    verify('var d:dict{int,int}={' + cluster + '8192:42,8192:1}\nreturn 0',
           public=True, valid=False, reason='靜態錯誤: 字典常值的鍵重複')
    # 長字串經多次擴容後仍可查到，尾端相異的鍵須能共存。
    middle = ''.join(f'"k{i}":1,' for i in range(130))
    text = 'var d:dict{str,int}={"' + long_key + '":1,' + middle + '"' + long_key + 'x":2'
    verify(text + '}\nreturn 0', public=True)
    verify(text + ',"' + long_key + '":3}\nreturn 0', public=True, valid=False,
           reason='靜態錯誤: 字典常值的鍵重複')

    # 函式開頭 8 個符號，錯誤宣告 6 個。將下一個關鍵字對準段尾兩側。
    early = 'var x:str=42\n'
    original = ':2:1: 靜態錯誤: 字串需要獨立初值'
    for position in (2047, 2048, 2049, 4097):
        pad = '0 ' * (position - 15)
        verify(early + pad + 'return 0', public=True, valid=False,
               reason=f':3:{len(pad)+1}: 語法錯誤: 語句之間必須換行')
        verify(early + '(' + pad + 'return 0)', public=True, valid=False, reason=original)
        verify(early + pad[:-2] + '} fn more()->int{', public=True, valid=False,
               reason=f':3:{len(pad)+1}: 語法錯誤: 頂層宣告之間必須換行')
    for tail in ('0 # } return\r\nreturn 0', '0 # var\rreturn 0', '0 returnValue',
                 '[0 var x]', '"} return var"', '0 + return 0'):
        verify(early + tail, public=True, valid=False, reason=original)
    for tail in ('"return" const z:int=0', '(0) var z:int=0', '[0] return 0'):
        verify(early + tail, public=True, valid=False, reason='語法錯誤: 語句之間必須換行')
