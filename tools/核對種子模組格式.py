"""核對兩代種子的匯入、插值及 Optional 候選規則。"""
import subprocess
import sys
import tempfile
from pathlib import Path


def compare(path, source, valid, reason=''):
    path.write_text(source, encoding='utf-8')
    # 命令列診斷可能改寫低階錯誤。分別核對兩代，且產碼失敗時不得留下部分 C。
    for mode in (('emit-c',) if valid else ('check', 'emit-c')):
        results = []
        for compiler in (seed, rebuilt):
            r = subprocess.run([compiler, mode, path], capture_output=True, encoding='utf-8', timeout=20)
            results.append((r.returncode, r.stdout, r.stderr))
        code, out, err = results[0]
        if (results[0] != results[1] or code != int(not valid) or bool(out) != valid
                or bool(err) == valid or (mode == 'check' and reason not in err)):
            raise AssertionError((source, mode, [(rc, stderr) for rc, _, stderr in results]))


seed, rebuilt = sys.argv[1:]
library = 'fn f()->int{return 42}'
alias_error = '無效或重複的匯入名稱'
modules = [
    ('f from lib as g', library, ''),
    ('f from lib as g', 'fn h()->int{return 42}\nfn f()->int{return h()}', ''),
    ('_f from lib as g', 'fn _f()->int{return 42}', alias_error),
    ('f from lib as main', library, alias_error),
    ('f from lib as g\nimport f from lib as g', library, alias_error),
    ('f from lib as g', library + '\nfn main()->int{return 0}', '匯入模組不可包含 main'),
    ('f from lib as g', 'fn f(x:float,y:float)->float{return x}', '具名匯入需要'),
    ('missing from lib as g', library, '未知模組成員'),
    ('f from lib as g', 'fn f()->int{return missing()}', '模組內有未知呼叫'),
    ('f from lib as g', 'fn f()->int{if(missing()){return 1}else{return 0}}', '模組內有未知布林呼叫'),
]
formats = [
    ('x', True), ('x:.0f', True), ('x:.0000016f', True), ('x:.17f', False),
    ('x:.f', False), ('x:.2x', False), ('n:x', True), ('n:d', True),
    ('n:s', False), ('s:s', True), ('s:x', False), ('b', True), ('b:d', False),
]
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory) / 'main.voil'
    for names, contents, error in modules:
        path.with_name('lib.voil').write_text(contents + '\n', encoding='utf-8')
        compare(path, 'import ' + names + '\nfn main()->int{return g()}\n', not error, error)
    # 首筆匯入在外層讀取，後續別名、兩種共享宣告及結構各有自己的分段游標。
    lib = path.with_name('lib.voil')
    prefix = ''.join(f'import f from lib as a{i}\r\n' for i in range(2049))
    integers = ''.join(f'share n{i}:int={i}\n' for i in range(2049))
    strings = ''.join(f'share s{i}:str="字"\n' for i in range(2049))
    records = ''.join(f'struct Box{i}{{var n:int}}\n' for i in range(2049))
    entry = 'fn main()->int{return g()}\n'
    lib.write_text(integers + strings + records + library, encoding='utf-8')
    compare(path, prefix + 'import f from lib as g\r\n' + entry, True)
    compare(path, prefix + 'import f from lib as a0\r\n' + entry, False, alias_error)
    compare(path, prefix + 'import missing from lib as g\r\n' + entry, False, '未知模組成員')
    for contents, reason in (
        (integers + 'share n0:int=1\n', '重複共享整數'),
        (strings + 'share s0:str="字"\n', '重複共享字串'),
        (records + 'struct Box0{var n:int}\n', '重複結構'),
    ):
        lib.write_text(contents + library, encoding='utf-8')
        compare(path, 'import f from lib as g\n' + entry, False, reason)

    for expr, valid in formats:
        compare(path, 'fn main()->int{\nconst x:float=2.125\nconst b:bool=true\n'
                'const s:str="*"\nvar n:int=42\nconst out:str=f"{' + expr +
                '}"\nreturn out[0][0]\n}', valid)
    for types in ('int', 'float', 'str,int,bool', '', 'int,int', 'float,bool', 'str,float'):
        compare(path, 'fn main()->int{\nvar v:Optional[' + types + ']=none\nreturn 42\n}',
                types in ('int', 'float', 'str,int,bool'))

    for declarations, reason in [
        ('share n:int=-9223372036854775808', ''),
        ('share n:int=9223372036854775807', ''),
        ('share n:int=0\nshare t:str="*"\nshare u:str="中文"', ''),
        ('share n:int=1\nshare n:int=2', '重複共享整數'),
        ('share t:str="x"\nshare t:str="y"', '重複共享字串'),
    ]:
        compare(path, declarations + '\nfn main()->int{return 42}\n', not reason, reason)
    path.with_name('lib.voil').write_text('share n:int=42\nshare t:str="*"\nfn f()->int{return n}\n',
                                         encoding='utf-8')
    compare(path, 'import n from lib as value\nfn main()->int{return value}\n', True)

    lexer = Path(__file__).resolve().parents[1] / 'bootstrap' / 'lexer'
    scanner = (lexer / 'scanner.voil').read_text(encoding='utf-8')
    entry = (lexer / 'main.voil').read_text(encoding='utf-8')
    module = path.with_name('scanner.voil')
    # 名稱存在但不可見，和查無名稱分開驗收。
    for private, ref, reason in [
        (scanner.replace('Token', '_Token'), 'Token', '未知或私有結構'),
        (scanner.replace('fn scan(', 'fn _scan('), 'scan', '未知或私有清單函式'),
    ]:
        if private == scanner:
            raise AssertionError(ref)
        module.write_text(private, encoding='utf-8')
        compare(path, entry.replace('scanner.' + ref, 'scanner._' + ref), False, reason)
    module.write_text(scanner, encoding='utf-8')
    compare(path, entry, True)
    compare(path, entry.replace('arg(0)', 'arg(2)').replace('== 1', '>= 3'), True)
    for original, replacement, reason in [
        ('var tokens:', 'var data:', '重複清單名稱'),
        ('scanner.Token', 'scanner._Hidden', '未知或私有結構'),
        ('scanner.scan', 'scanner._scan', '未知或私有清單函式'),
        ('scanner.scan', 'other.scan', '名稱或型別不符'),
        ('read_bytes(path)', 'read_bytes(other)', '名稱或型別不符'),
        ('data.move()', 'other.move()', '名稱或型別不符'),
        ('len(tokens)', 'len(data)', '名稱或型別不符'),
        ('tokens[i]', 'tokens[j]', '名稱或型別不符'),
        ('const kind:', 'const token:', '重複借用名稱'),
        ('token.kind', 'other.kind', '名稱或型別不符'),
        ('token.kind', 'token._kind', '私有欄位'),
    ]:
        compare(path, entry.replace(original, replacement, 1), False, reason)
    compare(path, entry + '\nfn extra()->int{return 0}\n', False, '入口後有多餘宣告')
    module.write_text('struct Other{var n:int}\n' + scanner, encoding='utf-8')
    compare(path, entry.replace('scanner.Token', 'scanner.Other'), False, '清單返回型別不符')

    # 由實際掃描器覆蓋清單函式的旗標、借用、追加與移交。
    compare(path, scanner, True)
    for original, replacement, reason in [
        ('stream:bool', 'lines:bool', '重複形參'),
        ('list[Token]', 'list[Unknown]', '掃描器清單需要純整數結構'),
        ('len(data)', 'len(other)', '需要整數清單'),
        ('var i:int', 'const i:int', '需要可變整數'),
        ('with data[i]', 'with other[i]', '需要輸入清單'),
        ('as first{ b = first', 'as first{ first = b', '需要可變整數'),
        ('var tokens:', 'const tokens:', '需要唯一的頂層結果清單'),
        ('var tokens:list[Token]', 'var tokens:list[Other]', '返回清單型別不符'),
        ('tokens.append(Token', 'tokens.append(Other', '追加元素型別不符'),
        ('kind=kind,start=start', 'kind=kind,kind=start', '重複欄位'),
        ('start=start,end=i', 'start=start', '需要完整欄位'),
        ('{kind} {start}', '{kind},{start}', '需要空白分隔'),
        ('stdout(row)', 'stdout(other)', '需要輸出剛建立的字串'),
        ('return tokens.move()', 'return data.move()', '需要移交結果清單'),
        ('return tokens.move()', 'return tokens.move() extra', '清單移交後需要結束函式'),
        ('return tokens.move()', '', '缺少清單返回'),
    ]:
        if original not in scanner:
            raise AssertionError(original)
        compare(path, scanner.replace(original, replacement, 1), False, reason)

    prefix = 'struct T{var x:int}\nfn scan(data:list[int],flag:bool)->list[T]{\nvar result:list[T]=[]\n'
    suffix = '\nreturn result.move()\n}\n'
    compare(path, prefix + 'with data[0] as x{var y:int=x}\nvar y:int=1\nresult.append(T(x=y))' + suffix, True)
    compare(path, prefix + 'if(flag){var y:int=1}\ny=2' + suffix, False, '需要可變整數')
    for depth in [191, 192]:
        body = 'if(flag){' * depth + '}' * depth
        compare(path, prefix + body + suffix, depth == 191, '' if depth == 191 else '區塊過深')

    path.with_name('lib.voil').write_text('struct Box{var n:int}\nfn f()->int{return 1}\n', encoding='utf-8')
    qualified = 'import lib\nfn main()->int{\n'
    named = 'import Box from lib as B\nfn main()->int{\n'
    compare(path, named + 'var a:B=B(n=42)\nvar b:B=a.move()\nreturn b.n\n}', True)
    compare(path, qualified + 'var a:lib.Box=lib.Box(n=42)\nvar b:lib.Box=a\nreturn b.n\n}', True)
    entries = qualified + 'var xs:list[lib.Box]=[]\nxs.append('
    tail = '(n=42))\nwith xs[0] as v{return v.n}\n}'
    compare(path, entries + 'lib.Box' + tail, True)
    compare(path, entries + 'Box' + tail, False, '匯入結構需要模組名稱')
    compare(path, entries + 'lib.Other' + tail, False, '結構元素型別不符')


    # 多個具名匯入維持原表順序，結構別名與純量函式各自映射。
    path.with_name('lib.voil').write_text(
        'struct Box{var n:int}\nstruct Other{var n:int}\n'
        'fn first()->int{return 40}\nfn second()->int{return 2}\n', encoding='utf-8')
    prefix = 'import Box from lib as B\nimport Other from lib as O\n'
    compare(path, prefix + 'fn main()->int{var a:B=B(n=40)\nvar b:O=O(n=2)\nreturn a.n+b.n}', True)
    compare(path, prefix + 'fn main()->int{var a:B=O(n=42)\nreturn a.n}', False)
    compare(path, 'import first from lib as a\nimport second from lib as b\nfn main()->int{return a()+b()}', True)

    # 模組限定、私有成員及回傳型別依序判定，無呼叫括號的移交仍從原名稱讀起。
    make = 'fn make()->list[int]{var a:list[int]=[42]\nreturn a.move()}\n'
    path.with_name('lib.voil').write_text(
        make + make.replace('make', '_hide') + 'fn other()->int{return 42}\n', encoding='utf-8')
    for call, reason in [
        ('lib.make()', ''), ('lib # 註解\r\n. make ()', ''), ('x.move()', ''),
        ('lib._hide()', '未知或私有清單函式'), ('lib.unknown()', '未知或私有清單函式'),
        ('lib.other()', '需要同型容器結果函式'), ('make()', '需要同型容器結果函式'),
    ]:
        compare(path, 'import lib\nfn main()->int{\nvar x:list[int]=[]\nvar a:list[int]=' +
                call + '\nreturn a.pop()\n}', not reason, reason)

    for kind in ('int', 'int,bool', 'bool', 'str', 'float'):
        valid = kind in ('int', 'int,bool')
        compare(path, 'fn some()->Optional[int]{return 42}\nfn main()->int{\nvar x:Optional[' +
                kind + ']=some()\nreturn 42\n}', valid, '' if valid else 'Optional 返回候選不符')

    factory = 'struct Box{var n:int}\nfn make()->Box{var b:Box=Box(n=42)\nreturn b.move()}\n'
    caller = 'fn main()->int{var b:Box=make()\nreturn b.n}'
    compare(path, factory + caller, True)
    compare(path, factory.replace('return b.move()', 'return b') + caller, False)


    # 具名匯入依類別篩選，仍保留區域字串對同名匯入的遮蔽。
    path.with_name('lib.voil').write_text(
        'share number:int=42\nshare message:str="*"\nfn answer()->int{return 42}\n', encoding='utf-8')
    compare(path, 'import number from lib as n\nfn main()->int{return n}', True)
    compare(path, 'import answer from lib as n\nfn main()->int{return n}', False)
    compare(path, 'import number from lib as n\nfn main()->int{return n()}', False)
