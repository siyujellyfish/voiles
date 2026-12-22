"""對照兩代命令分派、公開標準函式與錯誤時的輸出。"""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from single_binding_cases import single_cases

seed, compiler, lexer, reduced = (Path(p).resolve(strict=True) for p in sys.argv[1:])
env = dict(os.environ, VOILES_PUBLIC_CLI='1')


def run(binary, *args, settings=env):
    p = subprocess.run([binary, *args], capture_output=True, timeout=30, env=settings, cwd=directory)
    return p.returncode, p.stdout, p.stderr


def compare(args, code):
    old, new = (run(binary, *args) for binary in (seed, compiler))
    if old != new or new[0] != code or bool(new[2]) != bool(code) or (code and new[1]):
        raise AssertionError((args, old[0], old[2], new[0], new[2]))
    return new[1]


with TemporaryDirectory() as directory:
    source = Path(directory) / 'main.voil'
    source.write_text('fn main()->int{return 42}\n', encoding='utf-8')
    for args in [[], ['--bad'], ['check', 'bad.txt'], ['check', source, '--tokens', 'none'],
                 ['build', source, '--', 'out'], ['pack', source, '-o'],
                 ['check-single', source, '--tokens', 'none'], ['run', source, 'extra'],
                 ['emit-c', source, '-o', 'out'],
                 ['emit-rust', source, '--tokens'], ['test', directory, 'extra']]:
        compare(args, 2)
    for args in [[source], ['check', source], ['check-single', source]]:
        if compare(args, 0):
            raise AssertionError(args)
    for args in [['--version'], ['--help'], ['emit-c', source]]:
        if not compare(args, 0):
            raise AssertionError(args)

    # 僅掛入命令與編譯單元時，不能選擇未連結的原生動作。
    for args in [['--help'], ['--version'], ['test', directory], ['run', source],
                 ['build', source, '-o', 'a'], ['pack', source, '-o', 'a']]:
        if run(reduced, *args) != run(seed, '--bad'):
            raise AssertionError(args)
    if run(reduced, 'test') != run(seed, 'bad.txt') or run(reduced, 'check', source) != (0, b'', b''):
        raise AssertionError('缺少原生建置能力時的入口判定錯誤')

    # 空值與非空值都算已設定。一般程式診斷只額外影響 emit-c。
    source.write_text('fn main()->int{\nreturn 1 + true\n}', encoding='utf-8')
    raw = f'{source}:2:16: 關鍵字不能作為名稱\n'
    public = f'{source}:2:1: 靜態錯誤: 需要已驗證的 int 返回值\n'
    for cli in (None, '', '1'):
        for program in (None, '', '1'):
            settings = os.environ.copy()
            for key, value in [('VOILES_PUBLIC_CLI', cli), ('VOILES_PROGRAM_DIAGNOSTICS', program)]:
                if value is None:
                    settings.pop(key, None)
                else:
                    settings[key] = value
            for args, diagnostic in [
                ([source], public if cli is not None else raw),
                (['check', source], public),
                (['emit-c', source], public if cli is not None or program is not None else raw),
                (['emit-rust', source], raw),
            ]:
                for binary in (seed, compiler, reduced):
                    result = run(binary, *args, settings=settings)
                    if result != (1, b'', diagnostic.encode('utf-8')):
                        raise AssertionError((binary, args, cli, program, result))

    # 直接 check-single 不必開啟公開產碼標記，仍要指向宣告關鍵字或讀取名稱。
    direct = os.environ.copy()
    direct.pop('VOILES_PUBLIC_CLI', None)
    direct.pop('VOILES_PROGRAM_DIAGNOSTICS', None)
    duplicate = '靜態錯誤: 同一作用域重複宣告變數'
    missing = '靜態錯誤: 找不到已宣告且可讀取的具名變數'
    for body, line, column, message in [
        ('\n    var n:int=1\n    var n:int=2\n    return n\n', 3, 5, duplicate),
        ('\r\nconst n:int=1\r\n   const n:int=2\r\nreturn n\r\n', 3, 4, duplicate),
        ('\rvar n:int=1\r# 註解\r  const n:int=2\rreturn n\r', 4, 3, duplicate),
        ('\nvar n:int=1\nif(true){\n    var t:int=1\n    const t:int=2\n'
         '    return t\n}else{return n}\nreturn n\n', 5, 5, duplicate),
        ('\n    return absent\n', 2, 12, missing),
        ('\n    var n:int=absent\n    return n\n', 2, 15, missing),
    ]:
        source.write_text('fn main()->int{' + body + '}', encoding='utf-8')
        expected = f'{source}:{line}:{column}: {message}\n'.encode('utf-8')
        for cli in (None, '', '1'):
            settings = direct if cli is None else dict(direct, VOILES_PUBLIC_CLI=cli)
            for binary in (seed, compiler, reduced):
                result = run(binary, 'check-single', source, settings=settings)
                if result != (1, b'', expected):
                    raise AssertionError((binary, body, cli, result))

    # 只有完整的後代編譯器連結數字核心。單檔入口本身就要接受公開整數拼字。
    fixtures = Path(__file__).resolve().parents[1] / 'tests' / 'fixtures' / 'voiles'
    for label, code in [('正', 0), ('反', 1)]:
        cases = sorted(fixtures.glob(f'P01-{label}*.voil'))
        if not cases:
            raise AssertionError((fixtures, label))
        for path in cases:
            actual = run(compiler, 'check-single', path, settings=direct)
            public = run(compiler, 'check-single', path, settings=env)
            if actual != public or actual[0] != code or actual[1] or bool(actual[2]) != bool(code):
                raise AssertionError((path, actual, public))

    for filename, code, error in single_cases():
        path = Path(directory) / filename
        expected = ''.join(f'{path}:{line}\n' for line in error.splitlines()).encode('utf-8')
        for newline in ('\n', '\r', '\r\n'):
            path.write_text(code.replace('\n', newline), encoding='utf-8')
            for settings in (direct, env):
                result = run(compiler, 'check-single', path, settings=settings)
                if result != (int(bool(error)), b'', expected):
                    raise AssertionError((filename, newline, result, expected))

    # 內層條件合流、續讀及延後的函式錯誤不得改變外層宣告或全域錯誤位置。
    for count in (2047, 2048, 2049, 4097):
        prefix = 'fn main()->int{\nvar n:int\nvar a:int=1\n' + 'a=2\n' * count
        prefix += 'if(true){if(false){return 1}else{n=a}}else{var n:int=3}\nreturn n\n}\n'
        for suffix, line, column in (('', count+5, 8), ('var x:int\nvar y:int=x\n', count+8, 11)):
            source.write_text((prefix + suffix).replace('\n', '\r\n'), encoding='utf-8')
            error = f'{source}:{line}:{column}: 靜態錯誤: 變數在所有可達路徑完成初始化前不可讀取\n'
            for settings in (direct, env):
                result = run(compiler, 'check-single', source, settings=settings)
                if result != (1, b'', error.encode('utf-8')):
                    raise AssertionError((count, suffix, result, error))

    # 前一段剛好停在運算元或後綴後時，下一段不得把條件重設為簡單名稱。
    for length in (2047, 2048, 2049, 4097):
        for tail in ('+1', '[0]', '.get()'):
            prefix = 'if(b' + tail * length
            source.write_text('fn main()->int{\nconst b:bool=true\n' + prefix +
                              '){return 1}\nreturn 0\n}\n', encoding='utf-8')
            expected = (f'{source}:3:{len(prefix) + 1}: 語法錯誤: '
                        '首版一般條件限 bool 常值或已綁定 bool 名稱\n').encode('utf-8')
            for settings in (direct, env):
                result = run(compiler, 'check-single', source, settings=settings)
                if result != (1, b'', expected):
                    raise AssertionError((tail, length, result, expected))

    # 語句續讀恰逢區塊結束時，名稱、待初始化集合與前一臂的返回狀態不可遺失。
    for count in (2047, 2048, 2049, 4097):
        prefix = 'fn main()->int{\nvar n:int\nif(true){\n' + 'n=42\n' * (count - 3)
        for tail, line, column, reason in (
            ('}else{return 0}\nreturn n', 0, 0, ''),
            ('}\nreturn n', count + 2, 8, '變數在所有可達路徑完成初始化前不可讀取'),
            ('}else{n=0}\nvar x:int=false\nreturn missing()', count + 3, 8,
             '找不到合法的無參數函式宣告'),
        ):
            source.write_text(prefix + tail + '\n}\n', encoding='utf-8')
            expected = f'{source}:{line}:{column}: 靜態錯誤: {reason}\n'.encode('utf-8') if reason else b''
            for settings in (direct, env):
                result = run(compiler, 'check-single', source, settings=settings)
                if result != (int(bool(reason)), b'', expected):
                    raise AssertionError((count, tail, result, expected))

    # 呼叫與簽章的分段邊界。診斷須使用最後一次呼叫的位置。
    for count in (7, 8, 9, 2047, 2048, 2049, 4097):
        prefix = 'return ' + 'x()+' * (count - 1)
        for tail, message in [('x()', ''), ('flag()', '整數加減右運算元必須為 int'),
                              ('missing()', '找不到合法的無參數函式宣告')]:
            source.write_text('fn main()->int{\n' + prefix + tail +
                              '\n}\nfn x()->int{return 1}\nfn flag()->bool{return true}\n',
                              encoding='utf-8')
            expected = (f'{source}:2:{len(prefix) + 1}: 靜態錯誤: {message}\n'.encode('utf-8')
                        if message else b'')
            for settings in (direct, env):
                result = run(compiler, 'check-single', source, settings=settings)
                if result != (int(bool(message)), b'', expected):
                    raise AssertionError((count, tail, result, expected))

    # P01 拒絕一元負號。一般模組仍要檢查負數幅值下界以及乘除與取餘數。
    for value in ('-1', '-0x8000000000000000', '-0x8000000000000001',
                  '1 * 2', '1 / 2', '1 // 2', '1 % 2', '1 ** 2'):
        source.write_text('fn main()->int{\n    return ' + value + '\n}\n', encoding='utf-8')
        overflow = value == '-0x8000000000000001'
        message = f'{source}:2:13: 語法錯誤: 整數字面值無效或超出有號 64 位元範圍\n'
        result = run(compiler, 'check', source, settings=env)
        if result != (int(overflow), b'', message.encode('utf-8') if overflow else b''):
            raise AssertionError((value, result))

    # 剛好在續讀前後停止，語句邊界與不合法來源狀態都不能遺失。
    for count in (2047, 2048, 2049, 4096):
        for atom, tail, reason in (
            ('1', '', ''), ('1', ' / 2', '語句之間必須以換行分隔'),
            ('a[0]', '', '首版 return 不接受此運算式來源'),
            ('1', ' .get()', '首版 return 不接受此運算式來源'),
        ):
            expr = 'return ' + atom + '+1' * count
            source.write_text('fn main()->int{\n' + expr + tail + '\n}\n', encoding='utf-8')
            column = len(expr) + (2 if tail == ' / 2' else len(tail) + 1)
            expected = f'{source}:2:{column}: 語法錯誤: {reason}\n'.encode('utf-8') if reason else b''
            for settings in (direct, env):
                result = run(compiler, 'check-single', source, settings=settings)
                if result != (int(bool(reason)), b'', expected):
                    raise AssertionError((count, atom, tail, result, expected))

    for literal, column, reason in [
        ('0b1_0', 0, ''), ('0o52', 0, ''), ('0x7FFFFFFFFFFFFFFF', 0, ''),
        ('0x_', 12, '整數字面值格式不合法'),
        ('0x8000000000000000', 12, '整數字面值超出有號 64 位元範圍'),
    ]:
        source.write_text('fn main()->int{\n    return ' + literal + '\n}\n', encoding='utf-8')
        error = f'{source}:2:{column}: 靜態錯誤: {reason}\n'.encode('utf-8') if reason else b''
        for settings in (direct, env):
            result = run(compiler, 'check-single', source, settings=settings)
            if result != (int(bool(reason)), b'', error):
                raise AssertionError((literal, result))

    source.write_text('}\r\n{\n', encoding='utf-8')
    compare(['check-single', source], 1)
    expected = (f'{source}:1:1: 語法錯誤: 不成對的區塊右大括號\n'
                f'{source}:2:1: 語法錯誤: 區塊左大括號缺少右大括號\n')
    if run(compiler, 'check-single', source)[2] != expected.encode('utf-8'):
        raise AssertionError('單檔括號診斷順序錯誤')

    # 未閉合的引號早於其中的跳脫。讓四個有序來源及 Unicode 內容都越過續讀點。
    for count in (2047, 2048, 2049, 4097):
        text = '{\r\n"\\u{' + '_' * count + ' }\\q\r\n#�\r\n' + '"\\q"\n' * count
        source.write_text(text, encoding='utf-8')
        expected = (f'{source}:1:1: 語法錯誤: 區塊左大括號缺少右大括號\n'
                    f'{source}:2:1: 語法錯誤: 字串缺少結束雙引號\n'
                    f'{source}:2:2: 語法錯誤: Unicode 跳脫內不允許空白\n'
                    f'{source}:2:{count + 7}: 詞彙錯誤: 字串含未知跳脫序列\n'
                    f'{source}:3:2: 詞彙錯誤: 來源包含首版不接受的 U+FFFD 字元\n')
        expected += ''.join(f'{source}:{i + 4}:2: 詞彙錯誤: 字串含未知跳脫序列\n' for i in range(count))
        for settings in (direct, env):
            result = run(compiler, 'check-single', source, settings=settings)
            if result != (1, b'', expected.encode('utf-8')):
                raise AssertionError((count, result[0], result[2][:512], len(result[2])))

    rows = Path(directory) / 'entry.tokens'
    for module in ['host', 'demo']:
        source.write_text(f'import {module}\nfn main()->int{{return 42}}\n', encoding='utf-8')
        code, data, err = run(lexer, source, '--compact')
        if code or err or not data:
            raise AssertionError((module, code, err))
        rows.write_text(data.decode('utf-8'), encoding='utf-8')
        for mode in ['emit-c', 'emit-rust', 'emit-digits-c']:
            args = [mode, source, '--tokens', rows]
            if module == 'host':
                code = int(mode == 'emit-digits-c')
                compare(args, code)
                if run(compiler, *args) != run(compiler, mode, source):
                    raise AssertionError(('匯入探測後未還原游標', mode))
            else:
                compare(args, 1)
                if run(compiler, *args)[2] != f'{source}:1:7: 記號輸入限單一來源\n'.encode('utf-8'):
                    raise AssertionError(('記號匯入錯誤位置', mode))

    for body in [
        'return argc()', 'return stdout(arg(0))', 'return stderr("x")',
        'return file_len(path_join("a","b"))', 'return file_byte("a",1+2)',
        'return write_utf8("a",read_utf8("b"))',
        'return write_bytes("a")', 'return write_bytes("a",1,2,3)',
        'return process_run("tool")', 'return process_run("tool","one","two")',
        'var a:list[int]=read_bytes("a")\nreturn len(a)',
        'var s:str="x"\nreturn write_utf8(s,s)',
    ]:
        source.write_text('fn main()->int{\n' + body + '\n}\n', encoding='utf-8')
        if not compare(['emit-c', source], 0):
            raise AssertionError(body)

    for expr, reason in [('argc(1)', '過多'), ('arg()', '缺少'), ('file_byte("a")', '缺少'),
                         ('write_utf8("a","b",1)', '過多'), ('write_bytes()', '缺少'),
                         ('process_run()', '缺少'), ('stdout()', '缺少')]:
        body = 'var s:str=arg()\nreturn 0' if expr == 'arg()' else 'return ' + expr
        source.write_text('fn main()->int{\n' + body + '\n}\n', encoding='utf-8')
        compare(['emit-c', source], 1)
        if reason.encode('utf-8') not in run(compiler, 'check', source)[2]:
            raise AssertionError(expr)

    for program, args in [
        ('fn main()->int{return argc()+40}', ['--', 'a', 'b']),
        ('fn main()->int{return argc()+41}', ['--', '--tokens']),
        ('fn main()->int{return argc()+40}', ['--', '', '-o']),
        ('fn main()->int{return process_run("/bin/sh","-c","exit 42")}', []),
        ('fn main()->int{return argc()}\nfn argc()->int{return 42}', []),
        ('fn main()->int{\nwrite_bytes("a",40,42)\nreturn file_byte("a",1)\n}', []),
        ('fn main()->int{\nwrite_bytes("a")\nreturn file_len("a")+42\n}', []),
    ]:
        source.write_text(program + '\n', encoding='utf-8')
        compare(['emit-c', source], 0)
        result = run(compiler, 'run', source, *args)
        if result != (0, b'42\n', b''):
            raise AssertionError((program, result))

    # argc 使用文字執行期，但只輸出 run 的返回值。管線關閉時不可把延後的寫入錯誤當作成功。
    source.write_text('fn main()->int{return argc()}\n', encoding='utf-8')
    compare(['emit-c', source], 0)
    reader, writer = os.pipe()
    os.close(reader)
    try:
        failed = subprocess.run([compiler, 'run', source], stdout=writer, stderr=subprocess.PIPE,
                                timeout=30, env=env, cwd=directory)
    finally:
        os.close(writer)
    if failed.returncode != 1 or failed.stderr:
        raise AssertionError(failed)
