"""確保同層宣告不消耗巢狀深度，保留跨宣告名稱查核和型別診斷。"""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

first, rebuilt, lexer = sys.argv[1:]


def verify(source, modes=('emit-c', 'emit-rust'), *, reject=False, public=False, binaries=(first, rebuilt)):
    path.write_text(source, encoding='utf-8')
    env = dict(os.environ)
    env.pop('VOILES_PUBLIC_CLI', None)
    if public:
        env['VOILES_PUBLIC_CLI'] = '1'
    with rows.open('w', encoding='utf-8') as output:
        subprocess.run([lexer, path, '--compact'], stdout=output, check=True, timeout=30)
    for mode in modes:
        reference = None
        for binary in binaries:
            for args in ([], ['--tokens', rows]):
                r = subprocess.run([binary, mode, path, *args], env=env, capture_output=True, timeout=45)
                actual = r.returncode, r.stdout, r.stderr
                if (r.returncode != int(reject) or bool(r.stdout) == reject or bool(r.stderr) != reject
                        or '預算耗盡'.encode('utf-8') in r.stderr or (reference is not None and actual != reference)):
                    raise AssertionError((source[-120:], mode, binary, args, r.returncode, r.stderr[:240]))
                reference = actual
    return reference[1]


with TemporaryDirectory() as directory:
    path = Path(directory) / 'main.voil'
    rows = path.with_suffix('.tokens')
    for count in (191, 192, 257, 1025):
        functions = ''.join(f'fn f{i}()->int{{return {i}}}\n' for i in range(count))
        verify('fn main()->int{return target()}\n' + functions + 'fn target()->int{return 42}')
        locals_ = ''.join(f'var n{i}:int={i}\n' for i in range(count))
        verify('fn main()->int{\n' + locals_ + 'return n42}')
    verify('import host\n' + functions + 'fn main()->int{return host.at_end()}')
    verify('fn main()->int{return missing()}\n' + functions, reject=True)
    verify(functions + 'fn f0()->int{return 1}\nfn main()->int{return 0}', reject=True)
    verify(functions + 'import host\nfn main()->int{return 0}', reject=True)
    verify('fn main()->int{\n' + locals_ + 'var n0:int=1\nreturn 0}', reject=True)
    verify('fn main()->int{\n' + locals_ + 'return n42 + }', reject=True)

    # 跨過固定表的 2048 項邊界，末項須保留正確的槽位、預設值及原型。
    width = 2049
    params = ','.join(f'p{i}:int' for i in range(width))
    args = ','.join(map(str, range(width)))
    pick = 'fn pick(' + params + ')->int{return p2048}\nfn main()->int{return pick('
    verify(pick + args + ')}', ('emit-c',), public=True)
    verify(pick + args.rsplit(',', 1)[0] + ')}', ('emit-c',), public=True, reject=True)
    # 第一個具名引數正好在首段末尾，末項回填先前未給定的槽位。
    prefix = pick + ','.join(map(str, range(width - 2))) + ',p2048=42,'
    verify(prefix + 'p2047=0)}', ('emit-c',), public=True)
    for last in ('0', 'p2048=0', 'missing=0'):
        verify(prefix + last + ')}', ('emit-c',), public=True, reject=True)
    fields = ''.join(f'var x{i}:int={i}\n' for i in range(width))
    verify('struct Box{\n' + fields + '}\nfn main()->int{var b:Box=Box()\nreturn b.x2048}',
           ('emit-c',), public=True)
    functions = ''.join(f'fn f{i}()->int{{return {i}}}\n' for i in range(width))
    verify(functions + 'fn main()->int{return f2048()}', ('emit-c',), public=True)

    # 反向邊每 8192 筆分段，驗證每 2048 筆分段。後段錯誤仍要指向原呼叫。
    calls = 'fn leaf()->int{return 0}\nfn main()->int{return 42' + ' + leaf()' * 8193
    verify(calls + '}', ('emit-c',), public=True)
    verify(calls + ' + unknown()}', ('emit-c',), public=True, reject=True)

    # Rust 寫入器須依原順序處理同層運算，並在末項精確報錯。
    for count in (191, 192, 257, 1025):
        chain = '42' + ' + 3 - 3' * count
        logic = 'true' + ' and true or false' * count
        verify('fn main()->int{return ' + chain + '}', ('emit-rust',))
        verify('fn main()->int{if(' + logic + '){return 42}else{return 0}}', ('emit-rust',))
    verify('fn main()->int{return ' + chain + ' + }', ('emit-rust',), reject=True)
    verify('fn main()->int{if(' + logic + ' and ){return 42}else{return 0}}', ('emit-rust',), reject=True)

    # 首代不支援乘除。後代的來源與精簡記號要產生相同的溢位檢查及左結合順序。
    product = '42' + ' * 2 / 2' * 257
    generated = verify('fn main()->int{return ' + product + '}', ('emit-rust',), binaries=(rebuilt,))
    assert b'42i64' + (b'.checked_mul(2i64).ok_or(Fault::Overflow)?'
                       b'.checked_div(2i64).ok_or(Fault::Overflow)?') * 257 in generated
    verify('fn main()->int{return ' + product + ' / }', ('emit-rust',), reject=True, binaries=(rebuilt,))

    # 首代保留原始型別分派，與後代 voil 的一般返回、提前返回及拒絕位置對照。
    for kind, body in [
        ('none', 'return none'), ('float', 'return x+y'), ('str', 'return "x"'),
        ('Optional[int]', 'return 42'), ('list[int]', 'var xs:list[int]=[42]\nreturn xs.move()'),
        ('Cell', 'var c:Cell=Cell(n=42)\nreturn c.move()'),
        ('int', 'var n:int=40\nreturn n+=2'),
    ]:
        prefix = 'struct Cell{var n:int}\n' if kind == 'Cell' else ''
        params = 'x:float,y:float' if kind == 'float' else ''
        program = prefix + 'fn make(' + params + ')->' + kind + '{\n' + body + '\n}\nfn main()->int{return 42}'
        verify(program, ('emit-c',), public=True)
        if kind in ('none', 'Optional[int]', 'list[int]', 'Cell'):
            early = 'match(true){case true{' + body + '} case false{' + body + '}}'
            verify(program.replace(body, early), ('emit-c',), public=True, reject=kind == 'Cell')
    for bad in [
        'fn main()->int{return true}', 'fn main()->int{var :int=1\nreturn 0}',
        'fn main()->int{var n:int=0\nfor i in 1..true{n=i}\nreturn n}',
        'fn bad()->str{return "x" 1}', 'fn bad()->Optional[int]{return 42 1}',
        'fn bad()->list[int]{var x:list[int]=[]\nreturn x.move() 1}',
        'struct Cell{var n:int}\nfn bad()->Cell{var x:Cell=Cell(n=1)\nreturn x.move(}',
    ]:
        program = bad if 'fn main' in bad else bad + '\nfn main()->int{return 0}'
        for public in (False, True):
            verify(program, ('emit-c',), reject=True, public=public)
