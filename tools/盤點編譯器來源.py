"""用真實記號與產碼核對引導來源、呼叫點及仍需宿主的操作，所有文字採 UTF-8。"""
import argparse
from collections import Counter
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]
# 只認運算元賦值，排除宿主寫出的字串內容。
CALL = re.compile(r'^int64_t operand_\d+ = s->host\(s->context,"(\w+)",(NULL|"(?:[^"\\]|\\.)*")\);$', re.M)


def groups():
    build = (ROOT / 'tools/bootstrap-stage0.sh').read_text(encoding='utf-8')
    units = re.findall(r"(?m)^units='([^']+)'", build)
    if len(units) != 1:
        raise AssertionError('無法辨識編譯器建置清單')
    result = {
        '引導解析器': ['stage0/parser.voil'],
        '編譯器入口': ['compiler.voil'],
        '編譯器單元': ['stage0/' + item.split(':')[0] + '.voil' for item in units[0].split()],
        '數字核心': ['digits.voil'],
        '字素表': ['stage0/text_tables.voil'],
        '詞法器': ['lexer/main.voil', 'lexer/scanner.voil'],
        '公開命令': ['cli/main.voil'],
    }
    files = ROOT / 'bootstrap'
    found = Counter(f.relative_to(files).as_posix() for f in files.rglob('*.voil'))
    planned = Counter(f for names in result.values() for f in names)
    if found != planned:
        raise AssertionError(f'未分類 {found-planned}，遺失或重複 {planned-found}')
    return result


def declarations():
    result = {}
    for file in ('host.def', 'parser_ops.def'):
        text = (ROOT / 'bootstrap/stage0' / file).read_text(encoding='utf-8')
        for name, arity in re.findall(r'^HOST\((\w+), ([01])\)$', text, re.M):
            if name in result:
                raise AssertionError(f'重複宿主操作 {name}')
            result[name] = int(arity)
    return result


def source_calls(data, rows, arities):
    terms = []
    last = 0
    lines = rows.splitlines()
    if not lines or lines[-1] != f'9 {len(data)} {len(data)}':
        raise AssertionError('缺少對應來源長度的結尾記號')
    for line in lines[:-1]:
        kind, start, end = map(int, line.split())
        if not last <= start < end <= len(data):
            raise AssertionError(f'記號跨度錯誤 {line}')
        terms.append((kind, data[start:end]))
        last = end
    calls = Counter()
    for i, token in enumerate(terms):
        if token != (2, b'host') or terms[i+1:i+2] != [(5, b'.')]:
            continue
        if i+4 >= len(terms):
            raise AssertionError('未完成的宿主呼叫')
        ident, opening = terms[i+2:i+4]
        name = ident[1].decode('utf-8')
        if ident[0] != 2 or opening != (5, b'(') or name not in arities:
            raise AssertionError(f'未知宿主操作 {name}')
        arity = arities[name]
        if i+4+arity >= len(terms) or (arity and terms[i+4][0] != 4) or terms[i+4+arity] != (5, b')'):
            raise AssertionError(f'宿主實參不符 {name}')
        calls[name, arity] += 1
    return calls


def self_test(lexer, root):
    # 註解與字串內的假呼叫不可列入，重複的實際呼叫則逐一計入。
    source = root / '檢查.voil'
    data = ('# host.fake()\nimport host\nfn main()->int{return host.at("host.false()")'
            ' + host.at_end() + host.at_end()}').encode('utf-8')
    source.write_text(data.decode('utf-8'), encoding='utf-8')
    rows = run(lexer, source, '--compact')
    valid = {'at': 1, 'at_end': 0}
    assert source_calls(data, rows, valid) == {('at', 1): 1, ('at_end', 0): 2}
    for table, stream in (({'at': 1}, rows), ({**valid, 'at': 0}, rows),
                          ({**valid, 'at_end': 1}, rows), (valid, rows.splitlines()[0])):
        try:
            source_calls(data, stream, table)
        except AssertionError:
            continue
        raise AssertionError('未拒絕錯誤宿主宣告或不完整記號')


def verify(parser, compiler, lexer, details):
    arities = declarations()
    total = Counter()
    files = compact = 0
    with TemporaryDirectory() as directory:
        self_test(lexer, Path(directory))
        tokens = Path(directory) / 'rows'
        for group, paths in groups().items():
            used = Counter()
            for relative in paths:
                source = ROOT / 'bootstrap' / relative
                mode = 'emit-digits-c' if relative == 'digits.voil' else 'emit-c'
                rows = run(lexer, source, '--compact')
                # 記號跨度按 UTF-8 位元組計算，不能經過換行轉換。
                with source.open('r', encoding='utf-8', newline='') as stream:
                    calls = source_calls(stream.read().encode('utf-8'), rows, arities)
                generated = run(compiler, mode, source)
                if generated != run(parser, mode, source):
                    raise AssertionError(f'兩代產碼不符 {relative}')
                emitted = Counter((name, int(arg != 'NULL')) for name, arg in CALL.findall(generated))
                if calls != emitted:
                    raise AssertionError(f'{relative} 未發射 {calls-emitted}，額外發射 {emitted-calls}')
                if relative != 'lexer/main.voil':
                    tokens.write_text(rows, encoding='utf-8')
                    if generated != run(compiler, mode, source, '--tokens', tokens):
                        raise AssertionError(f'精簡記號產碼不符 {relative}')
                    compact += 1
                files += 1
                used.update(calls)
                if details:
                    print(relative, ' '.join(f'{name}×{n}' for (name, _), n in sorted(calls.items())))
            total.update(used)
            print(f'{group} 來源 {len(paths)}，宿主操作 {len(used)}，呼叫點 {sum(used.values())}')
    print(f'兩代產碼 {files}，精簡記號 {compact}，宿主操作 {len(total)}，呼叫點 {sum(total.values())}')
    unused = sorted(arities.keys() - {name for name, _ in total})
    print('本批來源未呼叫', '、'.join(unused) if unused else '無')


def run(*args):
    p = subprocess.run(args, capture_output=True, timeout=45)
    if p.returncode or not p.stdout or p.stderr:
        raise AssertionError((args, p.returncode, p.stderr.decode('utf-8')))
    return p.stdout.decode('utf-8')


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ('parser', 'compiler', 'lexer'):
        cli.add_argument(name, type=Path)
    cli.add_argument('--details', action='store_true', help='逐檔列出所需宿主操作與呼叫點數')
    args = cli.parse_args()
    verify(args.parser.resolve(strict=True), args.compiler.resolve(strict=True),
           args.lexer.resolve(strict=True), args.details)
