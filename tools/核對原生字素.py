"""以公開 pack 產物逐一核對 Unicode 15.1.0 字素邊界，保留換行與 NUL。"""
from hashlib import sha256
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

FIXTURE = Path(__file__).resolve().parents[1] / 'tests/fixtures/GraphemeBreakTest-15.1.txt'
DIGEST = 'ed9c5e92fd0911ccbeeb63c97cb19c519ea272ff1112ce843abd991582dd848f'
SOURCE = """fn main()->int{
    const path:str = arg(0)
    const text:str = read_utf8(path)
    var i:int = 0
    while(i < len(text)){
        const cluster:str = text[i]
        stdout(cluster)
        stdout("|")
        i = i + 1
    }
    return 0
}
"""


def vectors():
    raw = FIXTURE.read_bytes()
    if sha256(raw).hexdigest() != DIGEST:
        raise AssertionError('Unicode 15.1.0 字素測試資料與固定版本不符')
    for row, line in enumerate(raw.decode('utf-8').splitlines(), 1):
        body = line.split('#', 1)[0].strip()
        if not body:
            continue
        if not body.startswith('÷') or not body.endswith('÷'):
            raise AssertionError((FIXTURE.name, row, body))
        # 以測試向量給出的斷點組裝每個字素。輸入與預期輸出均保留原始 UTF-8 位元組。
        clusters = []
        for part in body.split('÷')[1:-1]:
            cluster = ''.join(chr(int(t, 16)) for t in part.split() if t != '×')
            clusters.append(cluster.encode('utf-8'))
        yield row, b''.join(clusters), b''.join(c + b'|' for c in clusters)


def verify(cli, env=None):
    with TemporaryDirectory() as tmp:
        base = Path(tmp)
        source, probe, data = base / '入口.voil', base / 'clusters', base / 'vector.txt'
        source.write_text(SOURCE, encoding='utf-8')
        result = subprocess.run([cli, 'pack', source, '-o', probe], env=env, capture_output=True,
                                encoding='utf-8', timeout=60)
        if (result.returncode, result.stdout, result.stderr) != (0, '', ''):
            raise AssertionError(result)
        count = 0
        for row, value, expected in vectors():
            data.write_bytes(value)
            result = subprocess.run([probe, data], capture_output=True, timeout=10)
            if (result.returncode, result.stdout, result.stderr) != (0, expected, b''):
                raise AssertionError((FIXTURE.name, row, expected, result))
            count += 1
        if count != 1187:
            raise AssertionError(count)
        print(f'Unicode 15.1.0 原生字素核對通過 {count} 組')


if __name__ == '__main__':
    verify(Path(sys.argv[1]).resolve(strict=True))
