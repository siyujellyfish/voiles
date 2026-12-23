"""核對種子實際使用的原生介面、載入順序及兩代產碼，所有文字使用 UTF-8。"""
import argparse
from itertools import product
import os
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ('native_scalar.c', 'native_decimal.c', 'native_text.c', 'native_os.c', 'native_collection.c')


def contents(path):
    with path.open(encoding='utf-8', newline='') as stream:
        return stream.read()


def inventory(directory):
    source = ROOT / 'src' / 'struct_stage'
    writer = (source / 'native_c.rs').read_text(encoding='utf-8')
    for root in (directory, source):
        actual = {p.name for p in root.glob('native_*.c')}
        if actual != set(RUNTIME):
            raise AssertionError((root, '執行期清冊差異', actual ^ set(RUNTIME)))
    for name in RUNTIME:
        if f'include_str!("{name}")' not in writer:
            raise AssertionError(('Rust 端未嵌入', name))
        if contents(directory / name) != contents(source / name):
            raise AssertionError(('隨附執行期與來源不同', name))
    for header in ('seed_machine.h', 'seed_runtime.h'):
        if contents(directory / header) != contents(ROOT / 'bootstrap/stage0' / header):
            raise AssertionError(f'隨附種子標頭與來源不同：{header}')


def program(public, handler, decimal, text, collection, record, files, waits):
    # 依程式語意寫出預期依賴，不從產碼的旗標反推。
    headers = ['seed_runtime.h']
    if handler or public:
        headers.append('native_scalar.c')
    uses_text = text or collection or record or files
    if decimal or uses_text:
        headers.append('native_decimal.c')
    if uses_text:
        headers.extend(('seed_tables.h', 'native_text.c'))
    if files:
        headers.append('native_os.c')
    if collection:
        headers.append('native_collection.c')

    lines = []
    if record:
        lines.append('struct Row{var n:int\nvar value:str="*"}')
    if waits:
        lines.extend(('async fn job()->int{return 42}', 'fn relay()->int{return await job()}'))
    lines.extend(('fn main()->int{', 'var total:int=42'))
    if decimal:
        lines.extend(('const x:float=4.2', 'if(x!=4.2){return 0}'))
    if text:
        lines.extend(('var msg:str="甲"', 'const alias:str=msg.borrow()', 'const seen:int=alias[0][0]',
                      'var old:str=msg.move()', 'msg="*"', 'total=msg[0][0]', 'if(total!=42){return 1}'))
    if collection:
        lines.extend(('var xs:list[int]=[42]', 'var ys:list[int]=xs.move()', 'total=ys.pop()',
                      'if(total!=42){return 2}'))
    if record:
        lines.extend(('var first:Row=Row()', 'first.n=42', 'var second:Row=first.move()',
                      'total=second.value[0][0]', 'if(total!=42){return 3}'))
    if files:
        lines.extend(('total=file_len("input.txt")+40', 'if(total!=42){return 4}'))
    if handler:
        lines.extend(('total=0', 'try{total=1/0}except EvaluationError{total=42}', 'if(total!=42){return 5}'))
    if waits:
        lines.append('total=relay()')
    return '\n'.join(lines + ['return total', '}', '']), tuple(headers)


def run(directory, env, *command):
    result = subprocess.run(command, cwd=directory, env=env, capture_output=True, timeout=30)
    if result.returncode or result.stderr:
        raise AssertionError((command, result.returncode, result.stderr.decode('utf-8', errors='replace')))
    return result.stdout


def verify(seed, rebuilt, directory, exhaustive):
    inventory(rebuilt.parent)
    (directory / 'input.txt').write_text('xy', encoding='utf-8')
    source = directory / '介面 交叉驗證.voil'
    c = source.with_suffix('.c')
    exe = directory / 'native'
    checked = compiled = 0
    seen = set()
    for flags in product((False, True), repeat=8):
        public, handler, _, _, _, _, files, _ = flags
        if files and not public:
            continue
        env = os.environ.copy()
        env.pop('VOILES_PUBLIC_CLI', None)
        if public:
            env['VOILES_PUBLIC_CLI'] = '1'
        code, headers = program(*flags)
        source.write_text(code, encoding='utf-8')
        first, second = (run(directory, env, binary, 'emit-c', source) for binary in (seed, rebuilt))
        actual = tuple(re.findall(r'^#include "([^"]+)"', second.decode('utf-8'), re.MULTILINE))
        if first != second or actual != headers:
            raise AssertionError((flags, headers, actual, '兩代相同', first == second))
        checked += 1
        # 相同引入順序仍可能走不同的錯誤處理方式。各種組合至少執行一例。
        # 每個引入組合都實際執行同步及直接等待兩條路徑。
        key = (headers, public, handler, flags[-1])
        if not exhaustive and key in seen:
            continue
        seen.add(key)
        c.write_text(second.decode('utf-8'), encoding='utf-8')
        run(directory, env, 'cc', '-std=c11', '-O0', '-DVOILES_RUN', '-I', rebuilt.parent, c, '-o', exe)
        result = run(directory, env, exe)
        if result != b'42\n':
            raise AssertionError((flags, result))
        compiled += 1
    print(f'原生介面核對通過，兩代產碼 {checked} 組，編譯執行 {compiled} 組')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('seed', type=Path)
    parser.add_argument('rebuilt', type=Path)
    parser.add_argument('--all', action='store_true', help='編譯執行所有組合')
    args = parser.parse_args()
    with TemporaryDirectory() as temp:
        verify(args.seed.resolve(strict=True), args.rebuilt.resolve(strict=True), Path(temp), args.all)
