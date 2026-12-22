"""用實際來源逐筆核對字素區間，錯誤資料不可產出部分標頭。"""
from hashlib import sha256
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def expected(source):
    # 從專案的 Rust 常數獨立轉出每筆上下界及屬性，避免兩代犯同樣的錯。
    rows = ['enum {Other,Start,LV,LVT,CR,LF,Control,L,V,T,Extend,ZWJ,SpacingMark,Prepend,'
            'Consonant,Linker,Extended_Pictographic,Regional_Indicator};',
            'typedef struct {uint32_t first,last; unsigned prop;} Range;']
    for table in ('GCB', 'EP', 'INCB'):
        body = source.split('const ' + table + ':', 1)[1].split('];', 1)[0]
        rows.append(f'static const Range {table}[]={{')
        for line in body.splitlines()[1:]:
            if not line or line.startswith('//'):
                continue
            match = re.fullmatch(r'\s*\((0[xX]\w+),(0[xX]\w+),"([A-Za-z_]+)"\),', line)
            assert match, line
            lo, hi, name = match.groups()
            rows.append(f'{{{int(lo, 16)},{int(hi, 16)},{name}}},')
        rows.append('};')
    return '\n'.join(rows) + '\n'


def verify(generator, source, result=None, row=None):
    run = subprocess.run([generator], input=source, capture_output=True, encoding='utf-8', timeout=10)
    if result is not None:
        assert (run.returncode, run.stdout, run.stderr) == (0, result, ''), (run.returncode, run.stderr)
    else:
        assert run.returncode == 1 and not run.stdout and 'Unicode 表' in run.stderr, run
        if row is not None:
            assert f'第 {row} 行' in run.stderr, run


root = Path(__file__).resolve().parents[1]
src = root / 'bootstrap/stage0'
compiler = Path(sys.argv[1]).resolve(strict=True)
# 固定儲存庫內 Unicode 15.1.0 的衍生表與對應授權，升級時連同官方向量一併核對。
source = (root / 'src/grapheme_data.rs').read_bytes()
notice = (root / 'src/Unicode-License.txt').read_bytes()
if sha256(source).hexdigest() != '1774d94afe20debb8762cb3dad794093e6ac0ab5db9b83b3c4da988d6a7ac285':
    raise AssertionError('Unicode 15.1.0 資料表與固定版本不符')
if sha256(notice).hexdigest() != '489bef018d50a1adeec1bd7d142f1f7b061b1de9b65d60225dcd26179708de48':
    raise AssertionError('Unicode 15.1.0 授權與固定版本不符')
if (compiler.parent / 'Unicode-License.txt').read_bytes() != notice:
    raise AssertionError('編譯器隨附的 Unicode 授權與來源不同')
data = source.decode('utf-8')
header = (compiler.parent / 'seed_tables.h').read_text(encoding='utf-8')
assert header == expected(data)
with tempfile.TemporaryDirectory() as temp:
    generated = Path(temp) / 'tables.c'
    tool = Path(temp) / 'tables'
    with generated.open('w', encoding='utf-8') as output:
        subprocess.run([compiler, 'emit-c', src / 'text_tables.voil'], stdout=output, check=True, timeout=20)
    subprocess.run(['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-I', src,
                    generated, src / 'text_tables.c', '-o', tool], check=True, timeout=30)
    verify(tool, data, header)
    verify(tool, data.replace('\n', '\r\n'), header)

    tiny = '''const GCB: &[(u32,u32,&str)] = &[
    (0x0,0x9,"Control"),
    (0XA,0xA,"LF"),
];
const EP: &[(u32,u32,&str)] = &[
    (0x10FfFf,0x10ffff,"Extended_Pictographic"),
];
const INCB: &[(u32,u32,&str)] = &[
    (0x0000,0x11,"Extend"),
];'''
    verify(tool, tiny, expected(tiny))
    verify(tool, '// ' + '測試' * 300 + '\n\n' + tiny, expected(tiny))
    for before, after, row in [
        ('GCB:', 'EP:', 1), ('u32', 'u16', 1), ('0x0,', '0x,', 2),
        ('0x0,', '0xg,', 2), ('0x0,', '0x100000000,', 2),
        ('0x0,', '0xA,', 2), ('0XA,', '0x9,', 3),
        ('"Control"', '"Unknown"', 2), ('"Control"', '"Linker"', 2),
        ('"LF"', '"LF" ', 3), ('"LF"', '"LF\x00"', 3), ('"LF"),', '"LF"),extra', 3),
        ('];', '];extra', 4), ('0x10ffff', '0x110000', 6),
        ('"Extended_Pictographic"', '"Extend"', 6), ('INCB:', 'GCB:', 8),
        ('"Extend"', '"Prepend"', 9), ('    (0x0000,0x11,"Extend"),\n', '', 9),
    ]:
        assert before in tiny
        verify(tool, tiny.replace(before, after, 1), row=row)
    for bad in ('', tiny[:-2], tiny + '\n' + tiny, tiny + '\n//\x00'):
        verify(tool, bad)
