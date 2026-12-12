"""比較初代 C 驗證與重建後的 Voiles 驗證，含多個錯誤的優先順序。"""
from pathlib import Path
import subprocess
import sys
import tempfile

text_fn = 'fn f(n:str)->int{return 42}'
int_fn = 'fn f()->int{return 42}'
bool_fn = 'fn f()->bool{return true}'
branch = 'if(f()){return 1}else{return 0}'
cases = [
    (text_fn, 'return f(n="a")', ''),
    (text_fn, 'return f("a") + f(n="b")', ''),
    (bool_fn, branch, ''),
    (int_fn, 'return f()', ''),
    (int_fn, branch, '呼叫需要 bool 返回函式'),
    (bool_fn, 'return f(1)', '呼叫需要 int 返回函式'),
    (text_fn, 'return f()', '實參數量不符'),
    (int_fn, 'return f(1)', '實參數量不符'),
    (text_fn, 'return f(x=1)', '未知具名參數'),
    (text_fn, 'return f(n=1)', '實參型別不符'),
    (text_fn, 'return f("a") + f(1)', '實參型別不符'),
    (text_fn, 'return missing() + f(1)', '實參型別不符'),
    (int_fn, 'return missing()', '呼叫未宣告函式'),
    (int_fn, 'return missing(1)', '實參數量不符'),
]
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory) / 'main.voil'
    for fn, body, message in cases:
        main = 'fn main()->int{' + body + '}'
        for lines in ((main, fn), (fn, main)):
            path.write_text('\n'.join(lines) + '\n', encoding='utf-8')
            expected = f'{path}:3:1: {message}\n' if message else ''
            for compiler in sys.argv[1:]:
                result = subprocess.run([compiler, 'check', path], capture_output=True,
                                        encoding='utf-8', timeout=10)
                if (result.returncode, result.stdout, result.stderr) != (int(bool(message)), '', expected):
                    raise AssertionError((lines, expected, result))

    # 每層呼叫各自記錄已指定的槽位。混用位置與具名引數時也需檢查重複。
    for args, diagnostic in [
        ('right=8,left=50', ''),
        ('50,right=8', ''),
        ('50,left=8', '36: 重複具名引數'),
        ('right=8,50', '36: 具名引數之後需要參數名稱'),
        ('right=8,right=50', '42: 重複具名引數'),
        ('a=8,left=50', '30: 未知具名引數'),
        ('left=50,a=8', '38: 未知具名引數'),
        ('left=50,right=diff(right=2,left=10)', ''),
        ('right=diff(10,2),left=50', ''),
        ('left=50,right=diff(right=2,10)', '55: 具名引數之後需要參數名稱'),
    ]:
        path.write_text('fn diff(left:int,right:int)->int{return left-right}\n'
                        'fn main()->int{return diff(' + args + ')}\n', encoding='utf-8')
        for compiler in sys.argv[1:]:
            # 初代解析器在隔離驗收中已移離執行期，僅由後代實際執行。
            mode = 'run' if not diagnostic and compiler == sys.argv[-1] else 'check'
            result = subprocess.run([compiler, mode, path], capture_output=True, encoding='utf-8', timeout=15)
            expected = (1, '', f'{path}:2:{diagnostic}\n') if diagnostic else (0, '42\n' if mode == 'run' else '', '')
            if (result.returncode, result.stdout, result.stderr) != expected:
                raise AssertionError((args, expected, result))
