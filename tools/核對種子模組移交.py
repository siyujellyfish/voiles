"""依賴圖完成後才可發射 C。核對宣告來源、共享初始化與離開框架時的清理。"""
from pathlib import Path
import os
import subprocess
import sys
from tempfile import TemporaryDirectory

from 核對種子結構參數 import PREFIX

# 未捕捉的錯誤會由 fail 呼叫 exit，這條路徑也必須先清理所有移交的文字。
TRAILER = """
#undef main
static void verify_release(void) {
    if (!created || live) _Exit(77);
}
int main(int argc,char **argv) {
    if (atexit(verify_release)) return 78;
    return program_main(argc,argv);
}
"""

BOX = 'struct Box{\nvar n:int=42\nvar label:str="甲"\n}\n'
OWNER = 'import Box from dep as B\n'
RECEIVER = 'import Box from dep as T\nfn take(a:T)->int{return a.n}\n'
BODY = 'fn main()->int{\nvar a:B=B()\nreturn receiver.take(a.move())\n}\n'
ENTRY = OWNER + 'import receiver\n' + BODY


def verify(seed, compiler, root):
    entry = root / 'main.voil'
    env = dict(os.environ, VOILES_PUBLIC_CLI='1')

    def write(module, contents):
        (root / (module + '.voil')).write_text(contents, encoding='utf-8')

    def run(*args):
        p = subprocess.run(args, env=env, capture_output=True, encoding='utf-8', timeout=45)
        return p.returncode, p.stdout, p.stderr

    def compare(source, reason=None, *, detail=None):
        write('main', source)
        first = run(seed, 'emit-c', entry)
        second = run(compiler, 'emit-c', entry)
        if first != second:
            raise AssertionError((source, first[0::2], second[0::2]))
        code, c, err = first
        if reason is not None:
            assert code == 1 and not c and reason in err, (source, reason, code, err)
            if detail:
                raw = env.copy()
                raw.pop('VOILES_PUBLIC_CLI')
                for binary in (seed, compiler):
                    result = subprocess.run([binary, 'emit-c', entry], env=raw, capture_output=True,
                                            encoding='utf-8', timeout=45)
                    assert result.returncode == 1 and not result.stdout and detail in result.stderr, result
        else:
            assert code == 0 and c and not err, (source, code, err)
        return c

    def execute(source, tracked=True, overflow=False):
        code = compare(source)
        c = root / 'app.c'
        exe = root / 'app'
        c.write_text(PREFIX + code + TRAILER if tracked else code, encoding='utf-8')
        subprocess.run(['cc', '-std=c11', '-O1', '-DVOILES_RUN', '-I', compiler.parent,
                        c, '-o', exe], check=True, timeout=30)
        result = run(exe)
        if overflow:
            assert result[:2] == (1, '') and result[2].startswith(
                f'{root / "receiver.voil"}:2:') and '運算失敗' in result[2], result
        else:
            assert result == (0, '42\n', ''), (source, result)
        return code

    for tracked in (False, True):
        write('dep', BOX if tracked else BOX.replace('var label:str="甲"\n', ''))
        for overflow in (False, True):
            write('receiver', RECEIVER if not overflow else RECEIVER.replace('a.n', 'a.n+9223372036854775807'))
            for prefix, call in [('import receiver\n', 'receiver.take'), ('import take from receiver as get\n', 'get')]:
                execute(OWNER + prefix + BODY.replace('receiver.take', call), tracked, overflow)

    write('receiver', RECEIVER)
    execute('import receiver\n' + OWNER + BODY)
    execute('import receiver\nimport dep\n' + BODY.replace('B', 'dep.Box'))
    write('other', BOX.replace('42', '3'))
    compare(ENTRY.replace('from dep', 'from other'),
            'main.voil:5:1: 靜態錯誤: 需要已驗證的 int 返回值', detail='實參型別不符')
    compare(ENTRY.replace('import receiver', 'import receiver\nimport other').replace('B()', 'other.Box()'),
            '靜態錯誤: 結構型別、具名欄位或建構值無效')
    execute(OWNER + 'import other\nimport receiver\n' + BODY)
    compare(ENTRY.replace('receiver.take', 'take'), '不可直接呼叫')
    compare(ENTRY.replace('import receiver', 'import receiver\nimport other').replace('receiver.take', 'other.take'),
            'main.voil:6:1: 靜態錯誤: 需要已驗證的 int 返回值', detail='需要模組整數函式')
    compare(ENTRY.replace('from dep', 'from receiver'), 'main.voil:1:1: 靜態錯誤: 找不到可匯入的公開宣告', detail='未知模組成員')
    compare(ENTRY.replace('move())', 'move()) + a.n'), 'main.voil:5:1: 靜態錯誤: 需要已驗證的 int 返回值')
    write('dep', BOX.replace('var n:', 'var _n:'))
    write('receiver', RECEIVER.replace('a.n', 'a._n'))
    compare(ENTRY, 'receiver.voil:2:19: 靜態錯誤: 需要已驗證的 int 返回值')
    write('dep', BOX.replace('Box', '_Box'))
    compare(ENTRY.replace('import Box', 'import _Box'), 'main.voil:1:1: 靜態錯誤: 找不到可匯入的公開宣告', detail='無效或重複')
    write('dep', 'struct Box{var n:int=42\nfn _read()->int{return self.n}}')
    compare(OWNER + 'fn main()->int{var a:B=B()\nreturn a._read()}', '私有結構方法')
    write('other', 'fn Box()->int{return 3}')
    compare(OWNER + 'import other\nfn main()->int{return B()}', '匯入名稱不是函式')
    compare(OWNER + 'struct B{var n:int}\nfn main()->int{return 0}', 'main.voil:1:1: 靜態錯誤: 匯入名稱已宣告', detail='重複結構')
    # 同名預掃描不應讓未匯入的函式變成可直接呼叫，也不能漏掉重複宣告。
    write('other', 'fn identity(n:int)->int{return n}')
    local = '\nfn identity(value:int)->int{return value}'
    prefix = 'import other\nfn main()->int{'
    compare(prefix + 'var n:int\nn=identity(n)\nreturn n}' + local,
            'main.voil:2:16: 靜態錯誤: 此執行路徑需要初值', detail='重複函式')
    compare(prefix + 'return identity(42)}' + local, '不可直接呼叫未匯入的模組函式')
    compare(prefix + 'return 42}' + local, '重複函式')
    compare(prefix + 'return identity(42)}', '不可直接呼叫未匯入的模組函式')
    compare(prefix + 'return other.identity(42)}')

    write('receiver', 'fn wrong()->int{return later()}')
    write('other', 'fn later()->int{return 42}')
    compare('import receiver\nimport other\nfn main()->int{return 0}', '模組內有未知呼叫')
    write('receiver', 'import absent\n')
    compare('import receiver\n' + BODY, f'{root / "receiver.voil"}:1:1: 匯入失敗：{root / "absent.voil"}')
    write('left', 'import right\n')
    write('right', '# 循環\r\nimport left\n')
    cycle = ' → '.join(str(root / (name + '.voil')) for name in ('left', 'right', 'left'))
    compare('import left\n' + BODY, f'{root / "right.voil"}:2:1: 循環匯入：{cycle}')
    compare('import main\n' + BODY, f'循環匯入：{entry} → {entry}')

    # 兩條路徑到達 dep。每份宣告只產生一次，初始化次序為 dep、left、right。
    write('dep', 'share msg:str="*"\n')
    write('left', 'import msg from dep as x\nshare first:str="a"\nfn lhs()->int{return x[0][0]}')
    write('right', 'import dep\nshare last:str="b"\nfn rhs()->int{return dep.msg[0][0]}')
    code = execute('import left\nimport right\nfn main()->int{return left.lhs()+right.rhs()-42}')
    assert [line for line in code.splitlines() if line.startswith('init_')] == [
        'init_0();', 'init_1();', 'init_2();']
    # 超過匯入圖的事件分段，並反覆擴容。禁止以 C 函式遞迴取代來源堆疊。
    for i in range(1025):
        write(f'm{i}', f'import m{i+1}\n' if i < 1024 else 'struct End{var n:int=42}\n')
    compare('import m0\nfn main()->int{return 42}')
    write('m1024', 'import m1022\n')
    compare('import m0\nfn main()->int{return 42}', '循環匯入：' + str(root / 'm1022.voil'))


if __name__ == '__main__':
    with TemporaryDirectory() as directory:
        verify(*(Path(arg).resolve(strict=True) for arg in sys.argv[1:]), Path(directory))
