"""初代種子和重建編譯器須接受相同來源，產生相同 C 與診斷。"""
from pathlib import Path
import subprocess
import sys
import tempfile

schema = """struct Cell{
var n:int
var extra:int = 2
const fixed:int = 3
fn read()->int{ return self.n + self.extra }
fn add(k:int)->int{ self.n = self.n + k
return self.n }
}
"""
rows = 'var rows:list[Cell]=[]\nrows.append(Cell(n=40))\n'
item = rows + 'with rows[0] as v { '
data = 'var a:list[int]=[42]\n'
cases = [
    (item + 'return v.read() }', True),
    (item + 'return v.add(2) }', False),
    (item + 'var b:Cell=v.move()\nreturn b.n }', False),
    (item + 'rows.append(Cell(n=1))\nreturn v.n }', False),
    (item + 'var b:list[Cell]=rows.move()\nreturn v.n }', False),
    ('var rows:list[Cell]=[]\nrows.append(Cell())\nreturn 42', False),
    ('var v:Cell=Cell()\nv.n=40\nreturn v.read()', True),
    ('const v:Cell=Cell()\nreturn 42', False),
    ('var v:Cell=Cell()\nv.extra=1\nreturn 42', False),
    ('var v:Cell=Cell(n=40)\nv.fixed=2\nreturn 42', False),
    ('const v:Cell=Cell(n=40)\nreturn v.read()', True),
    ('var v:Cell=Cell(n=40)\nreturn v.add(2)', True),
    ('var v:Cell=Cell(n=40)\nvar b:Cell=v.move()\nreturn v.read()', False),
    (data + 'if(false){var b:list[int]=a.move()\nreturn 0}\nreturn len(a)+41', True),
    (data + 'if(false){var b:list[int]=a.move()}\nreturn len(a)', False),
    (data + 'if(false){var a:list[int]=[1]\nvar b:list[int]=a.move()}\nreturn len(a)+41', True),
    (data + 'with a[0] as x {a.append(1)}\nreturn 42', False),
    ('var a:list[bool]=[true]\nwith a[0] as b {if(b){return 42}else{return 0}}', True),
    ('var a:list[list[int]]=[[42]]\nwith a[0] as row {with row[0] as x {return x}}', True),
    ('var a:list[Optional[int]]=[42]\nwith a[0] as x {if(x!=none){return x}}\nreturn 0', True),
    ('var a:list[Optional[int]]=[42]\nwith a[0] as x {var b:Optional[int]=x.move()}\nreturn 0', False),
]

def invoke(compiler, mode, path):
    result = subprocess.run([compiler, mode, path], capture_output=True, encoding='utf-8', timeout=20)
    return result.returncode, result.stdout, result.stderr

seed, compiler = sys.argv[1:]
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory) / 'main.voil'
    for body, valid in cases:
        path.write_text(schema + 'fn main()->int{\n' + body + '\n}\n', encoding='utf-8')
        mode = 'emit-c' if valid else 'check'
        first = invoke(seed, mode, path)
        rebuilt = invoke(compiler, mode, path)
        if first != rebuilt or first[0] != int(not valid) or bool(first[2]) == valid or bool(first[1]) != valid:
            raise AssertionError((body, first[0], first[2], rebuilt[0], rebuilt[2]))
        if valid:
            actual = invoke(compiler, 'run', path)
            if actual != (0, '42\n', ''):
                raise AssertionError((body, actual))
