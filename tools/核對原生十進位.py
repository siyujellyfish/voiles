"""將執行期的 decimal64 結果逐筆與獨立十進位環境比對。"""
from decimal import Context, Decimal, Overflow, ROUND_HALF_EVEN
from itertools import product
from pathlib import Path
import random
import subprocess
import sys
from tempfile import TemporaryDirectory

PROBE = r"""
#include <inttypes.h>
#include <stdio.h>
static int fault;
#define raise_fault(site,kind) ((void)(site),fault=1,INT64_C(0))
#include "native_decimal.c"

int main(void) {
    char op;
    int64_t a,b;
    while(scanf(" %" SCNd64 " %c %" SCNd64,&a,&op,&b)==3) {
        fault=0;
        int64_t result=op=='!' ? decimal_unequal(a,b) : decimal_math(a,op,b,"");
        if(fault) puts("error");
        else printf("%" PRId64 "\n",result);
    }
    return !feof(stdin);
}
"""


def encode(value):
    sign = -1 if value.is_signed() else 1
    if value.is_nan():
        return 2**63 - 1
    if value.is_infinite():
        return sign * (2**63 - 2)
    if value.is_zero():
        return -(2**63) if sign < 0 else 0
    exponent = max(value.adjusted() - 15, -398)
    coefficient = int(value.copy_abs().scaleb(-exponent))
    return sign * ((exponent + 398) * 10**16 + coefficient)


def pairs():
    values = [Decimal(x) for x in (
        '0', '1E-398', '5E-398', '9.99999999999999E-384', '1E-383',
        '5E-17', '5E-16', '0.1', '0.5', '1', '1.000000000000001',
        '1.000000000000002', '2', '3', '9.999999999999999', '1E+384',
        '9.999999999999999E+384', 'Infinity',
    )]
    values += [x.copy_negate() for x in values] + [Decimal('NaN')]
    yield from product(values, repeat=2)
    rng = random.Random(481)

    def sample():
        coefficient = rng.randrange(10**15, 10**16)
        exponent = rng.randint(-398, 369)
        return Decimal(f"{rng.choice(('-', ''))}{coefficient}E{exponent}")

    for _ in range(1024):
        yield sample(), sample()


def vectors():
    ctx = Context(prec=16, rounding=ROUND_HALF_EVEN, Emin=-383, Emax=384, clamp=1, traps=[])
    ops = {'+': ctx.add, '-': ctx.subtract, '*': ctx.multiply, '/': ctx.divide}
    for a, b in pairs():
        left, right = encode(a), encode(b)
        yield f'{left} ! {right}', str(int(a != b))
        for op, evaluate in ops.items():
            ctx.clear_flags()
            result = evaluate(a, b)
            # voiles 將有限值除以零（含 0/0）及有限值溢位交給 EvaluationError。
            fault = ctx.flags[Overflow] or (op == '/' and a.is_finite() and b.is_zero())
            yield f'{left} {op} {right}', 'error' if fault else str(encode(result))


def main(runtime):
    cases = list(vectors())
    with TemporaryDirectory() as tmp:
        source = Path(tmp) / 'decimal.c'
        exe = source.with_suffix('')
        source.write_text(PROBE, encoding='utf-8')
        subprocess.run(['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-I', runtime,
                        source, '-o', exe], check=True, timeout=30)
        run = subprocess.run([exe], input=''.join(expr + '\n' for expr, _ in cases),
                             capture_output=True, encoding='utf-8', check=True, timeout=20)
    lines = run.stdout.splitlines()
    if run.stderr or len(lines) != len(cases):
        raise AssertionError((run.stderr, len(lines), len(cases)))
    for (expr, expected), actual in zip(cases, lines):
        if actual != expected:
            raise AssertionError((expr, expected, actual))
    print(f'decimal64 算術及不等比較通過 {len(cases)} 組')


if __name__ == '__main__':
    main(Path(sys.argv[1]).resolve(strict=True))
