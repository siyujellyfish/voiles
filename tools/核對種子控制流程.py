"""兩代產碼與診斷必須相同，並實際執行後代正例。"""
from pathlib import Path
import subprocess
import sys
import tempfile


def main(body, prefix=''):
    return prefix + '\nfn main()->int{\n' + body + '\n}\n'


def invoke(binary, mode, path):
    result = subprocess.run([binary, mode, path], capture_output=True, encoding='utf-8', timeout=20)
    return result.returncode, result.stdout, result.stderr


def verify(source, expected=42, reason=""):
    path.write_text(source, encoding='utf-8')
    mode = 'check' if expected is None else 'emit-c'
    first = invoke(seed, mode, path)
    second = invoke(rebuilt, mode, path)
    code, out, err = second
    if (first != second or reason not in err or code != int(expected is None) or bool(out) != (expected is not None)
            or bool(err) != (expected is None)):
        raise AssertionError((source, first[0], first[2], code, err))
    if expected is not None:
        actual = invoke(rebuilt, 'run', path)
        if actual != (0, f'{expected}\n', ''):
            raise AssertionError((source, actual))


job = 'async fn job(n:int)->int{return n+1}'
methods = '''struct Cell{
var n:int
fn get()->int{return self.n}
fn get(k:int)->int{return self.n+k}
fn get(k:bool)->bool{return k}
}
'''
cell = 'var c:Cell=Cell(n=40)\n'
seed, rebuilt = sys.argv[1:]
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory) / 'main.voil'
    verify(main('try{try{return 1/0} except TypeConversationError{return 1}} '
                'except EvaluationError as msg{return len(msg)+38}'))
    verify(main('try{try{return 1/0} except EvaluationError{return 2/0}} '
                'except EvaluationError{return 42}'))
    verify(main('var n:int\ntry{n=42} except EvaluationError{n=0}\nreturn n'))
    verify(main('var n:int\ntry{n=42} except EvaluationError{}\nreturn n'), None)
    verify(main('try{return 0} except Unknown{return 1}'), None)
    verify(main('var e:int=1\ntry{return 0} except EvaluationError as e{return 2}'), None)
    verify(main('try{return 0} except EvaluationError as e{}\nreturn len(e)'), None)
    verify(main('return await job(41)', job))
    verify(main('return job(41)', job), None)
    verify(main('return await job(41)', job.removeprefix('async ')), None)
    verify(main('try{return await bad()} except EvaluationError{return 42}',
                'async fn bad()->int{return 1/0}'))
    verify('async fn main()->int{return 42}', None, 'main 必須是同步入口')
    verify(main('return 42', 'async fn bad()->str{return "x"}'), None, '需要整數入口')
    verify(main('return 42', 'async fn bad()->bool{return true}'), None, '種子僅支援整數等待結果')
    verify(main('return 42', 'async fn bad(x:int,y:str)->int{return x}'), None, '直接等待限單一參數')
    verify(main('return 42', 'struct Box{var x:int}\nasync fn bad()->Box{return Box(x=1)}'),
           None, '結構工廠需要無參數函式')
    param_errors = {'list[int]': '容器形參型別不符或跨等待', 'Optional[int]': 'Optional 形參不符或跨等待'}
    for kind in ('bool', 'str', 'float', 'list[int]', 'Optional[int]'):
        verify(main('return 42', f'async fn bad(n:{kind})->int{{return 0}}'), None,
               param_errors.get(kind, '直接等待引數需要 int'))
    result_errors = {'bool': '種子僅支援整數等待結果', 'list[int]': '容器返回型別不符或跨等待',
                     'Optional[int]': 'Optional 返回不符或跨等待'}
    for kind, expr in [('bool', 'true'), ('str', '"x"'), ('none', 'none'),
                       ('Optional[int]', 'none'), ('list[int]', 'xs.move()')]:
        verify(main('return 42', f'async fn bad(xs:int)->{kind}{{return {expr}}}'), None,
               result_errors.get(kind, '直接等待結果需要 int'))
    verify(main(cell + 'return c.get()+2', methods))
    verify(main(cell + 'if(c.get(true)){return c.get(2)}else{return 1}', methods))
    verify(main(cell + 'return c.get(true)', methods), None)
    verify(main(cell + 'return c.other()', methods), None)
    verify(main('return 42', methods.replace('get(k:bool)', 'get(k:int)')), None)
    lib = path.with_name('lib.voil')
    lib.write_text('fn f()->int{return 40}\nfn h()->int{return 2}\n', encoding='utf-8')
    verify(main('return g()+h()', 'import f from lib as g\nimport h from lib'))
    verify(main('return lib.f()+lib.h()', 'import lib'))
    verify(main('return f()', 'import f from lib\nimport h from other'), None)
    verify(main('return f()', 'import f from lib\nimport h'), None)
    lib.write_text('import nested\nfn f()->int{return 42}\n', encoding='utf-8')
    verify(main('return f()', 'import f from lib'), None)
