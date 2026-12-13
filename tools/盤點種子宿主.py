#!/usr/bin/env python3
"""UTF-8：依實際種子建置組態盤點 C 宿主來源及巡覽候選。"""
from pathlib import Path
import argparse
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
MARKER = re.compile(r'^#\s+(\d+)\s+"([^"]+)"(?:\s|$)')
LOOP = re.compile(r'\b(?:for|while)\s*\(')
NONCODE = re.compile(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|'
                     r"'(?:\\.|[^'\\])*'", re.DOTALL)


def loop_lines(text):
    # 保留來源行號，排除字串中的 C 產碼及註解。
    masked = NONCODE.sub(lambda m: ''.join('\n' if c == '\n' else ' '
                                           for c in m.group()), text)
    return {masked.count('\n', 0, m.start()) + 1 for m in LOOP.finditer(masked)}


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
    version = (root / 'VERSION').read_text(encoding='utf-8').strip()
    if not re.fullmatch(r'[A-Za-z0-9.+-]+', version):
        raise AssertionError('無效版本')
    common = ['-DVOILES_VERSION="' + version + '"']
    return common, flags + ['-DVOILES_SEED_DIGITS'] + common, len(names)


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


def inventory(root, cc):
    directory = (root / 'bootstrap/stage0').resolve()
    sources = source_map(directory)
    common, rebuilt, units = build_flags(root, directory)
    modes = {
        'seed': [('seed.c', [])],
        'parser': [('stage.c', common)],
        'compiler': [('compiler_host.c', rebuilt), ('position_host.c', rebuilt)],
        'tables': [('text_tables.c', [])],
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
          f'compiler_flags={len(rebuilt)}')
    print('file,source_lines,raw_loop_lines,seed,parser,compiler,tables')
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
    if not totals['compiler'] or not totals['seed']:
        raise AssertionError('缺少有效宿主候選')
    print('stage0_inventory_complete')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=ROOT)
    parser.add_argument('--cc', default='cc')
    args = parser.parse_args()
    self_test(args.cc)
    inventory(args.root.resolve(), args.cc)


if __name__ == '__main__':
    main()
