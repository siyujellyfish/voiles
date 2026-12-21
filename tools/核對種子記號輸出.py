"""核對詞法器的一般與精簡記號列，包含寫入時與清空緩衝區時的失敗。"""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def verify(command, stream, expected):
    run = subprocess.run(command, stdout=stream, stderr=subprocess.PIPE, timeout=20)
    if (run.returncode, run.stdout, run.stderr) != expected:
        raise AssertionError((command, run.returncode, (run.stdout or b'')[:100], run.stderr))


def check(command, rows):
    verify(command, subprocess.PIPE, (0, rows.encode('utf-8'), b''))
    failure = (1, None, '無法寫入輸出\n'.encode('utf-8'))
    with open('/dev/full', 'w', encoding='utf-8') as full:
        verify(command, full, failure)
    reader, writer = os.pipe()
    os.close(reader)
    with os.fdopen(writer, 'w', encoding='utf-8') as pipe:
        verify(command, pipe, failure)


if len(sys.argv) < 2:
    raise SystemExit('需要詞法器路徑')
with TemporaryDirectory() as directory:
    path = Path(directory) / 'input.voil'
    for count in (0, 2049):
        path.write_text('x\n' * count, encoding='utf-8')
        size = count * 2
        for flags in ([], ['--compact']):
            rows = []
            for i in range(0, size, 2):
                rows.append(f'2 {i} {i+1}\n')
                if not flags:
                    rows.append(f'7 {i+1} {i+2}\n')
            rows.append(f'9 {size} {size}\n')
            for lexer in sys.argv[1:]:
                check([lexer, path, *flags], ''.join(rows))
