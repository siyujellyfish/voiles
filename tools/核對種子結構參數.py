"""核對單一結構形參的型別、顯式移交與正常或例外返回時的清理。"""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

# 僅計算這些程式的原生文字操作。透過替換計數函式核對配置與釋放，不修改正式執行期。
PREFIX = r"""
#include <stdlib.h>
static size_t created, live;
static void *tracked_resize(void *p, size_t n) {
    if (!p) { ++created; ++live; }
    return realloc(p,n);
}
static void tracked_free(void *p) {
    if (p) { if (!live) abort(); --live; }
    free(p);
}
#define realloc tracked_resize
#define free tracked_free
#define main program_main
"""
SUFFIX = r"""
#undef main
int main(int argc,char **argv) {
    int result=program_main(argc,argv);
    if (!created || live) return 70;
    return result;
}
"""
BOX = 'struct Box{\nvar n:int=42\nvar label:str="*"\nvar extra:str="甲"\n}\n'
TAKE = 'fn take(a:Box)->int{return a.label[0][0]}\n'
NEW = 'var a:Box=Box()\n'


def cases():
    def main(body):
        return 'fn main()->int{\n' + body + '\n}\n'

    def simple(body):
        return BOX + TAKE + main(NEW + body)

    yield simple('return take(a.move())'), True
    yield simple('var b:Box=a.move()\nreturn take(b.move())'), True
    yield BOX + TAKE + main('const a:Box=Box()\nreturn take(a.move())'), True
    yield simple('return take(a=a.move())'), True
    yield BOX + TAKE + 'fn relay(a:Box)->int{return take(a.move())}\n' + main(NEW + 'return relay(a.move())'), True
    yield BOX + 'fn read(a:Box)->int{if(a.n==42){return a.n}else{return 0}}\n' + main(NEW + 'return read(a.move())'), True
    yield BOX + 'fn flag(a:Box)->bool{return true}\n' + main(NEW + 'if(flag(a.move())){return 42}else{return 0}'), True
    yield BOX + 'fn text(a:Box)->str{return "*"}\n' + main(NEW + 'var b:str=text(a.move())\nreturn b[0][0]'), True
    for expression in ('a.n/0', 'a.label[4][0]', 'a.n+9223372036854775807'):
        header = BOX + 'fn bad(a:Box)->int{return ' + expression + '}\n'
        relay = 'fn relay()->int{\n' + NEW + 'return bad(a.move())}\n'
        yield header + relay + main('try{return relay()}except EvaluationError{return 42}'), True
    for body in ('return take(a)', 'return take()', 'return take(a.label[0][0])', 'return take(wrong=a.move())', 'return take(1)',
                 'var n:int=take(a.move())\nreturn a.n', 'var n:int=take(a.move())\nreturn take(a.move())'):
        yield simple(body), False
    yield BOX.replace('n:int=42', 'n:int') + TAKE + main(NEW + 'return take(a.move())'), False
    yield BOX + 'struct Other{var n:int=42}\n' + TAKE + main('var b:Other=Other()\nreturn take(b.move())'), False

    for prefix, name in (('import Box from lib as B\n', 'B'), ('import lib\n', 'lib.Box')):
        receiver = 'fn read(a:' + name + ')->int{return a.n}\n'
        transfer = main('var a:' + name + '=' + name + '()\nreturn read(a.move())')
        yield prefix + receiver + transfer, True
        yield prefix + 'fn read(a:Box)->int{return a.n}\n' + transfer, False
        yield prefix + receiver.replace('a.n', 'a._hidden') + transfer, False
    yield 'import lib\n' + main('var a:lib.Box=lib.Box()\nreturn lib.take(a.move())'), True
    yield 'import Box from lib as B\nimport take from lib as get\n' + main('var a:B=B()\nreturn get(a.move())'), True
    yield 'import lib\nfn read(a:lib._Private)->int{return a.n}\n' + main('return 0'), False


def check(seed, compiler, lexer, directory):
    path = directory / 'main.voil'
    tokens = path.with_suffix('.tokens')
    c = path.with_suffix('.c')
    exe = directory / 'native'
    library = BOX.replace('var n:', 'var _hidden:int=0\nvar n:') + 'struct _Private{var n:int}\n' + TAKE
    (directory / 'lib.voil').write_text(library, encoding='utf-8')
    env = os.environ.copy()

    def run(*args):
        result = subprocess.run(args, env=env, capture_output=True, encoding='utf-8', timeout=30)
        return result.returncode, result.stdout, result.stderr

    for public in (False, True):
        env.pop('VOILES_PUBLIC_CLI', None)
        if public:
            env['VOILES_PUBLIC_CLI'] = '1'
        for source, valid in cases():
            path.write_text(source, encoding='utf-8')
            first = run(seed, 'emit-c', path)
            code, output, err = first
            if (code != int(not valid) or bool(output) != valid or bool(err) == valid
                    or first != run(compiler, 'emit-c', path)):
                raise AssertionError((source, public, code, err))
            if not source.startswith('import '):
                with tokens.open('w', encoding='utf-8') as stream:
                    subprocess.run([lexer, path, '--compact'], env=env, stdout=stream, check=True, timeout=20)
                for binary in (seed, compiler):
                    if run(binary, 'emit-c', path, '--tokens', tokens) != first:
                        raise AssertionError((source, public, '精簡記號'))
            if valid:
                c.write_text(PREFIX + output + SUFFIX, encoding='utf-8')
                subprocess.run(['cc', '-std=c11', '-O1', '-DVOILES_RUN', '-I', compiler.parent,
                                c, '-o', exe], check=True, timeout=30)
                actual = run(exe)
                if actual != (0, '42\n', ''):
                    raise AssertionError((source, public, actual))


if __name__ == '__main__':
    with TemporaryDirectory() as tmp:
        check(*(Path(arg).resolve(strict=True) for arg in sys.argv[1:]), Path(tmp))
