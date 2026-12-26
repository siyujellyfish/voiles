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


# 依主要責任分組，不把可變實參的整個入口視為同一個語意判斷。
# 逐一列名，避免新操作僅因名稱前綴相似而自動通過核對。
HOST_ROLES = {
    '命令與平台': """
        cli_count cli_first cli_third cli_extension cli_option cli_action
        option_is option_flag option_fact
    """,
    '來源與診斷': """
        source_byte following_byte line_start unit_byte diagnostic_fact diagnostic_word
        at at_end expect name scan_take scan_step
    """,
    '編譯與引導': """
        native_target sequence sequence_is native_action native_term parser_phase
        driver_fact driver_step seed_open seed_close seed_end
    """,
    '單檔語意與宣告': """
        single_mode single_take single_atom single_read single_push single_group single_reduce
        single_error single_type single_decl decl_take decl_probe simple_local at_simple_local
        seed_single_global initializer_fact local_run local_fact local local_type
        at_empty_int_assignment at_empty_int_local at_int_assignment at_int_local
        empty_int_assignment_start empty_int_local int_assignment_finish int_assignment_start
        int_local_finish int_local_start seed_local seed_local_end assign_fact assign_step assign_take assign_write
    """,
    '模組與共享': """
        at_module_call module_call module_import module_fact entry_step entry_ref entry_fact entry_line module_next
        import_take import_action import_fact shared_step shared_take seed_import
    """,
    '借用與生命週期': """
        borrow_fact borrow_step borrow_write next_alias expire_alias ownership_fact
        next_pending keep_pending clear_pending release_next
        at_dict_borrow dict_alias dict_owner finish_dict_borrow
        list_alias list_owner finish_list_borrow
        at_str_borrow_argument at_str_move_argument str_borrow_argument str_move_argument
    """,
    '控制流程與例外': """
        if_flow_return if_flow_scope_start if_has_continuation if_scope_else if_scope_finish if_scope_start
        while_scope_finish while_scope_start exception_binding exception_category finish_try finish_try_flow
        try_flow_handler try_flow_start try_handler try_has_continuation try_start unsupported_try_flow
        finish_match finish_match_arm match_boolean_subject match_integer_subject match_pattern match_start
        match_wildcard statement_fact statement_action flow_fact look_fact look_step look_take flow_action handler_action handler_type
        body_action loop_action branch_action pattern_action condition_fact condition_write selection_action
        scope_fact scope_step scope_take scope_write branch_body_fact branch_body_step branch_body_take
        branch_body_write seed_match seed_with seed_try seed_if seed_branch seed_else seed_bool_branch
    """,
    '函式與呼叫': """
        argument at_call at_typed_int_call bool_call call finish_call finish_function finish_names
        function method parameter parameter_type return_start typed_int_call next_call call_fact mark_caller
        next_incoming next_signature signature_fact next_method method_fact header_step function_fact
        function_step call_kind call_step
        invoke_fact invoke_step invoke_take invoke_write await_fact standard_name standard_take
        standard_step standard_write seed_function seed_return seed_return_end
    """,
    '結構與方法': """
        at_field at_field_write constructor constructor_field field field_default field_target field_value
        finish_constructor finish_structure structure record_fact record_next record_action member_take
        member_type member_fact member_step instance_fact instance_step instance_take instance_write
        dispatch_fact dispatch_step dispatch_take dispatch_write
         seed_record
    """,
    '容器與元素': """
        at_dict_local at_dict_set at_len at_list_append at_list_local at_list_pop
        at_nested_dict_local at_nested_list_local dict_key dict_local dict_selector dict_set dict_set_key
        finish_dict finish_dict_set finish_list finish_list_append finish_nested_dict finish_nested_dict_value
        finish_nested_list finish_nested_row list_append list_item list_len list_local list_pop nested_dict_key
        nested_dict_local nested_item nested_list_local nested_row collection_fact collection_state
        container_fact collection_take collection_step item_step item_write collection_write
        buffer_take buffer_fact buffer_step buffer_line buffer_write buffer_run
    """,
    '文字與格式': """
        at_str_assignment at_str_literal_argument at_str_local is_str_return mark_str_return str_assignment
        str_literal_argument str_local str_return_statement format_take format_digit format_kind format_value
        string_fact string_step string_take string_write
    """,
    '純量與運算式': """
        at_bool_group_or_call at_conversion at_integer bool_value open_negations close_negations
        conversion literal mark_bool_return value operator_mode operator_take operator_open
        operator_close operator_operand factor_action decimal_fact optional_fact candidate_fact candidate_step optional_bind optional_take candidate_write
        flag_step flag_write scan_type  real_fact real_step real_take
        real_write logic_fact logic_step logic_take logic_write logic_repeat logic_compare
        int_fact int_name int_take int_step int_write
        at_bool_value is_bool_return seed_compare seed_term seed_bool_result
    """,
    '產碼與配置': """
        emit output_step output_fact digit_fact digit_write digit_select c_line c_fact c_runtime c_part layout prototype
    """,
}


def classify(arities, groups):
    names = Counter(op for ops in groups.values() for op in ops.split())
    missing = arities.keys() - names.keys()
    extra = names.keys() - arities.keys()
    repeated = [op for op, n in names.items() if n != 1]
    if missing or extra or repeated:
        raise AssertionError(f'宿主責任未分類 {sorted(missing)}，多餘 {sorted(extra)}，重複 {sorted(repeated)}')
    return {op: role for role, ops in groups.items() for op in ops.split()}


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
    for broken in ('', 'at at', 'at unknown'):
        try:
            classify({'at': 1}, {'測試': broken})
        except AssertionError:
            continue
        raise AssertionError('未拒絕有缺漏、重複或未宣告的宿主責任')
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
    roles = classify(arities, HOST_ROLES)
    locations = defaultdict(set)
    arguments = defaultdict(set)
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
                for _, op, arg in calls:
                    locations[op].add(relative)
                    if arg != 'NULL':
                        arguments[op].add(arg)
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
    # 同一操作跨單元與參數使用時只算一種，呼叫點則保留所有出現次數。
    accounted = 0
    for role in HOST_ROLES:
        names = sorted(op for op in roles if roles[op] == role)
        counts = {op: total[op, arities[op]] for op in names}
        points = sum(counts.values())
        accounted += points
        print(f'責任 {role}，宣告 {len(names)}，使用 {sum(bool(n) for n in counts.values())}，呼叫點 {points}')
        if details:
            for op, count in counts.items():
                print(f'操作 {role} {op}/{arities[op]} 呼叫點 {count}，不同實參 {len(arguments[op])}，'
                      f'來源 {",".join(sorted(locations[op])) or "無"}')
    if accounted != sum(total.values()) or accounted != sum(dispatch.values()):
        raise AssertionError('宿主責任、產碼與分派呼叫點數不符')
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
    cli.add_argument('--details', action='store_true', help='列出逐筆分派、各操作責任、來源、不同實參及呼叫點數')
    args = cli.parse_args()
    verify(args.parser.resolve(strict=True), args.compiler.resolve(strict=True),
           args.lexer.resolve(strict=True), args.details)
