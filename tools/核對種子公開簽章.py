"""對照兩代公開簽章解析、模組邊界與實際產物。"""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


MODULE = """fn make()->str{return "42"}
fn number()->int{return 40}
fn combine(n:int,text:str)->int{return n+text.to_int()}
fn identity(text:str)->str{return text.move()}
fn decode(text:str)->int{return text.to_int()}
fn choose(n:int,text:str)->str{return text.move()}
fn _hidden()->str{return "42"}
"""
QUALIFIED = "import math\n"
ALIAS = "import make from math as label\n"
BOX = "struct Box{ var value:int }"
OWNER = 'fn main()->int{var owner:str="21"\n'
READ = ' first:str=owner.borrow()\nvar before:int=first.to_int()\n'
SECOND = ' second:str=owner.borrow()\n'
CONSUME = '\nfn use(n:int,t:str)->int{var v:str=t.move()\nreturn n+v.to_int()}'
LOAN = 'const view:str=owner.borrow()\n'
PREDICATE = '\nfn main()->int{if(probe()){return 42}else{return 0}}'
CHOICE = 'fn choose(flag:int)->str{var text:str="42"\n'
ANSWER = '\nreturn text.move()}\nfn main()->int{var result:str=choose(1)\nreturn result.to_int()}'
POSITIVE = (
    'fn probe()->bool{try{return (2+1)==1/0}except EvaluationError{return true}}' + PREDICATE,
    CHOICE + 'if(flag==1){return text.move()}else{text="0"}' + ANSWER,
    CHOICE + 'if(flag==0){text="0"}else{return text.move()}' + ANSWER,
    CHOICE + 'if(flag==0){return text.move()}else{text="42"}' + ANSWER,
    OWNER + LOAN + 'var n:int=view.to_int()\nreturn n+owner.to_int()}',
    OWNER + LOAN + 'const' + SECOND + 'return view.to_int()+second.to_int()}',
    'fn main()->int{if(false){return 1}\nreturn 42}',
    'fn main()->int{if(true){var n:int=1}else if(false){return 2}else{return 3}\nreturn 42}',
    QUALIFIED + 'fn main()->int{return add(math.number(),math.make())-40}\n'
    'fn add(n:int,t:str)->int{return n+t.to_int()}',
    QUALIFIED + 'fn main()->int{var t:str="21"\nreturn math.combine(n=t.to_int(),text=t.move(),)}',
    'fn main()->int{const t:str="甲"\nreturn twice(t,t)+40}\n'
    'fn twice(a:str,b:str)->int{return len(a)+len(b)}',
    'fn main()->int{const t:str="甲"\nconst v:str=label(n=7,t=t)\nreturn v.to_int()}\n'
    'fn label(t:str,n:int)->str{return "42"}',
    OWNER + 'return use(21,owner.move())}' + CONSUME,
    *(OWNER + a + READ + b + SECOND + 'return before+second.to_int()}'
      for a in ('var', 'const') for b in ('var', 'const')),
    QUALIFIED + 'fn main()->int{return math.decode(math.identity(math.make()))}',
    QUALIFIED + 'fn main()->int{var t:str="0"\nt=math.choose(text="42",n=(1+2)*3)\nreturn t.to_int()}',
    ALIAS + 'fn main()->int{const t:str=label()\nreturn t.to_int()}',
    'fn main()->int{const t:str=wrap(make())\nreturn len(t)+40}\n'
    'fn make()->str{return "水母"}\nfn wrap(t:str)->str{return t.move()}',
    'fn main()->int{return local(0)}\nfn local(n:int)->int{if(true){var n:int=42\nreturn n}\nreturn n}',
    BOX + '\r\nfn main()->int{return 42}',
)
NEGATIVE = (
    'fn probe()->bool{try{return 42}except EvaluationError{return true}}' + PREDICATE,
    CHOICE + 'if(flag==1){return 42}' + ANSWER,
    CHOICE + 'if(flag==1){var tmp:str=text.move()\nreturn text.move()}' + ANSWER,
    CHOICE + 'if(flag==1){var tmp:str=text.move()\nreturn tmp.move()}' + ANSWER,
    CHOICE + 'try{return text.move()}except EvaluationError{text="0"}' + ANSWER,
    *(OWNER + kind + ' view:str=owner.borrow()\nvar n:int=' + expr + '\nreturn view.to_int()}'
      for kind in ('var', 'const') for expr in ('owner.to_int()', 'len(owner)')),
    OWNER + LOAN + 'return view.to_int()+owner.to_int()}',
    OWNER + LOAN + 'return owner.to_int()+view.to_int()}',
    *('fn main()->int{' + branch + '\nreturn 3}' for branch in (
        'if(1==1){return 1}else{return 2}',
        'if(false){return 1}else if(true){return 2}else{return 3}',
        'if(true){if(1==1){return 1}else{return 2}\nreturn 3}else{return 4}',
        'match(true){case true{return 1} case false{return 2}}',
        'try{return 1/0}except EvaluationError{return 2}',
        'var xs:list[int]=[1]\nwith xs[0] as x{return x}',
        'while(true){if(true){break}else{continue}\nvar n:int=0}',
    )),
    OWNER + 'return use(21,owner)}' + CONSUME,
    OWNER + 'return use(21,owner.move(),,)}' + CONSUME,
    OWNER + 'return use(n="21",t=owner.move())}' + CONSUME,
    OWNER + 'return use(t=owner.move(),n=owner.to_int())}' + CONSUME,
    OWNER + 'var' + READ + 'const' + SECOND + 'return first.to_int()+second.to_int()}',
    OWNER + 'const' + READ + 'var' + SECOND + 'return first.to_int()+second.to_int()}',
    OWNER + 'var' + READ + 'var' + SECOND + 'return first.to_int()+second.to_int()}',
    OWNER + 'var' + READ + 'var x:str=first.borrow()\nreturn x.to_int()}',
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
