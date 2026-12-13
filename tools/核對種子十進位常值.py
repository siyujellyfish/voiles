"""以獨立的 IEEE decimal64 context 檢查常值捨入及種子編碼。"""
from decimal import Context, ROUND_HALF_EVEN
from pathlib import Path
import os
import random
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

context = Context(prec=16, rounding=ROUND_HALF_EVEN, Emin=-383, Emax=384, clamp=1, traps=[])


def encoding(source):
    value = context.create_decimal(source)
    if not value.is_finite():
        return None
    if not value:
        return 0
    exponent = max(value.adjusted() - 15, -398)
    coefficient = int(value.scaleb(-exponent))
    return (exponent + 398) * 10**16 + coefficient


def literals(count):
    yield from ('0.0', '1.0', '0.000123', '9.9999999999999995', '0.' + '0' * 8192 + '1')
    for prefix in ('1.234567890123454', '1.234567890123455', '0.' + '0' * 398,
                   '0.' + '0' * 397 + '1', '0.' + '0' * 397 + '2'):
        for suffix in ('4', '5', '5000', '50001', '6'):
            yield prefix + suffix
    # 精確分段邊界、首非零位、guard 後 sticky 與全零來源。
    for size in (2047, 2048, 2049, 8192, 16385):
        yield '0.' + '0' * size
        yield '0.' + '0' * size + '1'
        yield '1.2345678901234545' + '0' * size
        yield '1.2345678901234545' + '0' * size + '1'
        yield '1.2345678901234555' + '0' * size + '1'
    for digit in '459':
        yield '9' * 16 + digit + '0' * 368 + '.0'
    yield '1' + '0' * 385 + '.0'
    yield '1' + '0' * 410 + '.0'
    rng = random.Random(610)
    for _ in range(count):
        digits = str(rng.randint(1, 9)) + ''.join(rng.choices('0123456789', k=rng.randrange(1, 52)))
        point = rng.randint(-406, 391)
        if point <= 0:
            yield '0.' + '0' * -point + digits
        elif point >= len(digits):
            yield digits.ljust(point, '0') + '.0'
        else:
            yield digits[:point] + '.' + digits[point:]


def main(seed, rebuilt, count=64):
    with TemporaryDirectory() as tmp:
        path = Path(tmp) / 'main.voil'
        for literal in literals(count):
            path.write_text('fn main()->int{var x:float=' + literal + '\nreturn 42}\n', encoding='utf-8')
            results = []
            for binary in (seed, rebuilt):
                run = subprocess.run([binary, 'emit-c', path], capture_output=True, encoding='utf-8', timeout=10)
                results.append((run.returncode, run.stdout, run.stderr))
            expected = encoding(literal)
            if results[0] != results[1]:
                raise AssertionError(('兩代結果不同', literal, results))
            if expected is None:
                if run.returncode != 1 or run.stdout or '十進位常值溢位' not in run.stderr:
                    raise AssertionError((literal, run))
            else:
                match = re.search(r'product=INT64_C\((\d+)\)', run.stdout)
                if run.returncode or run.stderr or not match or int(match[1]) != expected:
                    raise AssertionError((literal, expected, run))


def expressions(seed, rebuilt):
    def compare(source, valid, execute=False, reason=''):
        path.write_text(source, encoding='utf-8')
        def invoke(binary, mode):
            p = subprocess.run([binary, mode, path], capture_output=True, encoding='utf-8', timeout=20)
            return p.returncode, p.stdout, p.stderr
        old, new = [invoke(binary, 'emit-c') for binary in (seed, rebuilt)]
        if (old != new or new[0] != int(not valid) or bool(new[1]) != valid
                or bool(new[2]) == valid or reason not in new[2]):
            raise AssertionError((source, old[0], old[2], new[0], new[2]))
        if execute:
            actual = invoke(rebuilt, 'run')
            if actual != (0, '42\n', ''):
                raise AssertionError((source, actual))

    with TemporaryDirectory() as tmp:
        path = Path(tmp) / 'main.voil'
        header = 'fn sub(a:float,b:float)->float{return a-b}\n'
        start = header + 'fn main()->int{\nvar x:float=2.0\nvar y:float='
        for expr, expected in [
            ('1.0+2.0*3.0', '7.0'), ('(1.0+2.0)*3.0', '9.0'),
            ('20.0-5.0-3.0', '12.0'), ('24.0/3.0/2.0', '4.0'),
            ('24.0/(3.0/2.0)', '16.0'), ('-(-x)', '2.0'),
            ('1.0--2.0', '3.0'), ('-(x+1.0)*2.0', '-6.0'),
            ('0.1+0.2', '0.3'), ('sub(5.0,x)', '3.0'),
            ('sub(sub(8.0,x),sub(4.0,1.0))', '3.0'),
            ('sub(2.0*x,1.0+x)', '1.0'),
        ]:
            compare(start + expr + '\nif(y!=' + expected + '){return 0}else{return 42}}\n', True, True)
        tail = '\nreturn 42}\n'
        for expr in ['float.nan()', 'float.infinity()', '-float.infinity()']:
            compare(start + expr + tail, True)
        for expr in ['float.nan(1)', 'float.unknown()', 'missing', 'sub()', 'sub(x)',
                     'sub(x,x,x)', 'sub(1,x)', '(1.0', 'x+', 'x*true', 'x/2', 'x+1.0.0']:
            compare(start + expr + tail, False)
        for left, right in [('-', ''), ('(', ')')]:
            for depth in (127, 128):
                compare(start + left * depth + '1.0' + right * depth + tail,
                        depth == 127, reason='十進位運算巢狀過深' if depth == 128 else '')
        for expr in ['-x', '-2.0', 'sub(0.0,x)', '-sub(x,0.0)']:
            compare(header + 'fn main()->int{\nvar x:float=2.0\nif(' + expr +
                    '!=-2.0){return 0}else{return 42}}\n', True, True)
        for sig in ['a:float,a:float', 'a:float,b:int', 'a:float', 'a:float,b:float,c:float']:
            compare('fn f(' + sig + ')->float{return a}\nfn main()->int{return 42}\n', False)


def public_tokens(compiler, lexer):
    env = dict(os.environ, VOILES_PUBLIC_CLI='1')
    with TemporaryDirectory() as tmp:
        path = Path(tmp) / 'main.voil'
        tokens = path.with_suffix('.tokens')
        for body, valid in [
            ('return 42', True),
            ('var x:float=12.34+56.78\nreturn 42', True),
            ('var s:str="a{b}"\nreturn 123', True),
            ('var x:float=12.34+missing\nreturn 42', False),
            ('var x:float=12.34+1\nreturn 42', False),
        ]:
            path.write_text('fn main()->int{\n' + body + '\n}\n', encoding='utf-8')
            with tokens.open('w', encoding='utf-8') as output:
                subprocess.run([lexer, path, '--compact'], stdout=output, check=True, timeout=10)
            results = []
            for flags in [[], ['--tokens', tokens]]:
                run = subprocess.run([compiler, 'emit-c', path, *flags], capture_output=True,
                                     encoding='utf-8', timeout=10, env=env)
                results.append((run.returncode, run.stdout, run.stderr))
            if results[0] != results[1] or run.returncode != int(not valid) or bool(run.stdout) != valid:
                raise AssertionError((body, [(code, err) for code, _, err in results]))


if __name__ == '__main__':
    seed, rebuilt, *lexer = sys.argv[1:]
    main(seed, rebuilt)
    expressions(seed, rebuilt)
    if lexer:
        public_tokens(rebuilt, *lexer)
