"""核對兩代種子的匯入、插值及 Optional 候選規則。"""
import subprocess
import sys
import tempfile
from pathlib import Path


def compare(path, source, valid, reason=''):
    path.write_text(source, encoding='utf-8')
    mode = 'emit-c' if valid else 'check'
    results = []
    for compiler in (seed, rebuilt):
        r = subprocess.run([compiler, mode, path], capture_output=True, encoding='utf-8', timeout=20)
        results.append((r.returncode, r.stdout, r.stderr))
    code, out, err = results[0]
    if (results[0] != results[1] or code != int(not valid) or bool(out) != valid
            or bool(err) == valid or reason not in err):
        raise AssertionError((source, [(rc, stderr) for rc, _, stderr in results]))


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
