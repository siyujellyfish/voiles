"""單檔純量檢查。位置從含 fn main 宣告的第一行開始計算。"""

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


def single_cases():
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
