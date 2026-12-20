from pathlib import Path
import subprocess
import sys
import tempfile

cli = Path(sys.argv[1]).resolve(strict=True)
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / 'main.voil'

    def verify(source, reject, line):
        path.write_text(source, encoding='utf-8')
        run = subprocess.run([cli, 'check', path], capture_output=True, encoding='utf-8', timeout=15)
        assert run.returncode == int(reject) and not run.stdout, run
        if reject:
            assert run.stderr == f'{path}:{line}:19: 靜態錯誤: VB15-01-A：有效借用不得跨直接 await\n', run
        else:
            assert not run.stderr, run

    chain = ''.join(f'fn f{i}()->int{{ return f{i+1}() }}\n' for i in range(128))
    cycle = 'fn f128()->int{ if(false){ return f0() }\nreturn RESULT }\n'
    main = 'fn main()->int{ var xs:list[int] = [1]\nwith xs[0] as x { return f0() + x }\n}'
    for result, reject in [('41', False), ('await leaf()', True)]:
        source = chain + cycle.replace('RESULT', result) + 'async fn leaf()->int{ return 41 }\n' + main
        verify(source, reject, 133)

    # 無值語句、分支提前返回與尾端轉發都要保留呼叫邊，跨越呼叫表擴容和循環。
    effects = ''.join(f'fn f{i}()->none{{ return f{i+1}() }}\n' for i in range(128))
    end = 'fn f128()->none{ if(false){ return f0() }\nvar n:int=RESULT\nreturn none }\n'
    relay = 'fn use()->none{if(true){return f0()}\nreturn none}\n'
    caller = 'fn main()->int{ var xs:list[int] = [1]\nwith xs[0] as x { use()\nreturn x }\n}'
    for result, reject in [('41', False), ('await leaf()', True)]:
        source = effects + end.replace('RESULT', result) + 'async fn leaf()->int{ return 41 }\n'
        verify(source + relay + caller, reject, 136)
