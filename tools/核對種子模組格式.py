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
