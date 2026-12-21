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
