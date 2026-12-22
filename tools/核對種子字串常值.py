"""核對字串常值分段、插值順序和逐位元組輸出，含內嵌 NUL。"""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
import sys

first, rebuilt, lexer = sys.argv[1:]


def run(*args):
    result = subprocess.run(args, capture_output=True, timeout=30)
    return result.returncode, result.stdout, result.stderr


def verify(source, expected=None, reason=''):
    path.write_text('fn main()->int{\n' + source + '\n}\n', encoding='utf-8')
    with table.open('w', encoding='utf-8') as stream:
        subprocess.run([lexer, path, '--compact'], stdout=stream, check=True, timeout=20)
    reference = run(first, 'emit-c', path)
    code, out, err = reference
    if (code != int(expected is None) or bool(out) != (expected is not None)
            or bool(err) != (expected is None) or reason.encode('utf-8') not in err):
        raise AssertionError((len(source), source[-100:], code, err[:300]))
    for compiler, flags in [(rebuilt, ()), (first, ('--tokens', table)), (rebuilt, ('--tokens', table))]:
        actual = run(compiler, 'emit-c', path, *flags)
        if actual != reference:
            raise AssertionError((compiler, flags, source[-100:], actual[0], actual[2][:300], err[:300]))
    if expected is not None:
        actual = run(rebuilt, 'run', path)
        if actual != (0, expected.encode('utf-8') + b'\n', b''):
            raise AssertionError((source[-100:], len(expected), actual[0], actual[1][-100:], actual[2][:300]))
    return out


def literal(body, prefix='', declarations=''):
    return declarations + 'const s:str=' + prefix + '"' + body + '"\nreturn stdout(s)'


with TemporaryDirectory() as directory:
    path = Path(directory) / 'main.voil'
    table = path.with_suffix('.tokens')
    values = 'const x:float=2.125\nconst b:bool=true\nconst name:str="字"\nvar n:int=42\n'
    for size in (0, 1, 511, 512, 513, 2047, 2048, 2049, 4097, 500002):
        text = 'a' * size
        generated = verify(literal(text), text + '0')
        assert generated.count(b'append(&buf,"') == (size + 511) // 512
    for size in (511, 512, 513, 2047, 2048, 2049):
        text = 'a' * size
        verify(literal(text + r'\n\r\t\0\\\"??!7甲'), text + '\n\r\t\0\\"??!7甲0')
        verify(literal(text + '甲é*'), text + '甲é*0')
        verify(literal(text + '{{{name:s}/{n:d}/{n:x}/{b}/{x:.008f}}}', 'f', values),
               text + '{字/42/2a/true/2.12500000}0')
        verify(literal(text + r'\q'), reason='不支援的字串跳脫')
        verify(literal(text + '}', 'f'), reason='未配對的右大括號')
    for prefix in ('f', 't'):
        # 插值會提早結束文字批次，下一段可能從半滿的批次繼續。
        verify(literal('{n}' + 'b' * 4096 + '{x:.010f}{name}{b}', prefix, values),
               '42' + 'b' * 4096 + '2.1250000000字true0')
        verify(literal('{x:.' + '0' * 4097 + '16f}', prefix, values), '2.12500000000000000')
        verify(literal('{x:.000f}/{x}/{x:.0f}', prefix, values), '2/2.125/20')
        verify(literal('{x:.017f}', prefix, values), reason='小數位數超出範圍')
        verify(literal('{x:.f}', prefix, values), reason='缺少小數位數')
    formats = '/'.join('{x:.00' + str(n) + 'f}' for n in range(17))
    expected = '/'.join(format(2.125, f'.{n}f') for n in range(17))
    verify(literal(formats, 'f', values), expected + '0')
    verify(literal(r'{{{name}}}\0{n:d}\t{n:x}\n{b}', 'f', values), '{字}\0' + '42\t2a\ntrue0')
    verify(literal('a' * 2047 + '{n:x}' + 'b' * 2048 + '{x:.2f}', 'f', values),
           'a' * 2047 + '2a' + 'b' * 2048 + '2.120')
    verify('var a:str="甲*"\nconst b:str=a # 註解\r\n .borrow()\nvar i:int=1\nreturn b[i][0]', '42')
    verify('var a:str="甲*"\nvar b:str=a.move()\nconst c:str=b[1]\nreturn c[0][0]', '42')
    verify('var a:str="甲"\nconst b:str=a[0]="*"\nreturn b[0][0]', '42')
    for expr in ('a[d][0]', 'a[0][d]'):
        verify('const a:str="*"\nconst d:float=1.0\nreturn ' + expr, reason='索引需要 int')
    # 具名索引本身可以是負值，但不能在索引中對變數直接發出 C 的一元負號。
    verify('const a:str="甲*"\nconst i:int=-1\nreturn a[i][i]', '42')
    verify('const a:str="甲*"\nreturn a[- 1][-1]', '42')
    for expr in ('return a[-i][0]', 'return a[0][- i]', 'const b:str=a[-i]\nreturn 1',
                 'a[-i]="*"\nreturn 1'):
        verify('var a:str="甲"\nconst i:int=-9223372036854775808\n' + expr, reason='索引負號後需要整數常值')
    for expr in ('a[i][0]', 'a[0][i]'):
        verify('const a:str="甲"\nconst i:int=-9223372036854775808\ntry{return ' + expr +
               '}except EvaluationError{return 42}', '42')
