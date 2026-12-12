from pathlib import Path
import subprocess
import sys
import tempfile

cli = Path(sys.argv[1]).resolve(strict=True)
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / 'main.voil'
    chain = ''.join(f'fn f{i}()->int{{ return f{i+1}() }}\n' for i in range(128))
    cycle = 'fn f128()->int{ if(false){ return f0() }\nreturn RESULT }\n'
    main = 'fn main()->int{ var xs:list[int] = [1]\nwith xs[0] as x { return f0() + x }\n}'
    for result, reject in [('41', False), ('await leaf()', True)]:
        source = chain + cycle.replace('RESULT', result) + 'async fn leaf()->int{ return 41 }\n' + main
        path.write_text(source, encoding='utf-8')
        run = subprocess.run([cli, 'check', path], capture_output=True, encoding='utf-8', timeout=15)
        assert run.returncode == int(reject) and not run.stdout, run
        if reject:
            assert run.stderr == f'{path}:133:19: 靜態錯誤: VB15-01-A：有效借用不得跨直接 await\n', run
        else:
            assert not run.stderr, run
