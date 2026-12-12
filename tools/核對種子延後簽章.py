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
