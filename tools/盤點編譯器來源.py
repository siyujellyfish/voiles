"""用真實記號與產碼核對引導來源、呼叫點及仍需宿主的操作，所有文字採 UTF-8。"""
import argparse
from collections import Counter, defaultdict
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory

from 盤點種子宿主 import active_lines, build_flags, source_map, NONCODE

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
    calls = []
    function = None
    for i, token in enumerate(terms):
        if token == (1, b'fn') and i+1 < len(terms):
            function = terms[i+1][1].decode('utf-8')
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
        arg = terms[i+4][1].decode('utf-8') if arity else 'NULL'
        if not function:
            raise AssertionError('宿主呼叫不在已知函式內')
        calls.append((function, name, arg))
    return calls


def check_emission(calls, generated):
    # 種子直寫字串，只有 C11 三字元組的問號會補跳脫。比對順序可抓出同型實參互換。
    expected = [(op, arg.replace('?', r'\?')) for _, op, arg in calls]
    actual = CALL.findall(generated)
    if actual != expected:
        index = next((i for i, (a, b) in enumerate(zip(actual, expected)) if a != b),
                     min(len(actual), len(expected)))
        raise AssertionError(f'第 {index+1} 處宿主呼叫不符 {actual[index:index+1]}，預期 {expected[index:index+1]}')


def host_index():
    """只保留本次開關下編入後代的 C 行，按單元入口所在檔找可用的操作標籤。"""
    directory = ROOT / 'bootstrap/stage0'
    sources = source_map(directory)
    _, flags, _, _ = build_flags(ROOT, directory)
    active = defaultdict(set)
    for entry in ('compiler_host.c', 'position_host.c'):
        _, lines = active_lines('cc', directory / entry, directory, flags, sources)
        for path, numbers in lines.items():
            active[path].update(numbers)
    texts = {p.name: '\n'.join(line for n, line in enumerate(sources[p].splitlines(), 1) if n in nums)
             for p, nums in active.items() if nums}
    for path in (directory / 'text_tables.c', ROOT / 'bootstrap/cli/platform.c'):
        texts[path.name] = path.read_text(encoding='utf-8')
    owners = defaultdict(set)
    labels = {}
    for path, text in texts.items():
        # 排除註解、產生的字串及僅宣告的 extern 入口。
        masked = NONCODE.sub(lambda m: ' ' * len(m[0]), text)
        for line in masked.splitlines():
            if not line.lstrip().startswith('extern '):
                for unit in re.findall(r'\bvoiles_(\w+)_entry\b', line):
                    owners[unit].add(path)
        labels[path] = {m[1] for m in re.finditer(r'\bstrcmp\(op,\s*"(\w+)"\)', text)
                        if masked[m.start()] == 's'}
    owners.update({'text_borrows': owners['borrow'], 'collection_access': owners['collection'],
                   'text_tables': {'text_tables.c'}, 'parser': {'parser_host.h'},
                   'compiler': {'compiler_host.c', 'parser_host.h'}, 'cli/main': {'platform.c'}})
    rust = (ROOT / 'src/bootstrap_host.rs').read_text(encoding='utf-8')
    labels['bootstrap_host.rs'] = set(re.findall(r'(?m)^\s*fn (\w+)\(', rust))
    return owners, labels


def routes(relative, calls, index, details):
    owners, labels = index
    unit = 'cli/main' if relative == 'cli/main.voil' else Path(relative).stem
    files = owners[unit] if calls else set()
    counts = Counter()
    for function, op, arg in calls:
        target = op
        candidates = files
        if relative == 'compiler.voil':
            # native_action("x") 經 compiler_host.c 轉成 parser_host.h 的 seed_x。
            if op == 'native_action':
                if op not in labels['compiler_host.c']:
                    raise AssertionError('缺少原生動作分派')
                target = 'seed_' + arg[1:-1]
                candidates = {'parser_host.h'}
            elif not function.startswith('native_'):
                candidates = {'compiler_host.c'}
        matches = sorted(path for path in candidates if target in labels[path])
        if relative == 'compiler.voil' and matches and op in {'is_str_return', 'if_has_continuation'}:
            route = 'Rust 橋接固定否'
        elif relative == 'compiler.voil' and matches and op == 'at_typed_int_call':
            route = 'Rust 橋接固定是'
        elif matches:
            route = ','.join(matches)
        elif (relative == 'compiler.voil' and function != 'main' and not function.startswith('native_')
              and op in labels['bootstrap_host.rs']):
            # emit-rust 僅供引導子集。其餘查詢默認否，未實作動作會報錯。
            route = 'Rust 橋接預設否' if op.startswith('at_') else 'Rust 橋接未實作'
        else:
            raise AssertionError(f'{relative} {function} 找不到 {target} 的宿主分派')
        counts[route] += 1
        if details:
            print(f'{relative} {function} {op}({arg}) → {route} {target}')
    return counts


def self_test(lexer, root):
    # 註解與字串內的假呼叫不可列入，重複的實際呼叫則逐一計入。
    source = root / '檢查.voil'
    data = ('# host.fake()\nimport host\nfn main()->int{return host.at("host.false()")'
            ' + host.at_end() + host.at_end()}').encode('utf-8')
    source.write_text(data.decode('utf-8'), encoding='utf-8')
    rows = run(lexer, source, '--compact')
    valid = {'at': 1, 'at_end': 0}
    calls = source_calls(data, rows, valid)
    assert calls == [('main', 'at', '"host.false()"'), ('main', 'at_end', 'NULL'), ('main', 'at_end', 'NULL')]
    for bad in ('', 'int64_t operand_0 = s->host(s->context,"at","wrong");'):
        try:
            check_emission(calls[:1], bad)
        except AssertionError:
            continue
        raise AssertionError('未拒絕遺失或同型換值的產碼')
    # 宣告過但綁錯單元、未知的原生動作不能混入 Rust 橋接缺口。
    wrong = ({'compiler': {'compiler_host.c'}},
             {'compiler_host.c': {'native_action'}, 'parser_host.h': set(), 'bootstrap_host.rs': {'field'}})
    for call in [('native_binding', 'native_action', '"fake"'), ('native_binding', 'field', 'NULL')]:
        try:
            routes('compiler.voil', [call], wrong, False)
        except AssertionError:
            continue
        raise AssertionError('未拒絕錯置的原生宿主動作')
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
    index = host_index()
    dispatch = Counter()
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
                try:
                    check_emission(calls, generated)
                except AssertionError as error:
                    raise AssertionError(f'{relative} {error}') from error
                dispatch.update(routes(relative, calls, index, details))
                if relative != 'lexer/main.voil':
                    tokens.write_text(rows, encoding='utf-8')
                    if generated != run(compiler, mode, source, '--tokens', tokens):
                        raise AssertionError(f'精簡記號產碼不符 {relative}')
                    compact += 1
                files += 1
                used.update((op, int(arg != 'NULL')) for _, op, arg in calls)
            total.update(used)
            print(f'{group} 來源 {len(paths)}，宿主操作 {len(used)}，呼叫點 {sum(used.values())}')
    print(f'兩代產碼 {files}，精簡記號 {compact}，宿主操作 {len(total)}，呼叫點 {sum(total.values())}')
    for category, limit in (('Rust 橋接預設否', 25), ('Rust 橋接固定否', 3),
                            ('Rust 橋接固定是', 1), ('Rust 橋接未實作', 88)):
        count = dispatch.pop(category, 0)
        if count > limit:
            raise AssertionError(f'{category} 呼叫點由 {limit} 增至 {count}')
        print(category, count)
    print('可對照宿主分派的靜態呼叫點', sum(dispatch.values()))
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
