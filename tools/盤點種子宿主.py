#!/usr/bin/env python3
"""UTF-8：依實際種子建置組態盤點 C 宿主來源及巡覽候選。"""
from pathlib import Path
from collections import Counter
import argparse
import re
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
MARKER = re.compile(r'^#\s+(\d+)\s+"([^"]+)"(?:\s|$)')
LOOP = re.compile(r'\b(?:for|while)\s*\(')
NONCODE = re.compile(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|'
                     r"'(?:\\.|[^'\\])*'", re.DOTALL)


FUNCTION = re.compile(r'^[A-Za-z_][\w *]*?\b(\w+)\s*\([^;{}]*\)\s*\{')
GROUPS = ('分段', '釋放', '平台', '執行期')


def code_mask(text):
    # 保留來源行號，排除字串中的 C 產碼及註解。
    return NONCODE.sub(lambda m: re.sub(r'[^\n]', ' ', m.group()), text)


def loop_lines(text):
    masked = code_mask(text)
    return {masked.count('\n', 0, m.start()) + 1 for m in LOOP.finditer(masked)}


def loop_owners(name, text, active):
    """現有宿主的函式首行包含左大括號，辨識不到的巡覽須明確報錯。"""
    owners = Counter()
    wanted = loop_lines(text) & active
    owner = None
    depth = 0
    for number, line in enumerate(code_mask(text).splitlines(), 1):
        if number not in active:
            continue
        if owner is None:
            match = FUNCTION.match(line)
            if match:
                owner = match[1]
        if number in wanted:
            if owner is None:
                raise AssertionError(f'無法辨識巡覽所屬函式：{name}:{number}')
            owners[name, owner] += 1
        if owner is not None:
            depth += line.count('{') - line.count('}')
            if depth <= 0:
                owner = None
                depth = 0
    return owners


def review_table(text):
    start, end = '<!-- compiler-loops-begin -->', '<!-- compiler-loops-end -->'
    if text.count(start) != 1 or text.count(end) != 1 or text.index(start) >= text.index(end):
        raise AssertionError('宿主巡覽清冊缺少唯一的核對表格')
    rows = text.split(start)[1].split(end)[0].strip().splitlines()
    expected, totals = Counter(), Counter()
    # 空表可能是誤刪。只有明列零且無其他資料列才接受，仍須比對預處理結果。
    if len(rows) == 3 and rows[2].startswith('| 合計 | — | — | 0 | '):
        cols = rows[2].split('|')
        if len(cols) == 7 and cols[5].strip() and not cols[6]:
            return expected, totals
    for row in rows[2:]:
        cols = [part.strip() for part in row.split('|')]
        if len(cols) != 7 or cols[0] or cols[-1] or cols[1] not in GROUPS or not cols[5]:
            raise AssertionError(f'無效的宿主巡覽清冊列：{row}')
        _, group, name, fields, count, _, _ = cols
        subtotal = 0
        for field in fields.split('、'):
            item = re.fullmatch(r'([A-Za-z_]\w*)(?:×([1-9]\d*))?', field)
            if not item or (name, item[1]) in expected:
                raise AssertionError(f'無效或重複的宿主巡覽：{name} {field}')
            number = int(item[2] or 1)
            expected[name, item[1]] = number
            subtotal += number
        if str(subtotal) != count:
            raise AssertionError(f'函式列合計不一致：{row}')
        totals[group] += subtotal
    if not expected:
        raise AssertionError('宿主巡覽清冊為空')
    return expected, totals


def check_boundaries(root, directory, sources, active):
    review = root / 'AI-build/S6-169宿主巡覽清冊.md'
    expected, totals = review_table(review.read_text(encoding='utf-8'))
    actual = Counter()
    for path, source in sources.items():
        actual.update(loop_owners(path.relative_to(directory).as_posix(), source, active[path]))
    if actual != expected:
        raise AssertionError(f'後代宿主巡覽與清冊不同，未列入 {actual-expected}，已移除 {expected-actual}')
    print('compiler_boundaries,' + ','.join(f'{group}={totals[group]}' for group in GROUPS))


def source_map(directory):
    return {p.resolve(): p.read_text(encoding='utf-8')
            for p in sorted(directory.rglob('*'))
            if p.is_file() and p.suffix in {'.c', '.h', '.def'}}


def active_lines(cc, entry, directory, flags, sources):
    # 僅處理條件編譯與 include，不把巨集展開或系統標頭算成手寫宿主。
    cmd = [cc, '-std=c11', '-E', '-fdirectives-only', '-I', str(directory),
           *flags, str(entry)]
    proc = subprocess.run(cmd, check=True, capture_output=True, encoding='utf-8',
                          cwd=directory, timeout=120)
    current = None
    number = 0
    active = {p: set() for p in sources}
    seen = set()
    for line in proc.stdout.splitlines():
        marker = MARKER.match(line)
        if marker:
            number = int(marker[1])
            name = marker[2]
            current = None if name.startswith('<') else (directory / name).resolve()
            if current in sources:
                seen.add(current)
            continue
        if current in sources and line.strip() and not line.lstrip().startswith('#'):
            active[current].add(number)
        number += 1
    if entry.resolve() not in seen:
        raise AssertionError(f'未取得翻譯單元來源位置：{entry}')
    return seen, active


def host_inputs(cc, entry, directory, flags):
    # 以相對路徑交給 cc，避免工作目錄名稱進入 Make 相依規則。
    run = subprocess.run([cc, '-std=c11', '-MM', '-MT', 'host', '-I.', *flags, entry],
                         cwd=directory, check=True, capture_output=True, encoding='utf-8', timeout=120)
    target, sep, deps = run.stdout.partition(':')
    if not sep or target != 'host':
        raise AssertionError(f'無法解析宿主相依：{entry}')
    return {(directory / name).resolve() for name in shlex.split(deps.replace('\\\n', ' '))}


def input_table(text, modes):
    start, end = '<!-- host-inputs-begin -->', '<!-- host-inputs-end -->'
    if text.count(start) != 1 or text.count(end) != 1 or text.index(start) >= text.index(end):
        raise AssertionError('宿主相依清冊缺少唯一的核對表格')
    rows = text.split(start)[1].split(end)[0].strip().splitlines()
    expected = {mode: set() for mode in modes}
    seen = set()
    for row in rows[2:]:
        cols = [part.strip() for part in row.split('|')]
        if len(cols) != 5 or cols[0] or cols[-1] or not all(cols[1:4]):
            raise AssertionError(f'無效的宿主相依列：{row}')
        group = cols[1].split()
        if not set(group) <= expected.keys() or len(group) != len(set(group)):
            raise AssertionError(f'無效的宿主組態：{row}')
        for name in cols[3].split():
            path = name if '/' in name else 'bootstrap/stage0/' + name
            if path in seen:
                raise AssertionError(f'重複的宿主來源：{name}')
            seen.add(path)
            for mode in group:
                expected[mode].add(path)
    if not all(expected.values()):
        raise AssertionError('宿主相依清冊有空白組態')
    return expected


def check_inputs(root, directory, sources, modes, results, cc):
    review = root / 'AI-build/S6-169宿主巡覽清冊.md'
    expected = input_table(review.read_text(encoding='utf-8'), modes)
    covered = set()
    for mode, entries in modes.items():
        inputs = set()
        for entry, flags in entries:
            inputs.update(host_inputs(cc, entry, directory, flags))
        if inputs & sources.keys() != results[mode][0]:
            raise AssertionError(f'{mode} 的相依與前處理來源不符')
        actual = {path.relative_to(root).as_posix() for path in inputs}
        if actual != expected[mode]:
            raise AssertionError(f'{mode} 未列入 {sorted(actual-expected[mode])}，已移除 {sorted(expected[mode]-actual)}')
        covered.update(inputs)
    unused = sources.keys() - covered
    if unused:
        raise AssertionError(f'未分類的宿主來源：{sorted(unused)}')
    print('host_inputs,' + ','.join(f'{mode}={len(names)}' for mode, names in expected.items())
          + f',unique={len(covered)}')


def build_flags(root, directory):
    script = (root / 'tools/bootstrap-stage0.sh').read_text(encoding='utf-8')
    units = re.search(r"(?m)^units='([^']+)'", script)
    if not units:
        raise AssertionError('找不到實際建置單元清單')
    flags = []
    names = set()
    for spec in units[1].split():
        unit, feature = spec.split(':')
        if unit in names or not (directory / (unit + '.voil')).is_file():
            raise AssertionError(f'建置單元不完整：{unit}')
        names.add(unit)
        if feature != '-':
            if not re.fullmatch(r'[A-Z_]+', feature):
                raise AssertionError(f'未知建置開關：{feature}')
            flags.append('-DVOILES_' + feature)
    if len(set(flags)) != len(flags):
        raise AssertionError('重複建置開關')
    # 表產生器也走兩代重建，但不連入 compiler。
    tables = re.findall(r'(?m)^rebuild tables "\$src/(\w+)\.voil" emit-c$', script)
    if len(tables) != 1 or tables[0] in names or not (directory / (tables[0] + '.voil')).is_file():
        raise AssertionError('字素表必須是獨立重建單元')
    version = (root / 'VERSION').read_text(encoding='utf-8').strip()
    if not re.fullmatch(r'[A-Za-z0-9.+-]+', version):
        raise AssertionError('無效版本')
    common = ['-DVOILES_VERSION="' + version + '"']
    return common, flags + ['-DVOILES_SEED_DIGITS'] + common, len(names), len(tables)


def self_test(cc):
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        h = root / 'fixture.h'
        c = root / 'fixture.c'
        h.write_text('#ifdef ENABLE\nwhile (1) {}\n#else\nfor (;;) {}\n#endif\n'
                     '/* while (0) {} */\nconst char *s="for (;;)";\n',
                     encoding='utf-8')
        c.write_text('#include "fixture.h"\nwhile (0) {}\n', encoding='utf-8')
        sources = source_map(root)
        assert loop_lines(sources[h]) == {2, 4}
        _, off = active_lines(cc, c, root, [], sources)
        _, on = active_lines(cc, c, root, ['-DENABLE'], sources)
        assert off[h] & {2, 4} == {4}, off
        assert on[h] & {2, 4} == {2}, on
        assert 2 in off[c] and 2 in on[c]
        # 不含巡覽的外部標頭也必須依實際開關記入相依。
        local = root / '手寫 宿主'
        local.mkdir()
        unit = local / 'unit.c'
        unit.write_text('#ifdef ENABLE\n#include "../fixture.h"\n#endif\n', encoding='utf-8')
        assert host_inputs(cc, unit.name, local, []) == {unit}
        assert host_inputs(cc, unit.name, local, ['-DENABLE']) == {unit, h}

    sample_inputs = ('<!-- host-inputs-begin -->\n標題\n分隔\n'
                     '| seed compiler | 共用 | a.h src/b.c |\n<!-- host-inputs-end -->')
    modes = ('seed', 'compiler')
    expected = {'bootstrap/stage0/a.h', 'src/b.c'}
    assert input_table(sample_inputs, modes) == dict.fromkeys(modes, expected)
    for invalid in ('seed unknown', 'seed seed compiler', 'seed'):
        try:
            input_table(sample_inputs.replace('seed compiler', invalid), modes)
        except AssertionError:
            continue
        raise AssertionError('收下無效的宿主組態')
    try:
        input_table(sample_inputs.replace('src/b.c', 'bootstrap/stage0/a.h'), modes)
    except AssertionError:
        pass
    else:
        raise AssertionError('收下重複的宿主輸入')

    sample = ('static void first(void) {\n'
              '    /* while (1) { */ const char *s = "}";\n'
              '    while (*s) { ++s; }\n'
              '    for (;;) break;\n}\n'
              'static void second(void) { while (1) break; }\n')
    assert loop_owners('f.c', sample, {1, 2, 3, 5, 6}) == {
        ('f.c', 'first'): 1, ('f.c', 'second'): 1}
    assert loop_owners('f.c', sample, set(range(1, 6))) == {('f.c', 'first'): 2}
    sample_table = ('<!-- compiler-loops-begin -->\n標題\n分隔\n'
                    '| 分段 | f.c | first×2、second | 3 | 例 |\n<!-- compiler-loops-end -->')
    assert review_table(sample_table)[0] == {('f.c', 'first'): 2, ('f.c', 'second'): 1}
    row = '| 分段 | f.c | first×2、second | 3 | 例 |'
    zero = '| 合計 | — | — | 0 | 無巡覽 |'
    assert review_table(sample_table.replace(row, zero)) == (Counter(), Counter())
    for invalid in ('', zero.replace('0', '1'), zero + '\n' + row, zero.replace('無巡覽', '')):
        try:
            review_table(sample_table.replace(row, invalid))
        except AssertionError:
            continue
        raise AssertionError('收下無效的零巡覽宣告')
    for invalid in ('first×2、first', 'first×0、second', 'first、second'):
        try:
            review_table(sample_table.replace('first×2、second', invalid))
        except AssertionError:
            continue
        raise AssertionError('收下無效的清冊列')


def inventory(root, cc, check=False):
    directory = (root / 'bootstrap/stage0').resolve()
    sources = source_map(directory)
    common, rebuilt, units, tables = build_flags(root, directory)
    modes = {
        'seed': [('primer.c', [])],
        'reference': [('seed.c', [])],
        'parser': [('stage.c', common)],
        'compiler': [('compiler_host.c', rebuilt), ('position_host.c', rebuilt)],
        'tables': [('text_tables.c', [])],
        'runtime': [('seed_runtime.h', [])],
    }
    results = {}
    for mode, entries in modes.items():
        seen = set()
        active = {p: set() for p in sources}
        for name, flags in entries:
            files, lines = active_lines(cc, directory / name, directory, flags, sources)
            seen.update(files)
            for path, numbers in lines.items():
                active[path].update(numbers)
        results[mode] = seen, active

    print(f'stage0_inventory,units={units},files={len(sources)},'
          f'compiler_flags={len(rebuilt)},table_units={tables}')
    print('file,source_lines,raw_loop_lines,' + ','.join(modes))
    totals = {mode: 0 for mode in modes}
    candidates = []
    for path, content in sources.items():
        relative = path.relative_to(root).as_posix()
        loops = loop_lines(content)
        counts = []
        for mode, (seen, active) in results.items():
            count = len(loops & active[path])
            totals[mode] += count
            counts.append(str(count) if path in seen else '-')
        print(','.join([relative, str(len(content.splitlines())), str(len(loops)), *counts]))
        for number in sorted(loops):
            enabled = [mode for mode, (_, active) in results.items()
                       if number in active[path]]
            candidates.append((relative, number, '+'.join(enabled) or 'inactive',
                               content.splitlines()[number - 1].strip()))
    print('totals,' + ','.join(f'{mode}={n}' for mode, n in totals.items()))
    print('loop_candidate,path,line,active_modes,source')
    for relative, number, modes_text, line in candidates:
        print(f'loop_candidate,{relative},{number},{modes_text},{line}')
    # 候選不是已遷移比例，仍需逐項語意分類。
    if not totals['seed'] or not totals['parser']:
        raise AssertionError('缺少有效宿主候選')
    # 後代允許零巡覽，但必須真的取得兩個入口及後代驅動的有效來源。
    active = results['compiler'][1]
    for entry in ('compiler_host.c', 'position_host.c', 'segment_unit.h'):
        if not active[directory / entry]:
            raise AssertionError(f'未取得後代有效來源：{entry}')
    driver = directory / 'segment_unit.h'
    enabled = ' '.join(line for i, line in enumerate(code_mask(sources[driver]).splitlines(), 1)
                       if i in active[driver])
    if not re.search(r'\bvoiles_diagnostic_entry\s*\(\s*&', enabled):
        raise AssertionError('未啟用後代分段驅動')
    if check:
        check_inputs(root, directory, sources, modes, results, cc)
        check_boundaries(root, directory, sources, results['compiler'][1])
    print('stage0_inventory_complete')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=ROOT)
    parser.add_argument('--cc', default='cc')
    parser.add_argument('--check-boundaries', action='store_true', help='核對四組宿主相依及後代巡覽清冊')
    args = parser.parse_args()
    self_test(args.cc)
    inventory(args.root.resolve(), args.cc, args.check_boundaries)


if __name__ == '__main__':
    main()
