"""核對長鏈續讀、布林短路、掃描跨度與裸檔常值檢查。"""
import filecmp
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

first, rebuilt, lexer, logic_parser, *operators = sys.argv[1:]
env = dict(os.environ, VOILES_PUBLIC_CLI='1')


def source(body):
    path.write_text('fn main()->int{\n' + body + '\n}\n', encoding='utf-8')


def scan():
    with rows.open('w', encoding='utf-8') as output:
        subprocess.run([lexer, path, '--compact'], stdout=output, check=True, timeout=45)


def emit(binary, dest, mode, *args):
    with dest.open('w', encoding='utf-8') as output:
        run = subprocess.run([binary, mode, path, *args], stdout=output, stderr=subprocess.PIPE,
                             encoding='utf-8', env=env, timeout=60)
    return run.returncode, run.stderr


def check(body, *, valid=True, compact=True, execute=False, mode='emit-c'):
    source(body)
    ref = emit(first, expected, mode)
    if ref[0] != int(not valid) or bool(expected.stat().st_size) != valid or bool(ref[1]) == valid:
        raise AssertionError((body[-100:], ref))
    binaries = [first, rebuilt, *operators] if mode == 'emit-rust' else [first, rebuilt]
    inputs = [(binary, ()) for binary in binaries[1:]]
    if compact:
        scan()
        inputs.extend((binary, ('--tokens', rows)) for binary in binaries)
    for binary, args in inputs:
        result = emit(binary, actual, mode, *args)
        filecmp.clear_cache()
        if result != ref or not filecmp.cmp(actual, expected, shallow=False):
            raise AssertionError((binary, args, body[-100:], result, ref))
    if execute:
        run = subprocess.run([rebuilt, 'run', path], capture_output=True, encoding='utf-8', env=env, timeout=45)
        if (run.returncode, run.stdout, run.stderr) != (0, '42\n', ''):
            raise AssertionError((body[-100:], run.returncode, run.stdout, run.stderr[:200]))


def single(expr, reason=''):
    source('return ' + expr)
    run = subprocess.run([rebuilt, 'check-single', path], env=env, capture_output=True,
                         encoding='utf-8', timeout=45)
    if run.returncode != int(bool(reason)) or run.stdout or bool(run.stderr) != bool(reason) or reason not in run.stderr:
        raise AssertionError((expr[-100:], run.returncode, run.stdout, run.stderr[:200]))


with TemporaryDirectory() as directory:
    root = Path(directory)
    path, rows = root / 'main.voil', root / 'main.tokens'
    expected, actual = root / 'first.out', root / 'rebuilt.out'

    # 檢查全部關鍵字、相似名稱及跨過舊預算的單一識別字。
    words = 'fn if is or and for not try var else none true async break const false share while except import return struct continue'.split()
    identifiers = [word + end for word in words for end in ('0', '_', 'A', 'a')]
    identifiers += ['_1', 'A9', 'a' * 500001]
    path.write_text(' '.join(words + identifiers), encoding='utf-8')
    scan()
    offset = 0
    with rows.open(encoding='utf-8') as stream:
        for i, word in enumerate(words + identifiers):
            kind = 1 if i < len(words) else 2
            assert stream.readline() == f'{kind} {offset} {offset + len(word)}\n'
            offset += len(word) + 1
        assert stream.read() == f'9 {offset - 1} {offset - 1}\n'

    # 標準函式先依原順序求值，再依索引展開。路徑不計入 write_bytes 的資料數。
    for n in (2047, 2048, 2049, 4097):
        check('return write_bytes("out"' + ',42' * n + ')')
        check('const t:str="甲"\nreturn process_run("cmd"' + ',t' * n + ')')
    for tail in (',)', ',true)', ',42', ',42,,0)'):
        check('return write_bytes("out"' + ',0' * 2047 + tail, valid=False)
    # 舊後代讓讀取與發射共用一次步數，這兩份來源都會耗盡預算。只比對產碼。
    check('return write_bytes("out"' + ',0' * 250001 + ')', compact=False)
    check('return process_run("cmd"' + ',"x"' * 250001 + ')', compact=False)

    # 相鄰否定共用一層，括號中的否定則各自保存待輸出的右括號數。
    check('if(' + 'not ' * 128 + 'true){return 42}else{return 1}', mode='emit-rust')
    nested = 'not ' * 2049 + '(' + 'not ' * 4097 + 'false and not false) or not true'
    check('if(' + nested + '){return 42}else{return 1}', mode='emit-rust')
    check('const notable:bool=true\nif(not # comment\r\n not notable){return 42}else{return 1}', mode='emit-rust')
    for n in (2047, 2048, 2049, 4097):
        run = n == 2049
        check('return 40' + '+0' * n + '+2', execute=run)
        check('return (44' + '-0' * n + '-2)', execute=run)
        check('return 84' + '*1' * n + '//2', execute=run)
        check('var x:float=1.0' + '+0.0' * n + '+1.0\nif(x!=2.0){return 1}\nreturn 42', execute=run)
        check('var x:float=1.0' + '*1.0' * n + '/2.0\nif(x!=0.5){return 1}\nreturn 42', execute=run)
        check('if(true' + ' and true' * n + ' or 1/0==1){return 42}else{return 1}', execute=run)
        check('if(false' + ' or false' * n + ' and 1/0==1){return 1}else{return 42}', execute=run)
        condition = 'not ' * n + ('false' if n % 2 else 'true')
        check('if(' + condition + '){return 42}else{return 1}', execute=run)
        check('if(' + condition + '){return 42}else{return 1}', mode='emit-rust')
        check('if((true' + ' and true' * n + ')){return 42}else{return 1}')
        single('(40' + '+0' * n + '+2)')

    # 具名槽位尾項與一般加減共用運算分派，分段後要保留左右次序和短路。
    tail = ' + 1 - 1' * 1024 + ' + 0'
    body = ('const n:int=42' + tail + '\nif(n' + tail + '==42' + tail +
            ' and true or false){return n' + tail + '}else{return 1}')
    check(body)
    check(body, mode='emit-rust')
    check('return 42' + tail + ' - ', valid=False, mode='emit-rust')
    check('if(false and 1/0==1 or 1+2*3==7){return 42}else{return 0}', execute=True)
    check('return 0 + (2 ** 3 ** 2 - 470) * 2 / 2', execute=True)

    for expr in ['42' + '+0' * 2048 + '+', '42' + '*1' * 2048 + '*', '(1' + '+0' * 2048]:
        check('return ' + expr, valid=False)
    check('if((true' + ' and true' * 2048 + '){return 42}', valid=False)
    single('(42' + '+0' * 2048 + '+true)', '2:4108: 靜態錯誤: 整數加減右運算元必須為 int')
    single('(9223372036854775807' + '+0' * 2048 + '+1)', '2:9: 靜態錯誤: 已確定的整數運算超出有號 64 位元範圍')
    single('true+1', '2:8: 靜態錯誤: 整數加減左運算元必須為 int')
    single('1+f(  1)', '2:14: 語法錯誤: 首版零引數函式呼叫必須為空引數列表')
    single('(0-9223372036854775807-1)-1', '2:9: 靜態錯誤: 已確定的整數運算超出有號 64 位元範圍')
    single('(' * 94 + '42' + ')' * 94)
    single('(' * 95 + '42' + ')' * 95, '自舉編譯預算耗盡')

    # 大型案例只核對產碼，不要求系統 C 編譯器編譯數十 MB 的單一函式。
    check('if(' + 'not ' * 500001 + 'false){return 42}else{return 0}')
    check('if(' + 'not ' * 500001 + 'false){return 42}else{return 1}', mode='emit-rust')
    assert emit(logic_parser, actual, 'emit-rust') == (0, '')
    assert expected.stat().st_size > 1500000 and filecmp.cmp(actual, expected, shallow=False)
    check('return 42' + '+0' * 500001, compact=False)
    single('(42' + '+0' * 500001 + ')')

    # 拒絕缺少運算元或未關閉的群組，不能輸出半份 Rust 原始碼。
    for end in (')', '(not true)'):
        source('if(' + 'not ' * 2049 + end + '{return 42}else{return 1}')
        scan()
        for args in ((), ('--tokens', rows)):
            code, error = emit(rebuilt, actual, 'emit-rust', *args)
            assert code == 1 and error and '預算耗盡' not in error and not actual.stat().st_size, error
