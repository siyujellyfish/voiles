"""以獨立的 IEEE decimal64 context 檢查常值捨入及種子編碼。"""
from decimal import Context, ROUND_HALF_EVEN
from pathlib import Path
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


if __name__ == '__main__':
    main(*sys.argv[1:])
