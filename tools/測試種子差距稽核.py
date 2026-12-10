"""稽核器控制流回歸：第一個差距不得遮蔽其他入口。"""
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

import 核對種子公開差距 as audit


def verify(expected, overrides, wanted_status, wanted_modes):
    with TemporaryDirectory() as tmp:
        source = Path(tmp) / "main.voil"
        source.write_text("fn main()->int{ return 42 }", encoding="utf-8")
        calls = []
        reject = (1, "", "main.voil:1:1: 錯誤\n")

        def invoke(args, root, env):
            if len(args) == 1:
                calls.append(args[0].name)
                return (42, "", "")
            cli, mode = args[:2]
            calls.append(cli.name + "-" + mode)
            default = reject if expected == "reject" else (0, "42\n", "") if mode == "run" else (0, "", "")
            result = overrides.get((cli.name, mode), default)
            if mode in ("build", "pack") and result[0] == 0:
                args[-1].write_text("測試產物", encoding="utf-8")
            return result

        with patch.object(audit, "invoke", invoke):
            status, detail = audit.inspect(Path("reference"), Path("seed"), source,
                                           expected, {}, True)
        assert status == wanted_status, (status, detail)
        assert detail["entry_outcomes"] == wanted_modes, detail
        for cli in ("reference", "seed"):
            for mode in ("check", "run", "build", "pack"):
                assert cli + "-" + mode in calls, calls
        if expected == "reject":
            assert len(calls) == 8, calls


verify(42, {("seed", "run"): (0, "1\n", ""), ("seed", "build"): (1, "", "建置錯誤")},
       "執行結果或診斷不同",
       {"check": "檢查接受一致", "run": "執行結果或診斷不同",
        "build": "build 建置落差", "pack": "一致"})
verify("reject", {("seed", "check"): (0, "", ""), ("seed", "pack"): (0, "", "")},
       "反例誤接受",
       {"check": "反例誤接受", "run": "一致", "build": "一致", "pack": "反例入口不一致"})
verify(42, {("seed", "check"): (1, "", "尚未支援")},
       "正例遭拒絕", {"check": "正例遭拒絕", "run": "一致", "build": "一致", "pack": "一致"})
