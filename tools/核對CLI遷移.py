"""逐項比較 CLI 可觀察行為。實體產物另行執行，比對退出碼與兩個輸出串流。"""
import argparse
import json
import shutil
from pathlib import Path
from tempfile import TemporaryDirectory

from 核對種子公開差距 import invoke
from single_binding_cases import single_cases

# 每個項目使用獨立目錄。最後一欄列出仍待移植的差異所在，不會忽略差異。
CASES = [
    ("版本", ["--version"], ""), ("說明", ["--help"], ""),
    ("無引數", [], ""), ("未知選項", ["--unknown"], ""),
    ("多餘版本引數", ["--version", "extra"], ""),
    ("缺少入口", ["check"], ""), ("缺少目的", ["pack", "main.voil"], ""),
    ("錯誤測試引數", ["test", ".", "."], ""),
    ("裸檔副檔名", ["bad.txt"], ""), ("模組副檔名", ["check", "bad.txt"], ""),
    ("執行副檔名", ["run", "bad.txt"], ""),
    ("裸檔", ["main.voil"], ""), ("選項外觀檔名", ["--main.voil"], ""),
    ("裸檔讀取失敗", ["missing.voil"], "單檔前端"),
    ("裸檔型別診斷", ["bad.voil"], "單檔前端"),
    ("裸檔多行註解", ["multiline.voil"], ""),
    ("多行註解內假宣告", ["run", "multiline.voil"], ""),
    ("裸檔未閉合多行註解", ["unclosed.voil"], ""),
    ("裸檔巢狀未閉合註解", ["nested-comment.voil"], ""),
    ("裸檔註解外多餘大括號", ["extra-brace.voil"], ""),
    ("裸檔字串與註解錯誤順序", ["mixed-errors.voil"], ""),
    ("裸檔多行字串恢復", ["broken-strings.voil"], ""),
    ("裸檔空 if 區塊", ["empty-if.voil"], ""),
    ("裸檔空 else 區塊", ["empty-else.voil"], ""),
    ("裸檔巢狀區塊僅含註解", ["comment-block.voil"], ""),
    ("非法位元組逐一診斷", ["invalid-utf8.voil"], ""),
    ("替代字元與混合換行", ["replacement.voil"], ""),
    ("合法多位元組", ["unicode.voil"], ""),
    ("完整分支後不可達", ["check", "closed.voil"], ""),
    ("借用中讀取持有者", ["check", "owner-read.voil"], ""),
    ("借用失效起點", ["check", "expired.voil"], ""),
    ("分支移交未恢復", ["check", "move-if.voil"], ""),
    ("迴圈移交未恢復", ["check", "move-while.voil"], ""),
    ("處理臂移交未恢復", ["check", "move-except.voil"], ""),
    ("元素區塊移交未恢復", ["check", "move-with.voil"], ""),
    ("常數字串可變借用", ["check", "borrow-const.voil"], ""),
    ("跨檔實參型別", ["check", "module-type.voil"], ""),
    ("跨檔未知具名引數", ["check", "module-label.voil"], ""),
    ("字典鍵型別", ["check", "dict-key.voil"], ""),
    ("字典值型別", ["check", "dict-value.voil"], ""),
    ("字典缺冒號", ["check", "dict-colon.voil"], ""),
    ("字典尾逗號", ["check", "dict-comma.voil"], ""),
    ("子清單型別", ["check", "child-type.voil"], ""),
    ("子清單缺左括號", ["check", "child-open.voil"], ""),
    ("子清單尾逗號", ["check", "child-comma.voil"], ""),
    ("外層清單尾逗號", ["check", "outer-comma.voil"], ""),
    ("字典子清單缺左括號", ["check", "dict-child.voil"], ""),
    ("缺少處理臂", ["check", "try-handler.voil"], ""),
    ("空模式分支", ["check", "match-empty.voil"], ""),
    ("預設臂後仍有分支", ["check", "match-default.voil"], ""),
    ("清單尾逗號", ["check", "list-end.voil"], ""),
    ("清單缺分隔符", ["check", "list-comma.voil"], ""),
    ("重複具名引數", ["check", "named-twice.voil"], ""),
    ("重複字串形參", ["check", "parameter-twice.voil"], ""),
    ("重複入口形參", ["check", "main-parameter.voil"], ""),
    ("別名與本地函式衝突", ["check", "alias-fn.voil"], ""),
    ("重複匯入模組", ["check", "alias-module.voil"], ""),
    ("匯入私有成員", ["check", "alias-private.voil"], ""),
    ("匯入不存在的成員", ["check", "alias-absent.voil"], ""),
    ("缺少匯入別名", ["check", "alias-required.voil"], ""),
    ("字串初值呼叫型別", ["check", "text-type.voil"], ""),
    ("字串初值巢狀呼叫數量", ["check", "text-arity.voil"], ""),
    ("字串初值巢狀未宣告呼叫", ["check", "text-unknown.voil"], ""),
    ("字串初值多傳實參", ["check", "text-forward.voil"], ""),
    ("模組持有者寫入", ["check", "priority-2.voil"], ""),
    ("跨檔未知欄位", ["check", "priority-87.voil"], ""),
    ("同名函式實參未初始化", ["check", "priority-125.voil"], ""),
    ("不等號拆開", ["check", "priority-269.voil"], ""),
    ("小於等於拆開", ["check", "priority-270.voil"], ""),
    ("分支語句缺換行", ["check", "priority-274.voil"], ""),
    ("字串宣告缺換行", ["check", "priority-281.voil"], ""),
    ("賦值缺換行", ["check", "priority-291.voil"], ""),
    ("入口返回布林", ["check", "priority-341.voil"], ""),
    ("條件呼叫返回整數", ["check", "priority-343.voil"], ""),
    ("初值呼叫缺換行", ["check", "priority-379.voil"], ""),
    ("入口返回字串", ["check", "priority-384.voil"], ""),
    ("結構欄位缺換行", ["check", "priority-501.voil"], ""),
    ("結構後缺換行", ["check", "priority-502.voil"], ""),
    ("結構宣告缺換行", ["check", "priority-503.voil"], ""),
    ("字典鍵重複", ["check", "priority-532.voil"], ""),
    ("元素區塊缺換行", ["check", "priority-537.voil"], ""),
    ("巢狀字典鍵重複", ["check", "priority-560.voil"], ""),
    ("處理臂賦值缺換行", ["check", "priority-598.voil"], ""),
    ("重複模式後缺換行", ["check", "priority-606.voil"], ""),
    ("整數模式後缺換行", ["check", "priority-607.voil"], ""),
    ("布林模式後缺換行", ["check", "priority-608.voil"], ""),
    ("運算模式後缺換行", ["check", "priority-611.voil"], ""),
    ("同檔重複函式", ["check", "priority-632.voil"], ""),
    ("常數缺初值", ["check", "const-init.voil"], ""),
    ("處理臂未初始化賦值", ["check", "handler-write.voil"], ""),
    ("同層重複宣告", ["check", "repeat-local.voil"], ""),
    ("迴圈外跳出", ["check", "outside-break.voil"], ""),
    ("迴圈外續行", ["check", "outside-continue.voil"], ""),
    ("跳出後仍有語句", ["check", "after-break.voil"], ""),
    ("重複移交賦值", ["check", "move-write.voil"], ""),
    ("回傳布林函式", ["check", "return-bool.voil"], ""),
    ("布林常數賦值", ["check", "bool-assign.voil"], ""),
    ("分支字串賦值", ["check", "branch-text.voil"], ""),
    ("前向實參型別", ["check", "forward-type.voil"], ""),
    ("前向實參過多", ["check", "forward-arity.voil"], ""),
    ("巢狀實參數量", ["check", "nested-arity.voil"], ""),
    ("元素別名重複宣告", ["check", "repeat-view.voil"], ""),
    ("回傳容器寫入", ["check", "return-append.voil"], ""),
    ("多餘實參", ["check", "extra-arg.voil"], ""),
    ("未宣告單參數函式", ["check", "unknown-unary.voil"], ""),
    ("模式移交未恢復", ["check", "move-match.voil"], ""),
    ("模式內讀取移交字串", ["check", "read-match.voil"], ""),
    ("移交後借用", ["check", "borrow-moved.voil"], ""),
    ("布林自我初始化", ["check", "bool-self.voil"], ""),
    ("整數初值為字串", ["check", "int-text.voil"], ""),
    ("元素區塊內讀取移交字串", ["check", "read-with.voil"], ""),
    ("字串獨占借用衝突", ["check", "exclusive.voil"], ""),
    ("decimal64 超出範圍", ["check", "overflow.voil"], ""),
    ("未知例外型別", ["check", "except.voil"], ""),
    ("布林不等比較", ["run", "boolean.voil"], ""),
    ("布林拒絕排序", ["check", "bool-order.voil"], ""),
    ("整數宣告缺少換行", ["check", "joined-int.voil"], ""),
    ("等待後使用字串借用", ["check", "await-alias.voil"], ""),
    ("模組檢查", ["check", "multi.voil"], ""),
    ("匯入診斷", ["check", "broken.voil"], "模組解析"),
    ("傳遞引數", ["run", "args.voil", "--", "*"], ""),
    ("缺少語句換行", ["run", "joined.voil"], ""),
    ("完整整數", ["run", "main.voil"], ""),
    ("缺分隔符", ["run", "args.voil", "*"], ""),
    ("預設測試", ["test"], ""), ("指定測試目錄", ["test", "passing"], ""),
    ("測試非零", ["test", "failing"], "專案測試"),
    ("無測試檔", ["test", "absent"], "模組解析"),
    ("多檔執行", ["run", "multi.voil"], ""),
]
for mode in ("build", "pack"):
    CASES.extend([
        (mode + "產物", [mode, "main.voil", "-o", "app"], ""),
        (mode + "保留目的", [mode, "main.voil", "-o", "existing"], "目的檔診斷"),
        (mode + "拒絕來源", [mode, "bad.voil", "-o", "app"], "模組診斷"),
    ])

FILES = {
    "calc.voil": 'fn decode(text:str)->int{return text.to_int()}\nfn combine(a:int,b:int)->int{return a*10+b}',
    "module-type.voil": 'import calc\nfn main()->int{return calc.decode(42)}',
    "module-label.voil": 'import calc\nfn main()->int{\nreturn calc.combine(b=2,c=4)\n}',
    "dict-key.voil": 'fn main()->int{ var xs:dict{str,int} = {1:2} return 0 }',
    "dict-value.voil": 'fn main()->int{ var xs:dict{str,int} = {"a":true} return 0 }',
    "dict-colon.voil": 'fn main()->int{ var xs:dict{str,int} = {"a" 1} return 0 }',
    "dict-comma.voil": 'fn main()->int{ var xs:dict{str,int} = {"a":1,} return 0 }',
    "child-type.voil": 'fn main()->int{ var xs:list[list[int]] = [[true]] return 0 }',
    "child-open.voil": 'fn main()->int{ var xs:list[list[int]] = [1] return 0 }',
    "child-comma.voil": 'fn main()->int{ var xs:list[list[int]] = [[1,]] return 0 }',
    "outer-comma.voil": 'fn main()->int{ var xs:list[list[int]] = [[1],] return 0 }',
    "dict-child.voil": 'fn main()->int{ var xs:dict{str,list[int]} = {"a":1} return 0 }',
    "try-handler.voil": 'fn main()->int{ try{ return 1 } return 0 }',
    "match-empty.voil": 'fn main()->int{ match(1){} return 0 }',
    "match-default.voil": 'fn main()->int{ match(1){ case _{ return 0 } case 1{ return 1 } } }',
    "list-end.voil": 'fn main()->int{ var xs:list[int] = [1,] return 0 }',
    "list-comma.voil": 'fn main()->int{ var xs:list[int] = [1,2 return 0 }',
    "arith.voil": 'fn add(a:int,b:int)->int{return a+b}\nfn make()->str{return "40"}\nfn _hidden()->int{return 7}',
    "named-twice.voil": 'import calc\nfn main()->int{\nreturn calc.combine(b=2,b=4)\n}',
    "parameter-twice.voil": 'fn main()->int{\nvar raw:str = "42"\nreturn decode(raw.move())\n}\nfn decode(text:str,text:int)->int{return 42}',
    "main-parameter.voil": 'fn main(a:int,a:int)->int{ return a }',
    "alias-fn.voil": 'import add from arith as combine\nimport make from arith as label\nfn combine()->int{return 42}\nfn main()->int{return 42}',
    "alias-module.voil": 'import add from arith as combine\nimport make from arith as label\nimport arith\nimport arith\nfn main()->int{return 42}',
    "alias-private.voil": 'import _hidden from arith as reader\nfn main()->int{return 42}',
    "alias-absent.voil": 'import missing from arith as reader\nfn main()->int{return 42}',
    "alias-required.voil": 'import add from arith\nfn main()->int{return 42}',
    "text-type.voil": 'fn main()->int{\nvar result:str = identity(42)\nreturn result.to_int()\n}\nfn identity(value:str)->str{return value.move()}',
    "text-arity.voil": 'fn main()->int{\nconst text:str = identity(make(1))\nreturn 0\n}\nfn identity(value:str)->str{return value.move()}\nfn make()->str{return "42"}',
    "text-unknown.voil": 'fn main()->int{\nvar text:str = make(number(missing()))\nreturn 0\n}\nfn make(n:int)->str{return "42"}\nfn number(n:int)->int{return n}',
    "text-forward.voil": 'fn number()->int{return 42}\nfn main()->int{\nvar text:str = make(number(1))\nreturn 0\n}\nfn make(n:int)->str{return "42"}',
    "identitylib.voil": 'fn identity(n:int)->int{return n}',
    "priority-2.voil": 'share s:str = "A"\nfn main()->int{\nconst a:str = s.borrow()\ns = "B"\nreturn a[0][0]\n}',
    "priority-87.voil": 'import identitylib\nstruct Box{var value:int = 42}\nfn main()->int{var b:Box = Box()\nreturn identitylib.identity(n=b.missing,)}',
    "priority-125.voil": 'import identitylib\nfn main()->int{var n:int\nn = identity(n)\nreturn n}\nfn identity(value:int)->int{return value}',
    "priority-269.voil": 'fn main()->int{ if(1 ! = 2){ return 42 } else { return 0 } }',
    "priority-270.voil": 'fn main()->int{ if(1 < = 2){ return 42 } else { return 0 } }',
    "priority-274.voil": 'fn main()->int{ if(1==1){return hidden.to_int()} else{const hidden:str = "42" return hidden.to_int()} }',
    "priority-281.voil": 'fn main()->int{var text:str = 42 return 0}',
    "priority-291.voil": 'fn main()->int{text = "42" return 0}',
    "priority-341.voil": 'fn main()->bool{return true}',
    "priority-343.voil": 'fn wrong()->int{return 7}\nfn main()->int{if(wrong()){return 42}else{return 0}}',
    "priority-379.voil": 'fn main()->int{var text:str = missing() return text.to_int()}',
    "priority-384.voil": 'fn main()->str{return "42"}',
    "priority-501.voil": 'struct Box{ var value:int = 1 var value:int = 2 } fn main()->int{ return 0 }',
    "priority-502.voil": 'struct Box{ var value:bool = 1 } fn main()->int{ return 0 }',
    "priority-503.voil": 'fn main()->int{ var b:Missing = Missing() return 0 }',
    "priority-532.voil": 'fn main()->int{ var xs:dict{str,int} = {"a":1,"a":2} return 0 }',
    "priority-537.voil": 'fn main()->int{ with missing["a"] as item { return item } return 0 }',
    "priority-560.voil": 'fn main()->int{ var xs:dict{str,list[int]} = {"a":[1],"a":[]} return 0 }',
    "priority-598.voil": 'fn main()->int{ try{ return 1/0 } except EvaluationError as msg{ msg = "x" return 0 } }',
    "priority-606.voil": 'fn main()->int{ match(1){ case 1{ return 0 } case 0x1{ return 1 } } return 0 }',
    "priority-607.voil": 'fn main()->int{ match(1){ case true{ return 1 } } return 0 }',
    "priority-608.voil": 'fn main()->int{ match(true){ case 1{ return 1 } } return 0 }',
    "priority-611.voil": 'fn main()->int{ match(1){ case 1+0{ return 1 } } return 0 }',
    "priority-632.voil": 'fn same()->int{ return 1 }\nfn same()->int{ return 2 }',
    "const-init.voil": 'import helper\nfn main()->int{const n:int\nreturn 42}',
    "handler-write.voil": 'import helper\nfn main()->int{var n:int\ntry{n = 42\nvar probe:int = 1/0}except EvaluationError{n = n+1}\nreturn n}',
    "repeat-local.voil": 'import helper\nfn main()->int{var n:int = 1\nvar n:int = 42\nreturn n}',
    "outside-break.voil": 'import helper\nfn main()->int{break\nreturn 42}',
    "outside-continue.voil": 'import helper\nfn main()->int{continue\nreturn 42}',
    "after-break.voil": 'import helper\nfn main()->int{var n:int = 0\nwhile (n < 1){break\nn = 1}\nreturn 42}',
    "move-write.voil": 'fn main()->int{\nvar first:str = "42"\nvar second:str = "0"\nsecond = first.move()\nsecond = first.move()\nreturn 0\n}',
    "return-bool.voil": 'fn ok()->bool{return true}\nfn main()->int{return ok()}',
    "bool-assign.voil": 'fn main()->int{const b:bool = true\nb = false\nreturn 0}',
    "branch-text.voil": 'fn main()->int{\nvar text:str = "42"\nvar second:str = "0"\nif(1==1){second = text}else{second = "0"}\nreturn second.to_int()\n}',
    "forward-type.voil": 'fn main()->int{return decode(42)}\nfn decode(text:str)->int{return text.to_int()}',
    "forward-arity.voil": 'fn main()->int{return decode("42")}\nfn decode()->int{return 42}',
    "nested-arity.voil": 'fn main()->int{return decode(make(1))}\nfn decode(text:str)->int{return text.to_int()}\nfn make()->str{return "42"}',
    "repeat-view.voil": 'fn main()->int{var xs:list[int] = [42]\nwith xs[0] as item {var item:int = 0\nreturn item}}',
    "return-append.voil": 'fn main()->int{var xs:list[int] = [41]\nvar text:str = "A"\nwith xs[0] as item {var taken:str = text.move()\ntext = "A"\nreturn xs.append(42)}}',
    "extra-arg.voil": 'fn bad(a:int)->int{ return a }\nfn main()->int{ return bad(1,2) }',
    "unknown-unary.voil": 'fn main()->int{ return missing(1) }',
    "move-match.voil": 'fn main()->int{var item:str = "42"\nmatch(1){\ncase 1{var left:str = item.move()}case _{var right:str = item.move()}\n}\nreturn 0}',
    "read-match.voil": 'fn main()->int{var item:str = "42"\nmatch(1){\ncase 1{var taken:str = item.move()\nvar n:int = item.to_int()\nitem = "42"}\ncase _{item = "42"}\n}\nreturn item.to_int()}',
    "borrow-moved.voil": 'import helper\nfn main()->int{var owner:str = "42"\nvar moved:str = owner.move()\nconst alias:str = owner.borrow()\nreturn len(alias)}',
    "bool-self.voil": 'fn main()->int{var b:bool = b\nreturn 0}',
    "int-text.voil": 'import helper\nfn main()->int{var n:int = "42"\nreturn n}',
    "read-with.voil": 'fn main()->int{var xs:list[int] = [42]\nvar text:str = "42"\nwith xs[0] as item {var taken:str = text.move()\nvar value:int = text.to_int()\ntext = "42"\nreturn item}}',
    "move-if.voil": 'fn main()->int{var owner:str = "42"\nif(1==1){return 1}else{var taken:str = owner.move()}\nreturn owner.to_int()}',
    "move-while.voil": 'fn main()->int{var item:str = "42"\nvar n:int = 0\nwhile(n<1){var taken:str = item.move()\nn = n+1}\nreturn 0}',
    "move-except.voil": 'import helper\nfn main()->int{var item:str = "42"\ntry{var probe:int = 1/0}except EvaluationError{var taken:str = item.move()}\nreturn 0}',
    "move-with.voil": 'fn main()->int{var xs:list[int] = [42]\nvar text:str = "42"\nwith xs[0] as item {var taken:str = text.move()\nreturn item}}',
    "borrow-const.voil": 'import helper\nfn main()->int{const owner:str = "42"\nvar alias:str = owner.borrow()\nreturn alias.to_int()}',
    "main.voil": "fn main()->int{return 300}",
    "--main.voil": "fn main()->int{return 0}",
    "bad.voil": "fn main()->int{\n    return true\n}",
    "multiline.voil": '"""fn bad( }\r\n# 甲"""\nfn main()->int{\n""" } """return 42\n}\n',
    "unclosed.voil": 'fn main()->int{\n  """尾端\r\nreturn 42\n}',
    "nested-comment.voil": 'fn main()->int{\r\nif(true){ # }\r  """ }\n}',
    "extra-brace.voil": 'fn main()->int{""" { # """return 42}\n}\n',
    "mixed-errors.voil": 'fn main()->int{\r\n"未閉合\r  """ }\n}',
    "broken-strings.voil": 'fn main()->int{\n"a\n"b\r\nreturn 42\n}',
    "empty-if.voil": "fn main()->int{\nif(true){}\nreturn 42\n}\n",
    "empty-else.voil": "fn main()->int{\nif(true){return 1}else{}\nreturn 42\n}\n",
    "comment-block.voil": "fn main()->int{\r\nif(true){\r\nif(false){ # } {\r\n}\r\n}\r\nreturn 42\r\n}\r\n",
    "replacement.voil": "fn main()->int{return 0}\r\n# 語�\r# �",
    "unicode.voil": "fn main()->int{return 0}\n# 中文🙂",
    "closed.voil": 'fn main()->int{if(1==1){return 1}else{return 2}\nreturn 3}',
    "owner-read.voil": 'fn main()->int{\nvar owner:str="42"\nconst alias:str=owner.borrow()\nvar n:int=owner.to_int()\nreturn alias.to_int()\n}',
    "expired.voil": 'fn main()->int{\nvar owner:str = "甲"\nconst alias:str = owner.borrow()\nowner = "*"\nreturn alias[0][0]\n}',
    "exclusive.voil": 'fn main()->int{\nvar owner:str = "甲"\nvar first:str = owner.borrow()\nvar second:str = owner.borrow()\nreturn first[0][0]+second[0][0]\n}',
    "overflow.voil": 'fn main()->int{\nvar x:float = ' + '9' * 401 + '.0\nreturn 0\n}',
    "except.voil": 'fn main()->int{\ntry{ return 1 } except Unknown{ return 0 }\n}',
    "boolean.voil": "fn main()->int{\nif(true != false){return 42}else{return 0}\n}",
    "bool-order.voil": "fn main()->int{\nif(false < true){return 42}else{return 0}\n}",
    "joined-int.voil": "fn main()->int{var n:int=1 return n}",
    "await-alias.voil": 'async fn job()->int{return 42}\nfn main()->int{\nvar owner:str = "甲"\nconst a:str = owner.borrow()\nconst n:int = await job()\nreturn a[0][0]\n}',
    "broken.voil": "import missing\nfn main()->int{return 0}",
    "multi.voil": "import answer from helper as result\nfn main()->int{return result()}",
    "helper.voil": "fn answer()->int{return 42}",
    "args.voil": "fn main()->int{const s:str=arg(0)\nreturn s[0][0]}",
    "joined.voil": "fn main()->int{const s:str=arg(0) return s[0][0]}",
    "test.voil": "fn main()->int{return 0}",
    "passing/test.voil": "fn main()->int{return 0}",
    "failing/test.voil": "fn main()->int{return 256}",
}


def observe(cli, args, root, env):
    root.mkdir()
    for name, code in FILES.items():
        path = root / name
        path.parent.mkdir(exist_ok=True)
        path.write_text(code + "\n", encoding="utf-8")
    (root / "invalid-utf8.voil").write_bytes(
        b"fn main()->int{return 0}\r\n# \xc0\x80\xed\xa0\x80\r# \xf4\x90\x80\x80\xe2\x82")
    (root / "existing").write_bytes(b"keep")
    (root / "absent").mkdir()
    before = set(root.iterdir())
    result = invoke([cli, *args], root, env)
    app = root / "app"
    actual = invoke([app], root, env) if app.is_file() else None
    return dict(command=result, product=actual,
                created=sorted(p.name for p in set(root.iterdir()) - before),
                preserved=(root / "existing").read_bytes() == b"keep")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    reference, candidate = (path.resolve(strict=True) for path in (args.reference, args.candidate))
    equal = 0
    unexpected = []
    with TemporaryDirectory() as directory:
        work = Path(directory)
        drivers = work / "bin"
        drivers.mkdir()
        for name in ("cc", "as", "ld"):
            (drivers / name).symlink_to(Path(shutil.which(name)).resolve(strict=True))
        env = dict(PATH=str(drivers), LC_ALL="C.UTF-8", TMPDIR=directory)
        for index, (name, argv, owner) in enumerate(CASES):
            ref = observe(reference, argv, work / f"ref{index}", env)
            cur = observe(candidate, argv, work / f"new{index}", env)
            matched = ref == cur
            equal += matched
            print(json.dumps(dict(case=name, identical=matched, owner=owner,
                                  reference=ref, candidate=cur), ensure_ascii=False), flush=True)
            if not matched and (args.strict or not owner):
                unexpected.append(name)
            if (not cur["preserved"] or cur["command"][0] is None or
                    (cur["command"][0] != 0 and cur["created"])):
                unexpected.append(name)
        singles = 0
        for filename, code, error in single_cases():
            source = work / filename
            source.write_text(code, encoding="utf-8")
            baseline = invoke([reference, source], work, env)
            actual = invoke([candidate, source], work, env)
            if baseline != actual or actual[0] != int(bool(error)):
                unexpected.append(filename)
                print(json.dumps(dict(case=filename, reference=baseline, candidate=actual),
                                 ensure_ascii=False))
            else:
                singles += 1
        print(f"單檔宣告、賦值、條件、呼叫、回傳及診斷順序一致 {singles}")
        fixtures = Path(__file__).resolve().parents[1] / "tests/fixtures/voiles"
        identical = 0
        total = 0
        for prefix, count, status in (("正", 19, 0), ("反", 30, 1)):
            for number in range(1, count + 1):
                source = fixtures / f"P01-{prefix}{number:02d}.voil"
                baseline = invoke([reference, source], fixtures, env)
                candidate_result = invoke([candidate, source], fixtures, env)
                for result in (baseline, candidate_result):
                    if result[0] != status or result[1] or bool(result[2]) != bool(status):
                        unexpected.append(source.stem)
                if baseline != candidate_result:
                    if args.strict:
                        unexpected.append(source.stem)
                    print(json.dumps(dict(case=source.stem, reference=baseline, candidate=candidate_result),
                                     ensure_ascii=False))
                identical += baseline == candidate_result
                total += 1
        print(f"P01 單檔診斷完全一致 {identical}/{total}")
    print(f"CLI 完全一致 {equal}/{len(CASES)}")
    if unexpected:
        raise SystemExit(f"待修正的 CLI 行為 {unexpected}")


if __name__ == "__main__":
    main()
