"""以實際系統 cc 核對種子兩代的建置順序、引數、錯誤及清理。"""
import os
from pathlib import Path
from shutil import which
import subprocess
import sys
from tempfile import TemporaryDirectory


def verify(compiler, root):
    source, product = root / '程式 入口.voil', root / '執行 檔'
    scratch = root / '暫存'
    scratch.mkdir()
    trace = root / 'cc.log'
    wrapper = root / 'cc'
    wrapper.write_text(r'''#!/bin/sh
set -eu
printf '%s\n' "$@" >> "$TRACE"
if [ "$STOP" = 2 ]; then
    kill -TERM "$$"
    exit 99
fi
if [ "$STOP" = 1 ]; then
    "$SYSTEM_CC" "$@"
    printf '%s\n' linked >> "$TRACE"
    exit 17
fi
exec "$SYSTEM_CC" "$@"
''', encoding='utf-8')
    wrapper.chmod(0o700)
    env = dict(os.environ, PATH=str(root) + os.pathsep + os.environ['PATH'],
               VOILES_PUBLIC_CLI='1', SYSTEM_CC=which('cc'), TMPDIR=str(scratch), TRACE=str(trace))
    source.write_text('fn main()->int{return argc()+40}\n', encoding='utf-8')
    (root / 'test.voil').write_text('fn main()->int{return 0}\n', encoding='utf-8')
    bad = root / 'bad.voil'
    bad.write_text('fn main()->int{return missing()}\n', encoding='utf-8')

    def check(args, status, flags, *, stop=False, stdout=b'', diagnostic=False, temp=scratch):
        trace.write_text('', encoding='utf-8')
        result = subprocess.run([compiler, *args], cwd=root, timeout=30, capture_output=True,
                                env=dict(env, STOP=str(int(stop)), TMPDIR=str(temp)))
        if (result.returncode, result.stdout, bool(result.stderr)) != (status, stdout, diagnostic):
            raise AssertionError((compiler, args, result))
        if stop:
            reason = 'exit status: 17' if stop == 1 else 'signal: 15'
            if result.stderr.decode('utf-8') != f'原生建置失敗（{reason}）\n':
                raise AssertionError((args, reason, result))
        argv = trace.read_text(encoding='utf-8').splitlines()
        if flags is None:
            if argv:
                raise AssertionError(('不應連結', args, argv))
        else:
            actual = [a for a in argv if a.startswith('-DVOILES_') or a == '-static']
            if actual != flags or argv.count('-o') != 1 or ('linked' in argv) != (stop == 1):
                raise AssertionError((args, flags, argv))
        if any(scratch.iterdir()) or list(root.glob('.voiles-seed-*')):
            raise AssertionError(('建置後留有暫存', args))

    check(['run', 'bad.txt'], 1, None, diagnostic=True)
    check(['run', source], 1, None, diagnostic=True, temp=root / 'absent')
    check(['build', bad, '-o', product], 1, None, diagnostic=True)
    check(['run', source, '--', '', '--tokens'], 0, ['-DVOILES_RUN'], stdout=b'42\n')
    check(['test'], 0, ['-DVOILES_TEST'])
    # 讓 cc 先寫出可執行檔才回報失敗，確定宿主依退出碼決定是否執行或發布。
    for args, flags in [(['run', source], ['-DVOILES_RUN']), (['test', root], ['-DVOILES_TEST']),
                        (['build', source, '-o', product], []), (['pack', source, '-o', product], ['-static'])]:
        # 以空目錄取代 PATH。連結器未能啟動時也要移除中間檔。
        missing = subprocess.run([compiler, *args], cwd=root, timeout=30, capture_output=True,
                                 encoding='utf-8', env=dict(env, PATH=str(scratch)))
        if (missing.returncode != 1 or missing.stdout or not missing.stderr.startswith('無法啟動 cc：')
                or product.exists() or any(scratch.iterdir()) or list(root.glob('.voiles-seed-*'))):
            raise AssertionError(('無法啟動 cc', compiler, args, missing))
        for stop in (1, 2):
            check(args, 1, flags, stop=stop, diagnostic=True)
            if product.exists():
                raise AssertionError(('失敗時發布了產物', args))

    for mode, flags in [('build', []), ('pack', ['-static'])]:
        args = [mode, source, '-o', product]
        # 指定輸出時在目的目錄內建置，即使 TMPDIR 不存在也可成功。
        check(args, 0, flags, temp=root / 'absent')
        run = subprocess.run([product, 'a', 'b'], capture_output=True, timeout=10)
        if (run.returncode, run.stdout, run.stderr) != (42, b'', b''):
            raise AssertionError((mode, run))
        product.write_text('保留既有檔案\n', encoding='utf-8')
        check(args, 1, flags, diagnostic=True)
        if product.read_text(encoding='utf-8') != '保留既有檔案\n':
            raise AssertionError(('覆寫既有檔案', mode))
        product.unlink()


parser, compiler = sys.argv[1:]
for binary in (parser, compiler):
    with TemporaryDirectory() as directory:
        verify(Path(binary).resolve(strict=True), Path(directory))
