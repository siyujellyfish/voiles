"""逐代比對公開程式的跨模組等待與區塊移交，實際核對各框架持有的文字。"""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from 核對種子模組移交 import PREFIX, TRAILER

# with 的容器節點使用 calloc，釋放時與文字共用同一個計數器。
NODE_TRACKER = """
static void *tracked_calloc(size_t count, size_t size) {
    void *p = calloc(count, size);
    if (p) { ++created; ++live; }
    return p;
}
#define calloc tracked_calloc
"""


def verify_transfers(execute, compare):
    def program(body):
        return 'fn main()->int{\n' + body + '\n}'

    owner = 'var t:str="0"\n'
    move = 'var u:str=t.move()\n'
    restore = move + 't="42"\n'
    result = '\nreturn t.to_int()'
    # 正常離域、續行及失敗展開都要釋放文字。外層宣告必須逐一恢復。
    for body in (
        owner + 'if(true){' + restore + '}else{' + restore + '}' + result,
        owner + 'match(1){case 1{' + restore + '} case _{t="0"}}' + result,
        owner + 'var i:int=0\nwhile(i<2){' + restore + 'i=i+1\ncontinue}' + result,
        owner + 'var xs:list[int]=[40]\nwith xs[0] as x {' + move + 't="2"\nreturn x+t.to_int()}',
        owner + 'try{var n:int=1/0}except EvaluationError{' + restore + '}' + result,
        'try{var t:str="錯"\n' + move + 'return u.to_int()}except TypeConversationError{' +
        'const t:str="42"\n' + move + 'return u.to_int()}',
        owner + 'var b:str="1"\nif(true){' + move + 'var v:str=b.move()\nb="2"\nt="40"}\n'
        'return t.to_int()+b.to_int()',
    ):
        execute(program(body))

    raw = '區塊離開前必須恢復外層持有狀態'
    branch = 'if 各分支的字串移交後必須在合流前重新初始化'
    loop = 'while 每輪的字串移交後必須在離開本體前重新初始化'
    handler = 'except 處理臂的字串移交後必須在合流前重新初始化'
    selection = 'with 區塊的字串移交後必須在離開前重新初始化'
    for body, line, message in (
        ('if(true){' + move + '}else{' + restore + '}', 3, branch),
        ('if(true){' + restore + '}else{' + move + '}', 3, branch),
        ('while(true){' + move + 'break}', 3, loop),
        ('while(true){' + move + 'continue}', 3, loop),
        ('try{var n:int=1/0}except EvaluationError{' + move + '}', 3, handler),
        ('var xs:list[int]=[40]\nwith xs[0] as x {' + move + '}', 4, selection),
        ('var b:str="1"\nif(true){' + move + 'var v:str=b.move()\nb="42"\nb="42"}', 4, branch),
        ('if(true){' + move + 'if(false){t="42"}}', 3, branch),
        ('while(true){\nif(true){' + move + '}\nbreak}', 4, branch),
    ):
        compare(program(owner + body + '\nt="42"\nreturn 42'),
                f'main.voil:{line}:1: 靜態錯誤: {message}\n', detail=raw)
    for arm, detail in ((move, raw), (move + 'var n:int=t.to_int()\nt="0"', '字串已移交')):
        compare(program(owner + 'match(1){case 1{' + arm + '}case _{t="42"}}\nt="42"\nreturn 42'),
                'main.voil:3:1: 靜態錯誤: 此模組語句缺少共享存取證明\n', detail=detail)
    compare(program(owner + move + 'const a:str=t.borrow()\nreturn 42'),
            'main.voil:4:1: 靜態錯誤: 字串借用需要有效且具相應權限的持有者\n',
            detail='字串已移交')
    for body, line in (
        ('const t:str="0"\nvar a:str=t.borrow()', 3),
        (owner + 'const a:str=t.borrow()\nconst b:str=a.borrow()', 4),
    ):
        compare(program(body + '\nreturn 42'),
                f'main.voil:{line}:1: 靜態錯誤: 字串借用需要有效且具相應權限的持有者\n',
                detail='借用來源不可變或已是借用')
    compare(program(owner + 'if(true){' + move + 'var n:int=t.to_int()\nt="42"}' + result),
            'main.voil:4:1: 靜態錯誤: 區域純量初值型別不符\n', detail='字串已移交')
    compare(program(owner + 'if(true){' + move + 'var v:str=t.move()\nt="42"}' + result),
            '需要可獨立持有的字串', detail='字串已移交')
    compare(program(owner + 'const a:str=t.borrow()\nif(true){' + restore + '}\nreturn a.to_int()'),
            '區域字串仍有有效借用', detail='借用已失效')
    for body in (
        restore + 'var n:int=1/0',
        'if(true){' + restore + '}',
        'try{var n:int=1/0}except EvaluationError{' + restore + '}',
    ):
        compare(program(owner + 'try{' + body + '}except EvaluationError{t="0"}' + result),
                '需要可獨立持有的字串', detail='保護區塊不可移交外層字串')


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
                # 公開入口依語句回報，另核對種子入口保留的詳細診斷。
                raw = env.copy()
                raw.pop('VOILES_PUBLIC_CLI')
                results = [run(binary, 'emit-c', entry, environment=raw) for binary in (first, rebuilt)]
                assert results[0] == results[1] and results[0][:2] == (1, '') and detail in results[0][2], results
            return
        assert a[0] == 0 and a[1] and not a[2], (source, a[::2])
        return a[1]

    def execute(source, error=None, *, origin=leaf, line=3):
        code = compare(source)
        c.write_text(PREFIX + NODE_TRACKER + code + TRAILER, encoding='utf-8')
        subprocess.run(['cc', '-std=c11', '-O1', '-DVOILES_RUN', '-I', rebuilt.parent,
                        c, '-o', app], check=True, timeout=30)
        result = run(app)
        if error:
            assert result == (1, '', f'{origin}:{line}:1: 執行期錯誤：{error}\n'), (source, result)
        else:
            assert result == (0, '42\n', ''), (source, result)

    verify_transfers(execute, compare)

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
        compare('import leaf\nfn main()->int{return await leaf.' + call + '}',
                'main.voil:2:16: 靜態錯誤: 需要已驗證的 int 返回值', detail=reason)


if __name__ == '__main__':
    with TemporaryDirectory() as directory:
        verify(*(Path(arg).resolve(strict=True) for arg in sys.argv[1:]), Path(directory))
