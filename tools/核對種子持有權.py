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
    (data + 'with a[0] as x {return x}', True),
    (data + 'with a[0] as a {return a}', False),
    (data + 'with a[0] as x {with a[0] as x {return x}}', False),
    (data + 'with a[0] as x {var n:int=x}\na.append(1)\nreturn len(a)+40', True),
    (data + 'with a[0] as x {var n:int=x}\nreturn x', False),
    ('var d:dict{str,int}={"a":42}\nwith d["a"] as x {return x}', True),
    ('var d:dict{int,int}={2:42}\nwith d[1+1] as x {return x}', True),
    ('var d:dict{bool,int}={true:42}\nwith d[true] as x {return x}', True),
    ('var d:dict{str,bool}={"a":true}\nwith d["a"] as x {if(x){return 42}else{return 0}}', True),
    ('var d:dict{str,list[int]}={"a":[42]}\nwith d["a"] as row {with row[0] as x {return x}}', True),
    ('var v:Optional[int]=none\nv=42\nif(v!=none){return v}\nreturn 0', True),
    ('var v:Optional[int]=40+2\nvar x:Optional[int]=v\nif(x!=none){return x}\nreturn 0', True),
    ('var v:Optional[int]=42\nvar x:Optional[int]=v.move()\nif(v!=none){return v}\nreturn 0', False),
    ('var v:Optional[str]="abc"\nreturn 42', True),
    ('var v:Optional[float]=4.2\nreturn 42', True),
    ('var v:Optional[bool]=true\nreturn 42', True),
    ('var b:bool=false\nvar v:Optional[int,bool]=b\nreturn 42', True),
    ('var v:Optional[bool]=42\nreturn 0', False),
    ('var v:Optional[str]=42\nreturn 0', False),
    ('var v:Optional[int]=42\nvar xs:list[Optional[int]]=[v.move()]\nreturn 0', False),
]


# 初始化提交須精確移除第一個相符的待初始化項目，不影響其餘宣告。
for body, valid in [
    ('var a:int\nvar b:int\nvar c:int\nb=20\nc=2\na=20\nreturn a+b+c', True),
    ('var a:int\nvar b:int\nvar c:int\nb=20\nc=2\nreturn a+b+c', False),
    ('var a:int\nvar b:int\nif(true){a=40\nb=2}else{b=2\na=40}\nreturn a+b', True),
    ('var a:int\nvar b:int\nif(true){a=40\nb=2}else{b=2}\nreturn a+b', False),
]:
    cases.append((body, valid))

pending = "".join(f"var p{i}:int\n" for i in range(65))
assignments = "".join(f"p{i}=42\n" for i in reversed(range(65)))
cases.extend([
    (pending + assignments + "return p0", True),
    (pending + assignments.removesuffix("p0=42\n") + "return p0", False),
])


# 複製作用域入口義務與合流時，已退出路徑不應污染續行路徑。
for body, valid in [
    ('var a:int\nif(false){return 0}else{a=42}\nreturn a', True),
    ('var a:int\nif(true){a=42}else{return 0}\nreturn a', True),
    ('var a:int\nif(false){return 0}\nreturn a', False),
    ('var a:int\nif(false){a=1}else{if(false){return 0}else{a=42}}\nreturn a', True),
    ('var a:int\nif(true){a=42}\nreturn a', False),
    ('var a:int\nif(true){var b:int\nb=42\na=b}else{a=0}\nreturn a', True),
]:
    cases.append((body, valid))

# 同時保留大量入口義務；分支以相反順序完成，合流不遺漏任何宣告。
wide_pending = "".join(f"var q{i}:int\n" for i in range(129))
wide_left = "".join(f"q{i}=42\n" for i in range(129))
wide_right = "".join(f"q{i}=42\n" for i in reversed(range(129)))
cases.extend([
    (wide_pending + "if(false){\n" + wide_left + "}else{\n" + wide_right + "}\nreturn q0", True),
    (wide_pending + "if(false){\n" + wide_left + "}else{\n" + wide_right.removesuffix("q0=42\n") + "}\nreturn q0", False),
])


# 欄位與區域初始化共用事件提交，但義務仍各自獨立。
triple = "struct Triple{var left:int\nvar middle:int\nvar right:int}\n"
for body, valid in [
    ('var v:Triple=Triple()\nv.middle=20\nv.right=2\nv.left=20\nreturn v.left+v.middle+v.right', True),
    ('var v:Triple=Triple()\nv.middle=20\nv.right=2\nreturn v.right', False),
    ('var v:Triple=Triple()\nv.middle=20\nv.middle=2\nreturn 42', False),
    ('var v:Triple=Triple()\nif(true){v.left=42}\nreturn 42', False),
    ('var left:int\nvar v:Triple=Triple()\nv.left=20\nv.middle=20\nv.right=2\nleft=20\nreturn left+v.middle+v.right', True),
    ('var left:int\nvar v:Triple=Triple()\nv.left=20\nv.middle=20\nv.right=2\nreturn left', False),
]:
    cases.append((body, valid, triple))

# 同一型別同時經過函式簽章預掃描與區域宣告。
for element in ('int', 'bool', 'list[int]', 'Optional[int]', 'Optional[int,bool]',
                'Optional[str]', 'Optional[int,str]', 'Optional[bool,str]',
                'Optional[int,bool,str]', 'Optional[bool]', 'Optional[float]'):
    for key in ('', 'str', 'int', 'bool'):
        if key in ('int', 'bool') and element not in ('int', 'bool'):
            continue
        kind = f'dict{{{key},{element}}}' if key else f'list[{element}]'
        empty = '{}' if key else '[]'
        cases.append((f'var xs:{kind}={empty}\nreturn count(xs.move())', True,
                      f'fn count(xs:{kind})->int{{return len(xs)+42}}\n'))

# 反向查詢必須還原正確的候選集合，不能只靠空容器測試。
for mask in ('int', 'int,bool', 'str', 'int,str', 'bool,str', 'int,bool,str', 'bool', 'float'):
    for kind, literal in [('int', '42'), ('bool', 'true'), ('str', '"*"'), ('float', '4.2')]:
        valid = kind in mask.split(',')
        cases.append((f'var xs:list[Optional[{mask}]]=[{literal}]\nreturn len(xs)+41', valid))
        cases.append((f'var xs:dict{{str,Optional[{mask}]}}={{"k":{literal}}}\nreturn len(xs)+41', valid))

for kind, empty in [('list[list[bool]]', '[]'), ('dict{int,list[int]}', '{}'),
                    ('dict{bool,Optional[int]}', '{}'), ('list[list[Optional[int]]]', '[]'),
                    ('list[Optional[int,int]]', '[]'), ('list[Optional[int,float]]', '[]')]:
    cases.append((f'var xs:{kind}={empty}\nreturn 42', False))


cases.extend([
    ('var a:list[int]=[1,2,3]\na.append(40+2)\nreturn a.pop()', True),
    ('var a:list[bool]=[false,true]\na.append(true)\nwith a[2] as v {if(v){return 42}else{return 0}}', True),
    ('var a:list[Optional[int]]=[none,1]\na.append(42)\nwith a[2] as x {if(x!=none){return x}}\nreturn 0', True),
    ('var a:list[list[int]]=[[],[0,42]]\nwith a[1] as row {with row[1] as x {return x}}', True),
    ('var d:dict{str,list[int]}={"a":[],"b":[1,42]}\nwith d["b"] as row {with row[1] as x {return x}}', True),
    ('var a:list[int]=[42]\nvar b:list[int]=a.move()\nreturn b.pop()', True),
    ('var a:list[int]=make()\nreturn a.pop()', True,
     'fn make()->list[int]{var x:list[int]=[42]\nreturn x.move()}\n'),
    ('var a:list[int]=[1,]\nreturn 0', False),
    ('var a:list[int]=[1 2]\nreturn 0', False),
    ('var a:list[list[int]]=[[1,]]\nreturn 0', False),
    ('var a:list[list[int]]=[]\na.append([1])\nreturn 0', False),
    ('var a:list[int]=[]\na.set(1,2)\nreturn 0', False),
    ('var d:dict{str,int}={}\nd.append(1)\nreturn 0', False),
    ('var d:dict{str,int}={"x",1}\nreturn 0', False),
    ('var d:dict{str,int}={}\nd.set("x":1)\nreturn 0', False),
    ('var a:list[Cell]=[Cell(n=42)]\nreturn 0', False),
])
for key, expr in [('str', '"x"'), ('int', '1+1'), ('bool', 'true')]:
    for element, first, second, result in [
        ('int', '0', '42', 'return x'),
        ('bool', 'false', 'true', 'if(x){return 42}else{return 0}'),
    ]:
        cases.append((f'var d:dict{{{key},{element}}}={{{expr}:{first}}}\n'
                      f'd.set({expr},{second})\nwith d[{expr}] as x {{{result}}}', True))


# 同一欄位型別分別走預設值、具名引數及宣告後寫入。
for kind, literal in [('int', '42'), ('bool', 'true'), ('float', '4.2'), ('str', '"*"')]:
    read = {'int': 'return b.x', 'str': 'return b.x[0][0]',
            'bool': 'if(b.x){return 42}else{return 0}',
            'float': 'if(b.x!=4.2){return 0}else{return 42}'}[kind]
    default = f'struct Box{{var x:{kind}={literal}}}\n'
    required = f'struct Box{{var x:{kind}}}\n'
    cases.extend([
        (f'var b:Box=Box()\n{read}', True, default),
        (f'var b:Box=Box(x={literal},)\n{read}', True, required),
        (f'var b:Box=Box()\nb.x={literal}\n{read}', True, required),
        (f'var b:Box=Box(x={literal},x={literal})\nreturn 0', False, required),
        ('return 0', False, f'struct Box{{const x:{kind}}}\n'),
        ('return 0', False, f'struct Box{{var x:{kind}\nvar x:int}}\n'),
    ])

cases.extend([
    ('return 0', False, 'struct Cell{}\n'),
    ('return 0', False, 'struct Bad{var n:Unknown}\n'),
    ('var v:Cell=Cell(n=1,n)\nreturn 0', False),
    ('var xs:list[Cell]=[]\nxs.append(Cell(n=1,n))\nreturn 0', False),
    ('var v:Cell=Cell()\nif(true){v.n=40}\nreturn 0', False),
    ('var v:Cell=Cell(extra=2,n=40,)\nreturn v.read()', True),
    ('var xs:list[Cell]=[]\nxs.append(Cell(extra=2,n=40,))\nwith xs[0] as v{return v.read()}', True),
    ('var v:Pair=Pair()\nv.b=2\nv.a=40\nreturn v.a+v.b', True,
     'struct Pair{var a:int\nvar b:int}\n'),
])


# 結構值的複製、移交、工廠回傳及清單元素。
owned = 'struct Owned{var s:str="*"}\n'
make_cell = 'fn make()->Cell{var v:Cell=Cell(n=40)\nreturn v.move()}\n'
make_owned = owned + 'fn make()->Owned{var v:Owned=Owned()\nreturn v.move()}\n'
mixed = 'struct Mixed{var n:int\nvar flag:bool\nvar d:float=4.2}\n'
mixed_rows = 'var xs:list[Mixed]=[]\nxs.append(Mixed(flag=true,n=42))\n'
cases.extend([
    ('var a:Cell=Cell(n=40)\nvar b:Cell=a\nb.n=1\nreturn a.read()', True),
    ('const a:Cell=Cell(n=40)\nconst b:Cell=a\nreturn b.read()', True),
    ('var a:Cell=Cell(n=40)\nvar b:Cell=a.move()\nreturn b.read()', True),
    ('var a:Cell=Cell(n=40)\nvar b:Cell=a.move()\nvar c:Cell=a\nreturn 0', False),
    ('var a:Cell=Cell()\nvar b:Cell=a\nreturn 0', False),
    ('var a:Cell=Cell()\nvar b:Cell=a.move()\nreturn 0', False),
    ('var a:Cell=Cell(n=40)\nvar b:Cell=a.move(1)\nreturn 0', False),
    ('var a:Cell=Cell(n=40)\nvar b:Cell=a.other()\nreturn 0', False),
    ('var a:Cell=Cell(n=40)\nvar a:Cell=Cell(n=42)\nreturn 0', False),
    ('var Cell:int=0\nvar a:Cell=Cell(n=42)\nreturn 0', False),
    ('var a:Owned=Owned()\nvar b:Owned=a\nreturn 0', False, owned),
    ('var a:Owned=Owned()\nvar b:Owned=a.move()\nreturn b.s[0][0]', True, owned),
    ('var a:Owned=Owned()\nvar b:Cell=a.move()\nreturn 0', False, owned),
    ('var a:Cell=make()\nreturn a.read()', True, make_cell),
    ('var a:Cell=make(1)\nreturn 0', False, make_cell),
    ('var a:Owned=make()\nreturn a.s[0][0]', True, make_owned),
    (mixed_rows + 'with xs[0] as v {if(v.flag){return v.n}else{return 0}}', True, mixed),
    (mixed_rows + 'with xs[0] as v {if(v.d!=4.2){return 0}else{return v.n}}', True, mixed),
    ('var xs:list[Mixed]=[]\nxs.append(Cell(n=1))\nreturn 0', False, mixed),
    ('var xs:list[Mixed]=[]\nxs.append(Mixed(flag=true))\nreturn 0', False, mixed),
])


# 同一接收者可用參數型別區分方法，回傳型別不參與查找。
overloads = """struct Gauge{
var n:int=40
var flag:bool=true
fn read()->int{return self.n + 2}
fn read(k:int)->int{return self.n + k}
fn read(k:bool)->bool{return k}
fn ready()->bool{return self.flag}
fn set(k:bool)->bool{self.flag=k
return self.flag}
}
"""
gauge = 'var g:Gauge=Gauge()\n'
for body, valid in [
    ('return g.read()', True),
    ('return g.read(2)', True),
    ('var k:int=2\nreturn g.read(k)', True),
    ('if(g.read(true)){return 42}else{return 0}', True),
    ('var b:bool=false\nif(g.read(b)){return 0}else{return 42}', True),
    ('if(g.ready()){return g.read()}else{return 0}', True),
    ('if(g.set(false)){return 0}else{return 42}', True),
    ('if(g.flag){return g.n+2}else{return 0}', True),
    ('var h:Gauge=g.move()\nreturn h.read()', True),
    ('var h:Gauge=g.move()\nreturn g.read()', False),
    ('return g.read(true)', False),
    ('return g.ready()', False),
    ('return g.unknown()', False),
    ('return g.read(1,2)', False),
    ('return g.read(1+1)', False),
    ('return g.read(2', False),
    ('return g.set()', False),
    ('return g.flag', False),
]:
    cases.append((gauge + body, valid, overloads))

cases.extend([
    ('var g:Gauge=Gauge()\nvar c:Cell=Cell(n=40)\nreturn g.read()+c.read()-42', True, overloads),
    ('const g:Gauge=Gauge()\nreturn g.read(2)', True, overloads),
    ('const g:Gauge=Gauge()\nif(g.set(true)){return 42}else{return 0}', False, overloads),
])
for methods in [
    'fn f()->int{return 1}\nfn f()->bool{return true}',
    'fn f(x:int)->int{return x}\nfn f(y:int)->int{return y}',
    'fn f(x:str)->int{return 1}',
    'fn f(x:float)->int{return 1}',
    'fn f(x:int,y:int)->int{return x}',
    'fn f()->str{return 1}',
    'fn f(x:int)->bool{return x}',
    'fn f()->bool{return self.n}',
    'fn f()->int{self.n=2\nreturn self.n}',
]:
    cases.append(('return 0', False, 'struct Bad{const n:int=1\n' + methods + '}\n'))


# 字素、位元組、插值、替換回傳值及借用衝突。
owner = 'var s:str="甲é*"\n'
cases.extend([
    (owner + 'return s[2][0]', True),
    (owner + 'return s[-1][-1]', True),
    (owner + 'var i:int=2\nvar j:int=0\nreturn s[i][j]', True),
    (owner + 'const b:str=s[2]\nreturn b[0][0]', True),
    (owner + 'const b:str=s[1]="*"\ns="別"\nreturn b[0][0]', True),
    (owner + 'var a:str="a"\nconst b:str=s[0]=a[0]="*"\nreturn b[0][0]', True),
    (owner + 'const b:str=s.move()\nreturn b[2][0]', True),
    (owner + 'const b:str=s.move()\nreturn s[2][0]', False),
    (owner + 'var b:str=s.borrow()\nb[0]="*"\nreturn s[0][0]', True),
    (owner + 'const a:str=s.borrow()\nconst b:str=s.borrow()\nreturn b[2][0]', True),
    (owner + 'const a:str=s.borrow()\nvar b:str=s.borrow()\nreturn a[2][0]', False),
    (owner + 'var a:str=s.borrow()\nconst b:str=s.borrow()\nreturn a[2][0]', False),
    (owner + 'const a:str=s.borrow()\nvar b:str=a.move()\nreturn 0', False),
    (owner + 'const a:str=s.borrow()\ns[0]="*"\nreturn a[2][0]', False),
    ('const a:str="a"\nvar b:str=a.borrow()\nreturn 0', False),
    ('const a:str="a"\nvar b:str=a[0]="*"\nreturn 0', False),
    ('const s:str=f"{{*}}"\nreturn s[1][0]', True),
    ('const s:str=t"{{*}}"\nreturn s[1][0]', True),
    ('var s:str=t"*"\nreturn 0', False),
    ('const s:str=f"}"\nreturn 0', False),
    ('const s:str=f"{missing}"\nreturn 0', False),
    ('const s:str="\\q"\nreturn 0', False),
    ('const s:str="a\nb"\nreturn 0', False),
    ('const s:str="\\n\\r\\t\\0\\\\\\"*"\nreturn s[-1][0]', True),
])
for bad in ['var x:str="0"', 'var x:float=1.0', 'var x:Optional[int]=1',
            'var x:list[int]=[]', 'var x:Cell=Cell(n=1)']:
    cases.append((owner + bad + '\nreturn s[x][0]', False))


# 外層宣告即使槽位相同也不能繼承其他區塊的持有狀態。
moved_text = 'var s:str="x"\nconst old:str=s.move()\n'
for arm, valid in [
    ('s="*"', True),
    ('s=s[0]', False),
    ('if(false){s="*"}', False),
    ('if(true){s="*"}else{s="x"}', True),
    ('if(false){s="*"}else{return s[0][0]}', False),
    ('if(true){s="*"}else{return 0}', True),
    ('if(false){return 0}else{s="*"}', True),
    ('if(false){s="x"}else if(true){s="*"}else{s="y"}', True),
    ('if(false){s="x"}else if(true){s="*"}', False),
    ('if(true){if(false){s="x"}else{s="*"}}else{return 0}', True),
    ('if(true){if(false){s="*"}}else{s="x"}', False),
    ('while(false){s="*"}', False),
]:
    cases.append((moved_text + arm + '\nreturn s[0][0]', valid))

view = 'var s:str="*"\nconst a:str=s.borrow()\n'
for body, valid in [
    ('if(false){s[0]="x"\nreturn 0}\nreturn a[0][0]', True),
    ('if(false){s[0]="x"}else{return a[0][0]}\nreturn 42', True),
    ('if(true){return a[0][0]}else{s[0]="x"}\nreturn 42', True),
    ('if(false){s="x"}else if(true){return a[0][0]}\nreturn 0', True),
    ('if(false){s[0]="x"}\nreturn a[0][0]', False),
    ('if(true){return 42}else{s="x"}\nreturn a[0][0]', False),
    ('if(false){s="x"}else{var b:str=s.borrow()}\nreturn 42', False),
    ('if(true){s="x"}else{s="y"}\nreturn a[0][0]', False),
    ('if(false){s="x"\nreturn 0}\nvar b:str=s.borrow()\nreturn 42', False),
    ('if(false){s="x"\nreturn 0}\nconst b:str=s.borrow()\nreturn b[0][0]', True),
    ('while(true){if(true){s="x"\nbreak}else{break}}\nreturn a[0][0]', False),
]:
    cases.append((view + body, valid))
cases.extend([
    ('var s:str="*"\nif(true){var a:str=s.borrow()\na[0]="*"}\nconst a:str=s.borrow()\nreturn a[0][0]', True),
    ('var x:list[int]=[42]\nif(true){var x:dict{str,bool}={"v":true}}\nreturn x.pop()', True),
    ('if(true){var v:float=1.0}\nvar v:int=42\nreturn v', True),
    ('if(true){var v:str="*"}\nvar v:Cell=Cell(n=40)\nreturn v.read()', True),
])

# f／t 只有緊鄰雙引號才是格式化／模板前綴。
for prefix in ('f', 't'):
    owner_name = f'var {prefix}:str="*"\n'
    cases.extend([
        (owner_name + f'const a:str={prefix}.borrow()\nreturn a[0][0]', True),
        (owner_name + f'const a:str={prefix}.move()\nreturn a[0][0]', True),
        (owner_name + f'const a:str={prefix}[0]\nreturn a[0][0]', True),
        (owner_name + f'const a:str={prefix}.move()\nreturn {prefix}[0][0]', False),
    ])

# 分支失效掃描依宣告身分與來源順序，互不相關的持有者不應互相污染。
two_views = 'var left_owner:str="*"\nvar right_owner:str="*"\nconst a:str=left_owner.borrow()\nconst b:str=right_owner.borrow()\n'
for body, valid in [
    ('if(false){left_owner="x"}\nreturn b[0][0]', True),
    ('if(false){right_owner="x"}\nreturn a[0][0]', True),
    ('if(false){left_owner="x"}\nreturn a[0][0]', False),
    ('if(false){right_owner="x"}\nreturn b[0][0]', False),
    ('if(false){left_owner="x"}else{right_owner="x"}\nreturn a[0][0]', False),
    ('if(false){left_owner="x"}else{right_owner="x"}\nreturn b[0][0]', False),
    ('if(false){left_owner="x"\nright_owner="x"\nreturn 0}\nreturn a[0][0]+b[0][0]-42', True),
    ('if(false){if(true){left_owner="x"}else{left_owner="y"}}\nreturn b[0][0]', True),
    ('if(false){if(true){left_owner="x"}else{left_owner="y"}}\nreturn a[0][0]', False),
]:
    cases.append((two_views + body, valid))

# 移交後先求值再恢復目標，借用別名只在 with 區塊內有效。
for kind, value, read in [
    ('int', '42', 'return x'),
    ('str', '"*"', 'return x[0][0]'),
    ('bool', 'true', 'return 42'),
    ('float', '4.2', 'return 42'),
]:
    prefix = f'var x:Optional[{kind}]={value}\nvar old:Optional[{kind}]=x.move()\n'
    cases.extend([
        (prefix + f'x={value}\nif(x!=none){{{read}}}\nreturn 0', True),
        (prefix + 'x=none\nif(x!=none){return 0}\nreturn 42', True),
        (prefix + 'x=x\nreturn 0', False),
        (prefix + 'if(x!=none){return 0}\nreturn 42', False),
        (prefix + f'var again:Optional[{kind}]=x.move()\nreturn 0', False),
    ])

relay_text = 'fn relay(v:Optional[str])->Optional[str]{return v.move()}\n'
text_arg = 'var a:Optional[str]="*"\n'
cases.extend([
    (text_arg + 'var b:Optional[str]=relay(a.move())\nif(b!=none){return b[0][0]}\nreturn 0', True, relay_text),
    (text_arg + 'var b:Optional[str]=relay(a)\nreturn 0', False, relay_text),
    ('var a:Optional[int]=42\nvar b:Optional[int,bool]=a\nreturn 42', True),
    ('var a:Optional[int,bool]=42\nvar b:Optional[int]=a\nreturn 0', False),
    ('var a:Optional[int]=42\nvar b:Optional[int,bool]=a.move()\nreturn 0', False),
    ('var a:list[Optional[int]]=[42]\nwith a[0] as x {var y:Optional[int]=x.move()}\nreturn 0', False),
    ('var a:list[bool]=[true]\nwith a[0] as flag {var n:int=1}\nvar flag:int=42\nreturn flag', True),
    ('var a:list[bool]=[true]\nwith a[0] as flag {var n:int=1}\nif(flag){return 0}\nreturn 42', False),
    ('var d:dict{str,Optional[int]}={"x":42}\nwith d["x"] as x {if(x!=none){return x}}\nreturn 0', True),
    ('var d:dict{str,list[int]}={"x":[42]}\nwith d["x"] as row {row.append(1)}\nreturn 0', False),
    (rows + 'with rows[0] as v {var n:int=v.n}\nvar v:int=42\nreturn v', True),
])


def invoke(compiler, mode, path):
    result = subprocess.run([compiler, mode, path], capture_output=True, encoding='utf-8', timeout=20)
    return result.returncode, result.stdout, result.stderr

seed, compiler = sys.argv[1:]
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory) / 'main.voil'
    for body, valid, *prefix in cases:
        path.write_text(schema + ''.join(prefix) + 'fn main()->int{\n' + body + '\n}\n', encoding='utf-8')
        mode = 'emit-c' if valid else 'check'
        first = invoke(seed, mode, path)
        rebuilt = invoke(compiler, mode, path)
        if first != rebuilt or first[0] != int(not valid) or bool(first[2]) == valid or bool(first[1]) != valid:
            raise AssertionError((body, first[0], first[2], rebuilt[0], rebuilt[2]))
        if valid:
            actual = invoke(compiler, 'run', path)
            if actual != (0, '42\n', ''):
                raise AssertionError((body, actual))

    for depth in (127, 128):
        source = 'fn main()->int{\nvar s:str="*"\nconst b:str=' + 's[0]=' * depth + '"*"\nreturn 42\n}'
        path.write_text(source, encoding='utf-8')
        old, new = [invoke(binary, 'emit-c', path) for binary in (seed, compiler)]
        if old != new or new[0] != int(depth == 128) or bool(new[1]) != (depth == 127):
            raise AssertionError((depth, old[2], new[2]))
        if depth == 128 and '字串運算過深' not in new[2]:
            raise AssertionError(new[2])
