"""對照兩代公開簽章解析、模組邊界與實際產物。"""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


MODULE = """fn make()->str{return "42"}
fn identity(text:str)->str{return text.move()}
fn decode(text:str)->int{return text.to_int()}
fn choose(n:int,text:str)->str{return text.move()}
fn _hidden()->str{return "42"}
"""
QUALIFIED = "import math\n"
ALIAS = "import make from math as label\n"
BOX = "struct Box{ var value:int }"
POSITIVE = (
    QUALIFIED + 'fn main()->int{return math.decode(math.identity(math.make()))}',
    QUALIFIED + 'fn main()->int{var t:str="0"\nt=math.choose(text="42",n=(1+2)*3)\nreturn t.to_int()}',
    ALIAS + 'fn main()->int{const t:str=label()\nreturn t.to_int()}',
    'fn main()->int{const t:str=wrap(make())\nreturn len(t)+40}\n'
    'fn make()->str{return "水母"}\nfn wrap(t:str)->str{return t.move()}',
    'fn main()->int{return local(0)}\nfn local(n:int)->int{if(true){var n:int=42\nreturn n}\nreturn n}',
    BOX + '\r\nfn main()->int{return 42}',
)
NEGATIVE = (
    'fn main()->int{return local(42)}\nfn local(n:int)->int{var n:int=1\nreturn n}',
    'fn main()->int{return make()}\nfn make()->str{return "42"}',
    'import make from math\nfn main()->int{return 42}',
    'fn main()->int{const s:str=choose(identity("42"))\nreturn 0}\n'
    'fn choose(n:int)->str{return "42"}\nfn identity(t:str)->str{return t.move()}',
    'fn main()->int{var s:str=make(number())\nreturn 0}\n'
    'fn make(n:int)->str{return "42"}\nfn number()->str{return "42"}',
    'fn main()->int{return decode(make())}\nfn decode(t:int)->int{return t}\nfn make()->str{return "42"}',
    BOX + ' fn main()->int{return 0}',
    'fn main()->int{match(true){case true{return 1} case false{return 0} case _{return 2}}}',
    QUALIFIED + 'fn main()->int{const s:str=math._hidden()\nreturn 42}',
    QUALIFIED + 'fn main()->int{const s:str=math.local()\nreturn 42}\nfn local()->str{return "42"}',
    ALIAS + 'fn main()->int{return label()}',
)


def verify(first, rebuilt, root):
    env = dict(os.environ, VOILES_PUBLIC_CLI="1")
    entry, c, app = root / "main.voil", root / "app.c", root / "app"
    (root / "math.voil").write_text(MODULE, encoding="utf-8")

    def run(*args):
        p = subprocess.run(args, env=env, capture_output=True, encoding="utf-8", timeout=30)
        return p.returncode, p.stdout, p.stderr

    for source in POSITIVE + NEGATIVE:
        entry.write_text(source, encoding="utf-8")
        a, b = (run(binary, "emit-c", entry) for binary in (first, rebuilt))
        assert a == b, (source, a[::2], b[::2])
        if source in NEGATIVE:
            assert a[:2] == (1, "") and a[2], (source, a[::2])
            continue
        assert a[0] == 0 and a[1] and not a[2], (source, a[::2])
        c.write_text(a[1], encoding="utf-8")
        subprocess.run(["cc", "-std=c11", "-O0", "-DVOILES_RUN", "-I", rebuilt.parent,
                        c, "-o", app], check=True, timeout=30)
        result = run(app)
        assert result == (0, "42\n", ""), (source, result)


if __name__ == "__main__":
    with TemporaryDirectory() as directory:
        verify(Path(sys.argv[1]), Path(sys.argv[2]), Path(directory))
