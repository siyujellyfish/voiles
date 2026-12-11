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
