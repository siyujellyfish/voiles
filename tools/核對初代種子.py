"""從兩個輸入檔重建初代，對照引導解析器與後代的產碼。"""
import os
from itertools import product
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory


def verify(parser, compiler, root):
    src = Path(__file__).resolve().parents[1] / 'bootstrap/stage0'
    env = dict(os.environ)
    env.pop('VOILES_PUBLIC_CLI', None)

    def run(*args, **options):
        return subprocess.run(args, cwd=root, env=env, timeout=30, encoding='utf-8',
                              stderr=subprocess.PIPE, **options)

    for name in ('primer.c', 'parser_ops.def'):
        (root / name).write_text((src / name).read_text(encoding='utf-8'), encoding='utf-8')
    primer = root / 'primer'
    flags = ['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror']
    run(*flags, 'primer.c', '-o', primer, check=True)
    entry = root / '來源.voil'
    original = (src / 'parser.voil').read_text(encoding='utf-8')
    expected = set(re.findall(r'^HOST\((\w+), [01]\)$',
                              (root / 'parser_ops.def').read_text(encoding='utf-8'), re.M))
    assert expected == set(re.findall(r'host\.(\w+)\(', original))

    def compare(source):
        entry.write_text(source, encoding='utf-8', newline='')
        codes = []
        for binary in (primer, parser, compiler):
            p = run(binary, 'emit-c', entry, stdout=subprocess.PIPE)
            assert p.returncode == 0 and p.stdout and not p.stderr, (binary, source[:100], p.stderr)
            codes.append(p.stdout)
        assert codes[0] == codes[1] == codes[2], source[:100]
        return codes[0]

    normal = compare(original)
    for newline in ('\r', '\r\n'):
        assert compare(original.replace('\n', newline)) == normal
    assert compare('# 解析器\n' + original + '\n# 結束') == normal
    # 重新命名、改變常值、增加前向呼叫，避免只比對固定輸入。
    assert compare(original.replace('bindings()', 'locals_2()')) != normal
    assert compare(original.replace('== 2', '== 3')) != normal
    chain = 'import host\nfn main()->int{return n0()}\n'
    chain += ''.join(f'fn n{i}()->int{{return n{i+1}() + 1}}\n' for i in range(64))
    compare(chain + 'fn n64()->int{return 42}\n')

    compare('import host\nfn main()->int{return 9223372036854775807}')
    # 128 組組合交叉核對雙臂、加法、宿主操作與前向呼叫。
    terms = ('0', 'host.at_end()', 'helper()', 'host.at("import") + helper()')
    for left, right, op, result in product(terms, terms, ('==', '!='), terms):
        compare('import host\nfn main()->int{if(' + left + op + right + '){return ' +
                result + '}else{return 2 + helper()}}\nfn helper()->int{return 1}')

    # 回呼由左至右。一併檢查未選分支不會呼叫宿主。
    code = compare('''import host
fn main()->int{
    if(host.at("first") + host.at("second") == 3){
        return host.seed_term("result") + tail()
    }else{return host.at("wrong")}
}
fn tail()->int{return host.at_end()}
''')
    (root / 'probe.c').write_text(code, encoding='utf-8')
    (root / 'trace.c').write_text(r'''
#include "seed_machine.h"
#include <assert.h>
#include <string.h>
extern int64_t voiles_seed_entry(SeedMachine *);
static int64_t trace(void *ctx,const char *op,const char *arg) {
    const char *names[]={"at","at","seed_term","at_end"};
    const char *args[]={"first","second","result",NULL};
    const int values[]={1,2,40,2};
    unsigned i=(*(unsigned *)ctx)++;
    assert(i<4 && !strcmp(op,names[i]));
    assert(args[i] ? arg && !strcmp(arg,args[i]) : !arg);
    return values[i];
}
int main(void) {
    unsigned calls=0;
    SeedMachine m={.host=trace,.context=&calls};
    assert(voiles_seed_entry(&m)==42 && calls==4);
}
''', encoding='utf-8')
    run(*flags, '-I', compiler.parent, 'probe.c', 'trace.c', '-o', 'trace', check=True)
    run(root / 'trace', check=True)

    def reject(source):
        entry.write_text(source, encoding='utf-8', newline='')
        p = run(primer, 'emit-c', entry, stdout=subprocess.PIPE)
        assert p.returncode == 1 and not p.stdout and p.stderr.startswith(str(entry) + ':'), p
        return p.stderr

    for newline in ('\n', '\r', '\r\n'):
        message = reject('import host' + newline + 'fn main()->int{' + newline + 'return missing()}')
        assert message == f'{entry}:3:8: 初代種子：未宣告的函式\n', message

    prefix = 'import host\nfn main()->int{'
    for expr in ('9223372036854775808', 'unknown()', 'host.sequence("a")',
                 'host.at()', 'host.at_end("a")', 'host.at("x y")', 'host.at("")',
                 'host.at("x\\n")', 'host.at("x");', '1+', 'n(1)', 'host.unknown()'):
        reject(prefix + 'return ' + expr + '}')
    for invalid in ('', 'import host', original + '\0', original + 'fn main()->int{return 1}',
                    original + 'fn if()->int{return 0}', original + 'trailing',
                    prefix + 'if(1==1){return 1}}', prefix + 'return 0',
                    prefix + 'if(1==1){' * 192 + 'return 0' + '}else{return 1}' * 192 + '}'):
        reject(invalid)
    entry.write_text(original, encoding='utf-8')
    with open('/dev/full', 'wb') as full:
        assert run(primer, 'emit-c', entry, stdout=full).returncode == 1
    print('初代種子核對通過，三路產碼、回呼順序、錯誤拒絕與輸出失敗')


if __name__ == '__main__':
    with TemporaryDirectory() as directory:
        verify(*(Path(arg).resolve(strict=True) for arg in sys.argv[1:]), Path(directory))
