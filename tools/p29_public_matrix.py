"""同一份 P31 原始來源比對公開端及自舉端，實跑自舉接受的正例。"""
import json
from pathlib import Path
import subprocess

from m7_public_cases import public_matrix_value


def verify_public_matrix(compilers, root):
    matrix = Path(__file__).resolve().parents[1] / "tests/m7/preview1.json"
    required = {"整數加法", "常值分支", "資料分支", "整數參數", "具名參數", "迴圈", "結構欄位", "清單", "字典"}
    source = root / "matrix.voil"
    rust = root / "matrix.rs"
    native = root / "matrix"
    wrapper = ("#![allow(dead_code,unused_variables,unused_mut,unused_assignments)]\n"
               "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
               "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n")

    def run(*args):
        return subprocess.run(args, capture_output=True, encoding="utf-8", timeout=30)

    for case in json.loads(matrix.read_text(encoding="utf-8")):
        name = case["id"]
        expected = public_matrix_value(case)
        source.write_text(case["source"], encoding="utf-8")
        public = run(compilers[-1], "check", source)
        assert public.returncode == int(expected == "reject"), (name, public)
        generations = [run(cli, "bootstrap-project", source) for cli in compilers]
        outputs = [(r.returncode, r.stdout, r.stderr) for r in generations]
        assert all(result == outputs[0] for result in outputs), (name, outputs)
        code, generated, diagnostic = outputs[0]
        if code:
            assert code == 1 and diagnostic and not generated and name not in required, (name, outputs[0])
            print(name, "自舉尚未接受正例" if expected != "reject" else "兩端拒絕，診斷分開追蹤")
            continue
        assert not diagnostic and expected != "reject", (name, outputs[0])
        rust.write_text(wrapper + generated + 'fn main(){println!("{}",v_main(&mut Machine,0).ok().unwrap());}', encoding="utf-8")
        compiled = run("rustc", "--edition=2021", rust, "-o", native)
        assert compiled.returncode == 0, (name, compiled.stderr)
        actual = run(native)
        public = run(compilers[-1], "run", source)
        for result in (actual, public):
            assert (result.returncode, result.stdout, result.stderr) == (0, f"{expected}\n", ""), (name, result)
        print(name, "原生與公開執行一致")
