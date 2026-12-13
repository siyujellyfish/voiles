"""核對 Optional 的資源移交與純值呼叫。"""
from pathlib import Path
import sys
from m7_public_cases import verify

relay = "fn relay(v:Optional[str])->Optional[str]{ return v.move() }\n"
owner = 'var x:Optional[str]="*" '
verify(Path(sys.argv[1]).resolve(strict=True), [
    (relay + "fn main()->int{" + owner + body + "}", expected)
    for body, expected in [
        ("var y:Optional[str]=relay(x.move()) if(y!=none){return y[0][0]} return 0", 42),
        ("var y:Optional[str]=relay(x) return 0", "reject"),
        ("var y:Optional[str]=relay(x.move()) if(x!=none){return 1} return 0", "reject"),
        ("var y:Optional[str]=relay(x.move()) var z:Optional[str]=x.move() return 0", "reject"),
    ]
])
verify(Path(sys.argv[1]).resolve(strict=True), [
    ("fn id(v:Optional[float])->Optional[float]{return v}\n"
     "fn main()->int{var x:Optional[float]=id(0.5) if(x!=none){return 42} return 0}", 42),
])

verify(Path(sys.argv[1]).resolve(strict=True), [
    ("fn main()->int{var n:int=40 return n+=2}", 42),
    ("fn main()->int{var n:int=9223372036854775807 try{return n+=1} "
     "except EvaluationError{return n-9223372036854775765}}", 42),
    ("fn main()->int{const n:int=40 return n+=2}", "reject"),
])

# 同層語句不應占用解析遞迴深度。65 組持有者亦跨越狀態表的兩次擴容。
def wide_block(restore_first):
    slots = range(65)
    owners = "".join(f"var x{i}:Optional[int] = 1\nvar old{i}:Optional[int] = x{i}.move()\n"
                     for i in slots)
    yes = "".join(f"x{i} = 42\n" for i in slots)
    no = "".join(f"x{i} = 42\n" for i in reversed(slots) if i or restore_first)
    checks = "".join(f"if(x{i} == none){{ return 0 }}\n" for i in slots)
    return ("fn main()->int{\n" + owners + "if(false){\n" + yes + "} else {\n" + no
            + "}\n" + checks + "if(x0 != none){ return x0 }\nreturn 0\n}")


verify(Path(sys.argv[1]).resolve(strict=True), [
    (wide_block(True), 42),
    (wide_block(False), "reject"),
    ("fn main()->int{\n" + "".join(f"var n{i}:int = {i}\n" for i in range(240))
     + "return n239 - n197\n}", 42),
])


# 同一宣告在一臂反覆移交／恢復時，合流以最終狀態為準，而不是事件次數。
def repeated_changes(restore_right):
    head = "fn main()->int{\nvar x:Optional[int]=1\nvar old:Optional[int]=x.move()\n"
    left = "x=42\nvar first:Optional[int]=x.move()\nx=42\n"
    right = "x=42\nvar second:Optional[int]=x.move()\n"
    if restore_right:
        right += "x=42\n"
    return (head + "if(false){\n" + left + "}else{\n" + right
            + "}\nif(x!=none){return x}\nreturn 0\n}")


verify(Path(sys.argv[1]).resolve(strict=True), [
    (repeated_changes(True), 42),
    (repeated_changes(False), "reject"),
])
