"""在 P28 寫入下一份來源前，將公開命令與執行產物交給原生 CLI 對照。"""
from collections import Counter
import json
import os
from pathlib import Path
import subprocess


def invoke(cli, *args):
    p = subprocess.run([cli, *args], capture_output=True, encoding="utf-8", timeout=30)
    return p.returncode, p.stdout, p.stderr


class PublicParity:
    modes = ("check", "run", "build", "pack")
    # 合併請求 #1171 的實際呼叫數。避免誤刪迴圈或略過配對後仍以零差異通過。
    minimum = {"check": 632, "run": 368, "build": 358, "pack": 358, "產物": 592}

    # 依 #1175 重測，扣除容器常值、控制語法、匯入及參數與字串初值已對齊的案例。產物的診斷目前已經逐字相符。
    diagnostic_limit = {"check": 24, "run": 1, "build": 1, "pack": 1, "產物": 0}

    def __init__(self, reference, candidate, products):
        self.reference = reference
        self.candidate = candidate
        self.products = products
        self.products.mkdir()
        self.pending = {}
        self.counts = Counter()
        self.diagnostics = Counter()
        self.different = Counter()
        self.errors = []

    def compare(self, mode, context, expected, actual):
        self.counts[mode] += 1
        if expected[2] or actual[2]:
            self.diagnostics[mode] += 1
            if expected[2] != actual[2]:
                self.different[mode] += 1
                # 保留案例序號及兩端原始診斷，僅在顯示時移除臨時目錄。
                prefix = str(self.products.parent) + os.sep
                print("P28 診斷差異", json.dumps({
                    "mode": mode, "index": self.counts[mode], "case": context,
                    "reference": expected[2].replace(prefix, ""),
                    "native": actual[2].replace(prefix, ""),
                }, ensure_ascii=False))
        # 成功時兩串流都須一致。錯誤文字及位置另有 CLI 逐字回歸。
        if (expected[:2] != actual[:2] or bool(expected[2]) != bool(actual[2])
                or (expected[0] == 0 and expected[2] != actual[2])):
            self.errors.append((mode, context, expected, actual))

    def __call__(self, cli, *args):
        result = invoke(cli, *args)
        if cli in self.pending:
            product, context = self.pending.pop(cli)
            self.compare("產物", context, result, invoke(product, *args))
        elif cli == self.reference and args and args[0] in self.modes:
            mode, source, *rest = args
            context = Path(source).read_text(encoding="utf-8")[:500]
            if mode in ("build", "pack"):
                flag, output = rest
                assert flag == "-o" and output not in self.pending, args
                product = self.products / f"{mode}-{self.counts[mode]}"
                actual = invoke(self.candidate, mode, source, flag, product)
                if result[0] == 0:
                    if product.is_file() and os.access(product, os.X_OK):
                        self.pending[output] = product, (mode, context)
                    else:
                        self.errors.append((mode, context, "缺少可執行產物", actual))
                elif os.path.lexists(product):
                    self.errors.append((mode, context, "拒絕後仍有產物", actual))
            else:
                actual = invoke(self.candidate, *args)
            self.compare(mode, context, result, actual)
        return result

    def finish(self):
        print("P28 原生對照", dict(self.counts), "差異", len(self.errors), flush=True)
        print("P28 有診斷的呼叫", dict(self.diagnostics), "診斷逐字不同", dict(self.different), flush=True)
        assert not self.errors, self.errors[:12]
        assert not self.pending, list(self.pending)
        for mode, minimum in self.minimum.items():
            if self.counts[mode] < minimum:
                raise AssertionError((mode, "對照次數少於既有基準", self.counts[mode], minimum))
            if self.different[mode] > self.diagnostic_limit[mode]:
                raise AssertionError((mode, "診斷差異超出基準", self.different[mode], self.diagnostic_limit[mode]))
