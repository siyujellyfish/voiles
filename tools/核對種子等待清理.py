"""逐代比對公開程式的跨模組等待，實際核對各框架持有的文字。"""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from 核對種子模組移交 import PREFIX, TRAILER


def verify(first, rebuilt, root):
    env = dict(os.environ, VOILES_PUBLIC_CLI='1')
    leaf, entry = root / 'leaf.voil', root / 'main.voil'
    c, app = root / 'app.c', root / 'app'

    def run(*args, environment=env):
        p = subprocess.run(args, env=environment, capture_output=True, encoding='utf-8', timeout=30)
        return p.returncode, p.stdout, p.stderr

    def compare(source, reject=None, *, detail=None):
        entry.write_text(source, encoding='utf-8')
        a, b = (run(binary, 'emit-c', entry) for binary in (first, rebuilt))
        assert a == b, (source, a[::2], b[::2])
        if reject:
            assert a[0] == 1 and not a[1] and reject in a[2], (source, reject, a[::2])
            if detail:
                # 公開入口依語句回報，另核對種子入口保留等待方向的詳細診斷。
                raw = env.copy()
                raw.pop('VOILES_PUBLIC_CLI')
                results = [run(binary, 'emit-c', entry, environment=raw) for binary in (first, rebuilt)]
                assert results[0] == results[1] and results[0][:2] == (1, '') and detail in results[0][2], results
            return
        assert a[0] == 0 and a[1] and not a[2], (source, a[::2])
        return a[1]

    def execute(source, error=None, *, origin=leaf, line=3):
        code = compare(source)
        c.write_text(PREFIX + code + TRAILER, encoding='utf-8')
        subprocess.run(['cc', '-std=c11', '-O1', '-DVOILES_RUN', '-I', rebuilt.parent,
                        c, '-o', app], check=True, timeout=30)
        result = run(app)
        if error:
            assert result == (1, '', f'{origin}:{line}:1: 執行期錯誤：{error}\n'), (source, result)
        else:
            assert result == (0, '42\n', ''), (source, result)

    def job(expression):
        leaf.write_text('async fn job()->int{\nconst text:str="水母"\nreturn ' + expression
                        + '\n}\nfn plain()->int{return 42}\nasync fn _hidden()->int{return 0}\n',
                        encoding='utf-8')

    # 共享文字由入口持有。一般同步呼叫與直接等待都要先退出所有框架。
    shared = 'share label:str="甲"\nfn bad()->int{\nconst value:str="水母"\nreturn value.to_int()\n}\n'
    execute(shared + 'fn main()->int{return bad()}', '整數轉換失敗', origin=entry, line=4)
    execute(shared + 'fn main()->int{try{return bad()} except TypeConversationError{return 42}}')
    for prefix, call in [('import leaf', 'leaf.job()'), ('import job from leaf as work', 'work()')]:
        def program(body, relay='return await ' + call):
            return (prefix + '\nasync fn parent()->int{\nconst x:str="甲"\n' + relay +
                    '\n}\nfn main()->int{\nconst y:str="乙"\n' + body + '\n}\n')

        direct = 'return await parent()'
        job('42')
        execute(program(direct))
        job('text.to_int()')
        execute(program(direct), '整數轉換失敗')
        execute(program('try{return await parent()} except TypeConversationError as msg{return len(msg)+36}',
                        'try{return await ' + call + '} except EvaluationError{return 0}'))
        execute(program('try{return await parent()} except EvaluationError{return 42}',
                        'try{return await ' + call + '} except TypeConversationError as msg{return 1/0}'))
        job('1/0')
        execute(program(direct), '運算失敗')
        execute(program('try{return await parent()} except EvaluationError as msg{return len(msg)+38}'))
        compare(program(direct, 'return ' + call), '需要已驗證的 int 返回值', detail='async 呼叫需要直接等待')
        compare(program('var xs:list[int]=[1]\nwith xs[0] as x {return await parent()+x}'), 'VB15-01-A')

    compare('import leaf\nfn main()->int{return await leaf.plain()}', '需要已驗證的 int 返回值',
            detail='等待需要 async 函式')
    for call, reason in [('_hidden()', '私有模組成員'),
                         ('missing()', '需要模組整數函式'), ('job', '需要模組整數函式')]:
        compare('import leaf\nfn main()->int{return await leaf.' + call + '}', reason)


if __name__ == '__main__':
    with TemporaryDirectory() as directory:
        verify(*(Path(arg).resolve(strict=True) for arg in sys.argv[1:]), Path(directory))
