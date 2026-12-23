"""只用交付的標頭核對共用機器與產生程式的執行期，文字均採 UTF-8。"""
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

MACHINE = r'''
#include "seed_machine.h"
#ifdef VOILES_SEED_RUNTIME_H
#error "machine must not include generated program runtime"
#endif
#include <assert.h>
int main(int argc,char **argv) {
    (void)argv;
    SeedMachine machine={.steps=499999};
    seed_enter(&machine,191);
    assert(machine.steps==500000);
    if(argc==2) seed_enter(&machine,0);
    machine.steps=0;
    if(argc==3) seed_enter(&machine,192);
    size_t capacity=0;
    int *p=NULL;
    for(int i=0;i<4097;i++) {
        p=seed_reserve(p,&capacity,(size_t)i,sizeof *p);
        assert(capacity>(size_t)i);
        p[i]=i;
    }
    for(int i=0;i<4097;i++) assert(p[i]==i);
    free(p);
    return 0;
}
'''

RUNTIME = r'''
#define VOILES_RUN
#include "seed_runtime.h"
#include <assert.h>
int main(int argc,char **argv) {
    if(argc==2) {
        SeedInts bytes=seed_read_bytes(argv[1]);
        for(int64_t i=0;i<bytes.count;i++) assert(seed_index(bytes,i)==i%256);
        free(bytes.data);
        return seed_result(bytes.count);
    }
    if(argc==3) return seed_result(seed_pow(strtoll(argv[1],NULL,10),strtoll(argv[2],NULL,10)));
    return 2;
}
'''


def verify(distribution, root):
    def build(name, source):
        unit = root / (name + '.c')
        unit.write_text(source, encoding='utf-8')
        program = root / name
        subprocess.run(['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                        '-I', distribution, unit, '-o', program], cwd=root, timeout=30, check=True)
        return program

    def check(*args, expected='', error=''):
        p = subprocess.run(args, cwd=root, capture_output=True, encoding='utf-8', timeout=20)
        assert (p.returncode, p.stdout, p.stderr) == (int(bool(error)), expected, error), p

    machine = build('machine', MACHINE)
    check(machine)
    check(machine, 'step', error='自舉編譯預算耗盡\n')
    check(machine, 'depth', '192', error='自舉編譯預算耗盡\n')
    runtime = build('runtime', RUNTIME)
    for a, b in [(0, 0), (2, 62), (-2, 63), (-1, 9223372036854775807)]:
        check(runtime, str(a), str(b), expected=f'{a ** b}\n')
    check(runtime, '2', '63', error='voiles: 自舉編譯整數溢位\n')
    check(runtime, '1', '-1', error='voiles: 整數指數不可為負數\n')
    path = root / '位元組 輸入'
    for length in (0, 1, 7, 8, 9, 8191, 8192, 8193):
        path.write_bytes((bytes(range(256)) * 33)[:length])
        check(runtime, path, expected=f'{length}\n')
    check(runtime, root, error=f'無法讀取 {root}\n')
    with open('/dev/full', 'wb') as full:
        failed = subprocess.run([runtime, path], stdout=full, stderr=subprocess.PIPE, timeout=20)
        assert failed.returncode == 1 and not failed.stderr, failed


if __name__ == '__main__':
    with TemporaryDirectory() as directory:
        verify(Path(sys.argv[1]).resolve(strict=True), Path(directory))
