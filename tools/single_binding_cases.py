"""單檔純量檢查。位置從含 fn main 宣告的第一行開始計算。"""

from itertools import product

INITIAL_TYPE = '靜態錯誤: 宣告初始化型別與明確型別不符'
ASSIGN_TYPE = '靜態錯誤: 賦值右值必須與宣告型別一致'
DUPLICATE = '靜態錯誤: 同一作用域重複宣告變數'
INITIAL_FORM = '語法錯誤: 首版宣告初始化僅接受相符型別常值或合法具名變數'
ASSIGN_FORM = '語法錯誤: 首版 var 賦值只接受同型別常值或合法具名變數'


def binding_cases():
    cases = [
        ('var n:int=1\nconst m:int=n\nn=m', ''),
        ('var b:bool=false\nconst c:bool=b\nb=c', ''),
        ('var b:bool\nb=true\nconst c:bool=b', ''),
        ('var b:bool=true # 註解\nif(b){\n    var a:int=1\n}', ''),
        ('const n:int=true', f'2:13: {INITIAL_TYPE}'),
        ('var b:bool=42', f'2:12: {INITIAL_TYPE}'),
        ('const n:int=1\nvar b:bool=n', f'3:12: {INITIAL_TYPE}'),
        ('const a:bool=true\nvar b:int=a', f'3:11: {INITIAL_TYPE}'),
        ('var n:int=0\nn=true', f'3:3: {ASSIGN_TYPE}'),
        ('var b:bool=false\nb=42', f'3:3: {ASSIGN_TYPE}'),
        ('var n:int\nconst b:bool=true\nn=b', f'4:3: {ASSIGN_TYPE}'),
        ('var b:bool\nconst n:int=1\nb=n', f'4:3: {ASSIGN_TYPE}'),
        ('const b:bool=false\n  b=true', '3:3: 靜態錯誤: const 宣告不可再次賦值'),
        ('var b:bool=true\n  const b:bool=false', f'3:3: {DUPLICATE}'),
        ('var n:int=0\n  var n:bool', f'3:3: {DUPLICATE}'),
        ('  absent=42', '2:3: 靜態錯誤: 賦值目標尚未宣告'),
        ('var b:bool\nb=missing', '3:3: 靜態錯誤: 找不到已宣告且可讀取的具名變數'),
        ('var n:int=f()', f'2:14: {INITIAL_FORM}'),
        ('const b:bool=(true)', f'2:20: {INITIAL_FORM}'),
        ('var b:bool=true\nb=(false)', f'3:10: {ASSIGN_FORM}'),
        ('var n:int=1\nn=f()', f'3:6: {ASSIGN_FORM}'),
        ('var a:int=1\nvar b:int=a.move()', f'3:19: {INITIAL_FORM}'),
        ('var a:int=1\nvar b:int=0\nb=a.move()', f'4:11: {ASSIGN_FORM}'),
        ('const b:bool=true and false', '2:19: 語法錯誤: 語句之間必須以換行分隔'),
    ]
    for number, (body, error) in enumerate(cases):
        code = 'fn main()->int{\n' + body + '\nreturn 42\n}\n'
        if 'f()' in body:
            code += 'fn f()->int{return 3}\n'
        yield f'binding-{number:02d}.voil', code, error


def condition_cases():
    """以條件後的右括號作為不允許形式的錯誤位置，保留內層語法錯誤。"""
    form = '語法錯誤: 首版一般條件限 bool 常值或已綁定 bool 名稱'
    close = '語法錯誤: if 與 else if 條件缺少右圓括號'
    operand = '語法錯誤: 缺少合法運算元或首版未支援此運算式'
    routine = 'fn main()->int{\nvar n:int=1\nconst b:bool=true\n'
    ending = '{\n    n=2\n}\nreturn n\n}\nfn flag()->bool{return true}\n'
    for index, condition in enumerate(('true', 'false', 'b', ' b # 保留註解\n')):
        yield f'condition-ok-{index:02d}.voil', routine + f'if({condition})' + ending, ''
    for index, condition in enumerate((
        '0', ' 42  ', '0b10', '1.25', '"文字"', '(true)', '((b))', 'flag()',
        '9223372036854775808', '0o52', '0xFFFF_FFFF_FFFF_FFFF', '0x_',
        '0b1_0', '2_3.0_4', 'b[1][0]', 'b.move().next()[n+flag()]',
        'n+1', 'true + false', '1-(2+3)', 'b.move()', 'b. move().next()',
        'b[n]', 'b[n + 1].value()', '(b[0]).get()[1]', 'missing()', 'n - flag()',
    )):
        prefix = 'if(' + condition
        yield (f'condition-form-{index:02d}.voil', routine + prefix + ')' + ending,
               f'4:{len(prefix.encode("utf-8")) + 1}: {form}')
    for index, (head, expected) in enumerate((
        ('if(n)', '4:4: 靜態錯誤: if 條件必須具有 bool 型別'),
        ('if( missing )', '4:5: 靜態錯誤: 找不到已宣告且可讀取的具名變數'),
        ('if(false){n=4}else if(flag())', f'4:29: {form}'),
        ('if(true and false)', f'4:9: {close}'),
        ('if(b == true)', f'4:6: {close}'),
        ('if()', f'4:4: {operand}'),
        ('if(-1)', f'4:4: {operand}'),
        ('if(n + )', f'4:8: {operand}'),
        ('if((b + 2 ] )', '4:11: 語法錯誤: 算術分組缺少右圓括號'),
        ('if(b[n)', '4:7: 語法錯誤: 索引缺少右中括號'),
        ('if(flag(1))', '4:9: 語法錯誤: 首版零引數函式呼叫必須為空引數列表'),
        ('if(b.move(1))', '4:11: 語法錯誤: 目前內部語法辨識只處理無引數方法形式'),
        ('if(b.())', '4:7: 語法錯誤: 方法呼叫缺少方法名稱'),
        ('if(b.test)', '4:10: 語法錯誤: 方法呼叫缺少左圓括號'),
        ('if((true) # 註解\n  )', f'5:3: {form}'),
    )):
        yield f'condition-detail-{index:02d}.voil', routine + head + ending, expected


def branch_cases():
    """每一臂必須返回或完成外層初始化。無 else 時另有未進入任何一臂的路徑。"""
    reason = '靜態錯誤: 變數在所有可達路徑完成初始化前不可讀取'
    for name, ty, value, use, column in (
        ('n', 'int', '1', 'return n', 8),
        ('flag', 'bool', 'true', 'if(flag){return 1}\nreturn 2', 4),
    ):
        start = f'fn main()->int{{\nvar {name}:{ty}\n'
        assign = f'{name}={value}'
        arms = (
            ('return 0', True), (assign, True),
            (f'var {name}:{ty}={value}', False), ('var u:int=0', False),
            (f'if(true){{{assign}}}else{{return 0}}', True),
            (f'if(false){{{assign}}}', False),
        )
        for count in (2, 3):
            for index, cases in enumerate(product(arms, repeat=count)):
                chain = f'if(true){{{cases[0][0]}}}\nelse if(false){{{cases[1][0]}}}\n'
                if count == 3:
                    chain += f'else{{{cases[2][0]}}}\n'
                ready = count == 3 and all(done for _, done in cases)
                error = '' if ready else f'{count+3}:{column}: {reason}'
                yield f'branch-{ty}-{count}-{index:03d}.voil', start + chain + use + '\n}\n', error


def deferred_cases():
    """函式內的第一筆流程錯誤要等所有全域初值檢查完成，仍須早於入口型別。"""
    pending = '靜態錯誤: 變數在所有可達路徑完成初始化前不可讀取'
    immutable = '靜態錯誤: const 宣告不可再次賦值'
    invisible = '靜態錯誤: 具名來源不存在可見宣告'
    for name, ty, value in (('a', 'int', '1'), ('b', 'bool', 'true')):
        body = f'fn f()->int{{\nconst c:{ty}={value}\nvar {name}:{ty}\n'
        write = f'c={value}'
        read = f'c={name}'
        main = 'fn main()->bool{return true}\n'
        for index, (statements, reason) in enumerate((
            (write + '\n' + read, f'4:1: {immutable}'),
            (read + '\n' + write, f'4:3: {pending}'),
            (f'if(true){{{read}}}else{{{write}}}', f'4:12: {pending}'),
            (f'if(true){{{write}}}else{{{read}}}', f'4:10: {immutable}'),
        )):
            code = body + statements + '\nreturn 1}\n' + main
            line = code.count('\n') + 1
            for case, (suffix, expected) in enumerate((
                ('', reason),
                ('var n:int=n\n', f'{line}:11: {invisible}'),
                ('var n:int\nvar m:int=n\n', f'{line+1}:11: {pending}'),
            )):
                yield f'defer-{ty}-{index}-{case}.voil', code + suffix, expected


def single_cases():
    yield from deferred_cases()
    yield from branch_cases()
    yield from scalar_scope_cases()
    yield from phase_cases()
    yield from return_cases()
    yield from call_cases()
    yield from binding_cases()
    yield from condition_cases()
    for index, value in enumerate(('b[0]', 'b.move().next()', 'b. move()[n]', 'b[0]+1',
                                   '(true + 1)', '"字"', '1.25', 'n+flag().next()')):
        prefix = 'fn main()->int{\nvar n:int=1\nconst b:bool=true\n'
        suffix = '\nreturn n\n}\nfn flag()->bool{return true}\n'
        for label, head, reason in [('initial', 'var a:int=', INITIAL_FORM), ('assign', 'n=', ASSIGN_FORM)]:
            line = head + value
            yield (f'{label}-complex-{index:02d}.voil', prefix + line + suffix,
                   f'4:{len(line.encode("utf-8")) + 1}: {reason}')

    # 單檔的欄位從 1 起算，取 UTF-8 位元組。行尾註解後停在第一個換行。
    for index, (line, reason) in enumerate((
        ('var t:int=n + 2   ', INITIAL_FORM),
        ('var t:int=n[0] # 中文', INITIAL_FORM),
        ('n=flag()  # 回傳', ASSIGN_FORM),
        ('n=1+2 """註解""" ', ASSIGN_FORM),
        ('var t:int=1 + ', '語法錯誤: 缺少合法運算元或首版未支援此運算式'),
        ('n=1- # 缺少運算元', '語法錯誤: 缺少合法運算元或首版未支援此運算式'),
    )):
        code = 'fn main()->int{\nvar n:int=1\n' + line + '\nreturn n\n}\n'
        yield f'boundary-{index:02d}.voil', code, f'3:{len(line.encode("utf-8")) + 1}: {reason}'


def call_cases():
    """單檔回傳式允許前向參照。名稱錯誤指向呼叫，型別錯誤指向整個運算元。"""
    declarations = 'fn flag()->bool{return true}\nfn value()->int{return 42}\n'
    unknown = '靜態錯誤: 找不到合法的無參數函式宣告'
    mismatch = '靜態錯誤: 回傳值型別與函式標註不一致'
    left = '靜態錯誤: 整數加減左運算元必須為 int'
    right = '靜態錯誤: 整數加減右運算元必須為 int'
    for index, (expr, column, reason) in enumerate((
        ('value()', 0, ''), ('(value())', 0, ''), ('value() + value()', 0, ''),
        ('value() - (value() - 1)', 0, ''), ('main()', 0, ''),
        ('absent()', 8, unknown), ('((absent()))', 10, unknown),
        ('value()+missing()', 16, unknown), ('1 - (absent())', 13, unknown),
        ('flag()', 8, mismatch), ('  ((flag()))', 10, mismatch),
        ('flag()+1', 8, left), ('1 - flag()', 12, right),
        ('value() + (flag())', 18, right), ('(flag()) + value()', 8, left),
        ('value() - (flag() + 1)', 19, left), ('1+(1+flag())', 13, right),
        ('flag()+value()-value()', 8, left), ('flag()+missing()', 15, unknown),
        ('(true)', 8, mismatch), ('((false)) + 1', 8, left),
        ('1 + (false)', 12, right), ('(true)+value()', 8, left),
        ('flag()+flag()', 8, left), ('1+2 - flag() + 3', 14, right),
    )):
        main = 'fn main()->int{\nreturn ' + expr + '\n}\n'
        for label, code, line in [('forward', main + declarations, 2), ('prior', declarations + main, 4)]:
            error = f'{line}:{column}: {reason}' if reason else ''
            yield f'call-{label}-{index:02d}.voil', code, error
    for index, (expr, reason) in enumerate((
        ('(42)', mismatch), ('((1+2))', mismatch), ('(value())', mismatch),
        ('flag()', ''), ('value()', mismatch), ('unknown()', unknown), ('self()', ''),
    )):
        source = 'fn self()->bool{\nreturn ' + expr + '\n}\n' + declarations + 'fn main()->int{return 0}\n'
        yield f'call-bool-{index:02d}.voil', source, f'2:8: {reason}' if reason else ''


def return_cases():
    """回傳預讀先完成語法，再由原有型別及常值檢查接手。"""
    start = 'fn main()->int{\n'
    end = '\n}\n'
    separator = '語法錯誤: 語句之間必須以換行分隔'
    form = '語法錯誤: 首版 return 不接受此運算式來源'
    operand = '語法錯誤: 缺少合法運算元或首版未支援此運算式'
    statement = '語法錯誤: 首版不接受的語句或未核准語法'
    for index, expr in enumerate((
        '1 + 2', '42 # 註解', '(1 +\n 2)', '(1\n + 2)', '(\n(0x2A)\n)',
        '1 """中\n文""" + 2', '(1 # 略過\n + 2)', '0b1_0 + 0o50',
        '0-9223372036854775807-1', '0x7FFF_FFFF_FFFF_FFFF', '(1+(2-3))',
    )):
        yield f'return-ok-{index:02d}.voil', start + 'return ' + expr + end, ''
    for index, tail in enumerate((
        '* 2', '/ 2', '// 2', '% 2', '** 2', '== 2', '< 2', '..2', ';', 'other', 'and true',
    )):
        yield f'return-separator-{index:02d}.voil', start + 'return 1 ' + tail + end, f'2:10: {separator}'
    for index, expr in enumerate((
        '1.25', '"中文字"', 'value[0]', 'value.move()', '(value).next()[1]', '1 + x.get()',
        '((1.25))', '(1 + arr[0])', 'f().next()', '"x" + true', 'b.move() # 中文',
        'true + "字"', 'missing() + a[0]', '1.0 + 9223372036854775808', 'b[0] + (1+2)',
    )):
        line = 'return ' + expr
        yield (f'return-form-{index:02d}.voil', start + line + end,
               f'2:{len(line.encode("utf-8")) + 1}: {form}')
    for index, (line, location, reason) in enumerate((
        ('return', '2:7', operand), ('return 1+', '2:10', operand),
        ('return 1+\n2', '2:10', operand), ('return 1 + #字\n2', '2:16', operand),
        ('return 1\n  + 2', '3:3', statement), ('return 1\n/2', '3:1', statement),
        ('return 1\n(2)', '3:1', statement), ('return\n42', '2:7', operand),
        ('return -1', '2:8', operand), ('return -0x8000000000000000', '2:8', operand),
        ('return -0x8000000000000001', '2:8', operand), ('return 1 - -1', '2:12', operand),
        ('return ()', '2:9', operand), ('return (1+)', '2:11', operand),
        ('return (42', '3:1', '語法錯誤: 算術分組缺少右圓括號'),
        ('return (1 / 2)', '2:11', '語法錯誤: 算術分組缺少右圓括號'),
        ('return x[1', '2:11', '語法錯誤: 索引缺少右中括號'),
        ('return f(1)', '2:10', '語法錯誤: 首版零引數函式呼叫必須為空引數列表'),
        ('return b.test(1)', '2:15', '語法錯誤: 目前內部語法辨識只處理無引數方法形式'),
        ('return b.test', '2:14', '語法錯誤: 方法呼叫缺少左圓括號'),
        ('return true + 1 / 2', '2:17', separator),
        ('return 9223372036854775808 / 2', '2:28', separator),
        ('return 0b102', '2:12', separator),
        ('return missing() / 2', '2:18', separator),
    )):
        yield f'return-error-{index:02d}.voil', start + line + end, f'{location}: {reason}'
    yield 'return-no-eol.voil', start + 'return 42}', ''
    yield 'return-early.voil', start + 'if(true){return 1}\nreturn 0' + end, ''
    yield 'return-no-brace.voil', start + 'return 1', '1:15: 語法錯誤: 區塊左大括號缺少右大括號'


def phase_cases():
    """以同檔交錯的錯誤核對 check_file 順序。無位置的入口診斷保留冒號後空格。"""
    missing = '靜態錯誤: 找不到已宣告且可讀取的具名變數'
    call = '靜態錯誤: 找不到合法的無參數函式宣告'
    value = '靜態錯誤: 回傳值型別與函式標註不一致'
    overflow = '靜態錯誤: 已確定的整數運算超出有號 64 位元範圍'
    pending = '靜態錯誤: 變數在所有可達路徑完成初始化前不可讀取'
    immutable = '靜態錯誤: const 宣告不可再次賦值'
    operand = '語法錯誤: 缺少合法運算元或首版未支援此運算式'
    last = '語法錯誤: 函式最外層最後一條語句必須為明確 return'
    duplicate = '靜態錯誤: 頂層作用域重複宣告變數'
    entry = ' 靜態錯誤: 首版單檔來源缺少合法的 fn main()'
    definition = '靜態錯誤: 首版函式名稱不能有歧義或重複無參數簽章'
    signature = '靜態錯誤: 首版入口 fn main() 必須標註 -> int'
    main = 'fn main()->int{return 42}'
    bad = 'fn main()->bool{return true}'
    # 完整檔案先核對括號、字串與編碼。每一筆都須保持原始順序。
    files = [
        ('', '1:1: 語法錯誤: 來源檔案至少需要合法頂層宣告'),
        ('#註解', '1:5: 語法錯誤: 來源檔案至少需要合法頂層宣告'),
        ('#註解\n', '1:8: 語法錯誤: 來源檔案至少需要合法頂層宣告'),
        ('const a:int', '1:11: 語法錯誤: const 宣告時必須立即初始化'),
        ('fn main()->int{var n:int}', f'1:25: {last}'),
        ('fn main()->int{var n:int}\n', f'1:26: {last}'),
        ('fn main()->int{\nvar n:int=1\nif(true){\n    var t:int=1\n    const t:int=2\n'
         '    return t\n}else{return n}\n}', f'8:1: {last}'),
        ('fn main()->int{\nreturn missing()\n}\nfn late()->int{return 1+\n}', f'4:25: {operand}'),
        ('fn f()->int{return unknown}\nfn f()->int{}', '2:13: 語法錯誤: 語句區塊至少必須有一條語句'),
        ('fn a()->int{return missing()}', entry),
        ('var x:int=true', entry),
        ('var x:int=missing\nvar x:int=0', f'2:1: {duplicate}'),
        ('fn a()->int{return missing()}\n  fn a()->bool{return true}', f'2:3: {definition}'),
        (main + '\n' + bad, f'2:1: {definition}'),
        ('var n:int=true\n' + main + '\nvar n:bool=true', f'3:1: {duplicate}'),
        ('var a:int=false\n' + main, f'1:11: {INITIAL_TYPE}'),
        ('var a:int=42\nconst b:bool=a\n' + main, f'2:14: {INITIAL_TYPE}'),
        ('var a:bool #註解\nconst b:bool=a\n' + main, f'2:14: {pending}'),
        ('var a:int=1\nconst a:bool=false\n' + main, f'2:1: {duplicate}'),
        ('const a:int\n' + main, '1:12: 語法錯誤: const 宣告時必須立即初始化'),
        ('var a:int=true\nfn main()->int{return missing()}', f'2:23: {call}'),
        ('fn main()->int{return n}\nvar n:int=1', f'1:23: {missing}'),
        ('var n:int=1\nfn main()->int{return n}', ''),
        ('fn main()->int{return f()}\nfn f()->int{return 42}', ''),
        ('fn f()->int{return g()}\nfn g()->int{return f()}\n' + main, ''),
        ('fn main()->int{return f()}\nfn f()->bool{return true}', f'1:23: {value}'),
        ('fn main()->int{return f()}\nfn f()->bool{return missing}', f'2:21: {missing}'),
        ('fn main()->int{return f()}\nfn f()->bool{return 42}', f'1:23: {value}'),
        ('fn main()->bool{return 42}', f'1:24: {value}'),
        (bad, f'1:1: {signature}'),
        ('  ' + bad + '\nfn f()->int{return missing}', f'2:20: {missing}'),
        (bad + '\nfn f()->int{return true}', f'2:20: {value}'),
        (bad + '\nfn f()->int{\nvar n:int\nreturn n}', f'4:8: {pending}'),
        ('var n:int\nfn f()->int{\nn=1\nreturn n}\nfn main()->int{return n}', f'5:23: {pending}'),
        ('fn main()->int{\nvar n:int\nreturn n}\nvar t:bool\nconst b:bool=t', f'5:14: {pending}'),
        ('fn main()->int{\nvar n:int\nreturn n}\nvar t:bool=1', f'4:12: {INITIAL_TYPE}'),
        ('var a:int\nvar b:int=a\nfn main()->int{return missing()}', f'3:23: {call}'),
        ('fn main()->int{var x:int=true\nreturn missing()}\n}', '3:1: 語法錯誤: 不成對的區塊右大括號'),
        ('} \nfn main()->int{\n"未閉合\\q\n  """ }',
         '1:1: 語法錯誤: 不成對的區塊右大括號\n2:15: 語法錯誤: 區塊左大括號缺少右大括號\n'
         '3:1: 語法錯誤: 字串缺少結束雙引號\n3:11: 詞彙錯誤: 字串含未知跳脫序列\n'
         '4:3: 語法錯誤: 多行註解缺少結束標記'),
        ('{\n"\\u{_}\\q"\n#�\n"\\u{1 2}"\n}',
         '2:7: 詞彙錯誤: 字串含未知跳脫序列\n3:2: 詞彙錯誤: 來源包含首版不接受的 U+FFFD 字元\n'
         '4:2: 語法錯誤: Unicode 跳脫內不允許空白'),
        ('#�\n} \n{\n#�',
         '1:2: 詞彙錯誤: 來源包含首版不接受的 U+FFFD 字元\n2:1: 語法錯誤: 不成對的區塊右大括號\n'
         '3:1: 語法錯誤: 區塊左大括號缺少右大括號\n4:2: 詞彙錯誤: 來源包含首版不接受的 U+FFFD 字元'),
        ('fn main()->int{\nvar n:int=true\nreturn "\\u{1234567} \\q"\n}',
         '3:9: 語法錯誤: Unicode 跳脫最多六位十六進位數字\n3:21: 詞彙錯誤: 字串含未知跳脫序列'),
        ('"\\uA\\u{　}"', '1:2: 語法錯誤: Unicode 跳脫缺少左大括號\n1:5: 語法錯誤: Unicode 跳脫內不允許空白'),
        ('"\\u{aa\n' + main, '1:1: 語法錯誤: 字串缺少結束雙引號\n1:2: 語法錯誤: Unicode 跳脫缺少右大括號'),
        ('"abc\\', '1:1: 語法錯誤: 字串缺少結束雙引號\n1:5: 語法錯誤: 字串跳脫不完整'),
    ]
    bodies = [
        ('const x:int \t # end\nreturn 42', '2:20: 語法錯誤: const 宣告時必須立即初始化'),
        ('var n:int=true\nreturn 1+', f'3:10: {operand}'),
        ('var n:int=true\nreturn missing()', f'3:8: {call}'),
        ('return true + missing()', f'2:15: {call}'),
        ('return missing() + (9223372036854775807+1)', f'2:8: {call}'),
        ('return (9223372036854775807+1) + missing', f'2:34: {missing}'),
        ('return 9223372036854775808 + missing', f'2:30: {missing}'),
        ('return true + (9223372036854775807+1)', f'2:16: {overflow}'),
        ('return a + missing()', f'2:8: {missing}'),
        ('var n:int=0\nvar n:int=missing\nreturn n', f'3:1: {DUPLICATE}'),
        ('var n:int=n\nreturn n', f'2:11: {missing}'),
        ('var n:int=1\nif(true){var n:int=n\nreturn n}\nreturn n', ''),
        ('if(true){var t:int=0}\nreturn t', f'3:8: {missing}'),
        ('var n:int\nconst v:int=n\nreturn true', f'4:8: {value}'),
        ('var n:int\nn=n\nreturn n', f'3:3: {pending}'),
        ('const n:int=1\nvar other:int\nn=other\nreturn n', f'4:3: {pending}'),
        ('const n:int=1\nn=2\nreturn true', f'4:8: {value}'),
        ('const n:int=1\nn=true\nreturn n', f'3:3: {ASSIGN_TYPE}'),
        ('const n:int=1\nn=2\nreturn n', f'3:1: {immutable}'),
        ('var n:int\nif(true){n=1}\nreturn n', f'4:8: {pending}'),
        ('var n:int\nif(true){n=1}else{return 0}\nreturn n', ''),
        ('var n:int\nif(true){return 0}else if(false){n=1}else{n=2}\nreturn n', ''),
        ('var n:int\nif(true){var n:int=0}else{n=1}\nreturn n', f'4:8: {pending}'),
        ('var n:int\nif(true){return 1}else{return 0}\nreturn n', ''),
        ('var n:int\nif(true){if(false){return 0}else{n=1}}\nelse{n=2}\nreturn n', ''),
        ('var n:int\nif(true){if(false){n=0}}else{n=2}\nreturn n', f'4:8: {pending}'),
        ('var b:bool\nif(true){b=true}else if(b){return 1}else{b=false}\nreturn 0', f'3:25: {pending}'),
        ('var n:int\nvar m:int\nif(true){n=1}else{m=1}\nreturn m+n', f'5:8: {pending}'),
        ('var n:int\nif(true){n=1}else{n=0}\nif(false){var n:int\nreturn n}\nreturn n', f'5:8: {pending}'),
        ('var n:int\nreturn 0\nreturn missing()', f'4:8: {call}'),
        ('var n:int\nreturn n\nreturn true', f'4:8: {value}'),
    ]
    for index, (text, error) in enumerate(files):
        yield f'phase-file-{index:02d}.voil', text, error
    for index, (text, error) in enumerate(bodies):
        yield f'phase-body-{index:02d}.voil', 'fn main()->int{\n' + text + '\n}\n', error


def scalar_scope_cases():
    """每次只改變宣告身分、純量型別或可寫性。離開分支後必須再次讀到外層。"""
    values = {'int': '42', 'bool': 'true'}
    other = {'int': 'bool', 'bool': 'int'}
    pending = '靜態錯誤: 變數在所有可達路徑完成初始化前不可讀取'
    immutable = '靜態錯誤: const 宣告不可再次賦值'
    for outer in values:
        for inner in values:
            for kind in ('var', 'const'):
                label = f'scalar-{outer}-{inner}-{kind}'
                start = f'fn main()->int{{\nconst x:{outer}={values[outer]}\nif(true){{\n'
                end = f'\n}}\nconst restored:{outer}=x\nreturn 0\n}}\n'
                decl = f'{kind} x:{inner}={values[inner]}'
                same = f'{kind} x:{inner}=x'
                # 初值查外層，完成宣告後的讀寫查內層。
                for case, body, error in (
                    ('read', decl + f'\nconst y:{inner}=x', ''),
                    ('copy', same, '' if outer == inner else f'4:{len(same)}: {INITIAL_TYPE}'),
                    ('write', decl + f'\nx={values[inner]}', '' if kind == 'var' else f'5:1: {immutable}'),
                    ('mismatch', decl + f'\nx={values[other[inner]]}', f'5:3: {ASSIGN_TYPE}'),
                ):
                    yield f'{label}-{case}.voil', start + body + end, error

            start = f'fn main()->int{{\nvar x:{outer}\nif(true){{\n'
            end = f'\n}}\nconst y:{outer}=x\nreturn 0\n}}\n'
            hidden = f'var x:{inner}\nx={values[inner]}'
            passed = f'x={values[outer]}'
            column = len(f'const y:{outer}=') + 1
            yield (f'scalar-hidden-{outer}-{inner}.voil', start + hidden + '\n}else{\n' + passed + end,
                   f'9:{column}: {pending}')
            yield f'scalar-exit-{outer}-{inner}.voil', start + hidden + '\nreturn 1\n}else{\n' + passed + end, ''

            prefix = f'fn read()->{outer}{{\nreturn (later())\n}}\n'
            target = f'fn later()->{inner}{{return {values[inner]}}}\n'
            reason = '' if outer == inner else '2:8: 靜態錯誤: 回傳值型別與函式標註不一致'
            yield f'scalar-call-{outer}-{inner}.voil', prefix + target + 'fn main()->int{return 0}', reason
