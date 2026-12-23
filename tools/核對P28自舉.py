from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from bootstrap import build, build_reference
from p28_native_parity import PublicParity
from p29_public_matrix import verify_public_matrix

seed = Path(sys.argv[1]).resolve(strict=True)
with TemporaryDirectory() as tmp:
    root = Path(tmp)
    stage = build_reference(root / "stage1", seed)
    source = root / "main.voil"
    for literal in ["0", "42", "0b1011", "0o735", "0x7fff_ffff_ffff_ffff",
                    "9223372036854775807", "9223372036854775808", "0b102", "0x"]:
        source.write_text(f"fn main()->int{{ return {literal} }}", encoding="utf-8")
        def result(cli):
            p = subprocess.run([cli, "run", source], capture_output=True, encoding="utf-8", check=False)
            return p.returncode, p.stdout, p.stderr
        reference = result(seed)
        assert result(stage) == reference, (literal, reference, result(stage))
        if literal in ["9223372036854775808", "0b102", "0x"]:
            assert reference[0] == 1 and reference[2], reference
        else:
            assert reference == (0, f"{int(literal, 0)}\n", ""), reference


    # 第一代重新編譯自身的 voiles 編譯器及數字核心，兩代比較完整可執行檔。
    next_stage = build_reference(root / "stage2", stage)
    for filename in ["voiles", "compiler.rs", "digits.rs"]:
        assert (stage.parent / filename).read_bytes() == (next_stage.parent / filename).read_bytes(), filename
    repo = Path(__file__).resolve().parents[1]
    assert (stage.parent / "compiler.rs").read_bytes() == (repo / "bootstrap/compiler_seed.inc").read_bytes()

    candidate = build(root / "native-cli")
    invoke = PublicParity(next_stage, candidate, root / "native-products")

    verify_public_matrix((seed, stage, next_stage), root)

    # 頂層與區域宣告超過深度上限仍需依序產碼，最後才核對前向呼叫。
    many_functions = ''.join(f'fn f{i}()->int{{return {i}}}\n' for i in range(257))
    many_locals = ''.join(f'var a{i}:int={i}\n' for i in range(257))
    for program, marker in [
        ('fn main()->int{return target()}\n' + many_functions + 'fn target()->int{return 42}', 'fn v_target('),
        ('fn main()->int{\n' + many_locals + 'return a42}', 'v_a256'),
        ('fn main()->int{\nvar n:int=0\n' + 'n=n+1\n' * 257 + 'return n}', 'v_n'),
    ]:
        source.write_text(program, encoding="utf-8")
        outputs = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
        code, generated, error = outputs[0]
        assert code == 0 and not error and marker in generated, (marker, error)
        assert outputs[1:] == outputs[:1] * 2
    for program in [
        'fn main()->int{return missing()}\n' + many_functions,
        many_functions + 'fn f0()->int{return 0}\nfn main()->int{return 1}',
        many_functions + 'import host\nfn main()->int{return 0}',
        'fn main()->int{\n' + many_locals + 'var a0:int=1\nreturn a0}',
    ]:
        source.write_text(program, encoding="utf-8")
        for cli in (seed, stage, next_stage):
            code, generated, error = invoke(cli, "bootstrap-compiler", source)
            assert code == 1 and not generated and error and '預算耗盡' not in error, error

    # 同層序列超過 192 項，巢狀結束後必須回到原本的欄位、容器或控制流程。
    width = 257
    fields = ''.join(f'var x{i}:int = 0\n' for i in range(width))
    named = ','.join(f'x{i}={i}' for i in range(width))
    record = 'struct Box{\n' + fields + '}\nfn main()->int{\nvar b:Box = Box(' + named + ',)\n'
    writes = ''.join(f'b.x0 = {i}\n' for i in range(width))
    text_locals = ''.join(f'var text{i}:str = "{i}"\n' for i in range(width))
    strings = ''.join(f'text = "{i}"\n' for i in range(width))
    text_head = 'fn main()->int{\nvar text:str = "0"\n'
    values = ','.join(map(str, range(width)))
    rows = ','.join(f'[{i}]' for i in range(width))
    pairs = ','.join(f'"k{i}":{i}' for i in range(width))
    nested = ','.join(f'"k{i}":[{i}]' for i in range(width))
    params = ','.join(f'p{i}:int' for i in range(width))
    cases = ''.join(f'case {i}{{return {i}}}\n' for i in range(width))
    arithmetic = '42' + ' + 2 * 3 - 6 / 1' * width
    logic = 'true' + ' and true or false' * width
    mixed = record + writes + 'var text:str = "0"\n' + strings + 'return b.x256 - text.to_int() + b.x42}'
    for program, marker in [
        ('fn main()->int{' + text_locals + 'return text42.to_int()}', 'v_text256'),
        (mixed, 'v_b.f_x0 = 256i64;'),
        (text_head + 'if(true){' + strings + '}\nreturn 42}', 'v_text = String::from("256");'),
        (text_head + 'while(false){' + strings + 'break}\nreturn 42}', 'v_text = String::from("256");'),
        (text_head + 'try{' + strings + '}except TypeConversationError{text = "0"}\nreturn 42}',
         'v_text = String::from("256");'),
        ('fn main()->int{' + 'while(false){break}\n' * width + 'return 42}', 'while false'),
        ('fn main()->int{match(42){' + cases + 'case _{return 0}}}', '256i64 => {'),
        ('fn pick(' + params + ')->int{return p42}\nfn main()->int{return pick(' + values + ')}', 'v_p256'),
        ('fn main()->int{var xs:list[int]=[' + values + ']\nreturn 42}', '255i64,256i64'),
        ('fn main()->int{var xs:list[list[int]]=[[' + values + '],' + rows + ']\nreturn 42}', 'vec![256i64]'),
        ('fn main()->int{var xs:dict{str,int}={' + pairs + '}\nreturn 42}', '("k256",256i64)'),
        ('fn main()->int{var xs:dict{str,list[int]}={' + nested + '}\nreturn 42}', '("k256",vec![256i64])'),
        ('fn main()->int{if(' + logic + '){return ' + arithmetic + '}else{return 0}}',
         'true' + ' && true || false' * width),
    ]:
        source.write_text('import host\n' + program, encoding='utf-8')
        outputs = [invoke(cli, 'bootstrap-compiler', source) for cli in (seed, stage, next_stage)]
        code, generated, error = outputs[0]
        assert code == 0 and not error and marker in generated, (marker[:64], error, generated[-160:])
        assert outputs[1:] == outputs[:1] * 2
        if program == mixed:
            rust = root / 'sequences.rs'
            rust.write_text(
                'type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; '
                'impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n'
                + generated + 'fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}',
                encoding='utf-8')
            subprocess.run(['rustc', '--edition=2021', rust, '-o', root / 'sequences'], check=True)
            assert invoke(root / 'sequences') == (42, '', '')
    for program in [
        record + writes + 'b.missing = 1\nreturn 0}',
        record.replace(',)', ',x0=42)') + 'return 0}',
        text_head + strings + 'text = 1\nreturn 0}',
        text_head + 'while(false){' + strings + 'var xs:list[int]=[]}\nreturn 0}',
        'fn main()->int{var xs:dict{str,int}={' + pairs + ',"k0":1}\nreturn 0}',
        'fn main()->int{var xs:list[list[int]]=[' + rows + ',[1,]]\nreturn 0}',
        'fn main()->int{match(42){' + cases + 'case 0{return 0}}}',
        'fn main()->int{return ' + arithmetic + ' + }',
        'fn main()->int{if(' + logic + ' or ){return 42}else{return 0}}',
    ]:
        source.write_text('import host\n' + program, encoding='utf-8')
        outputs = [invoke(cli, 'bootstrap-compiler', source) for cli in (seed, stage, next_stage)]
        code, generated, error = outputs[0]
        assert code == 1 and not generated and error and '預算耗盡' not in error, (program[-80:], error)
        assert outputs[1:] == outputs[:1] * 2

    # 連續 not 超過原遞迴深度時，仍須保持逐層括號及相鄰運算元的輸出順序。
    for outer, inner in [(1, 2), (2048, 2049), (4097, 3)]:
        condition = 'not ' * outer + '(' + 'not ' * inner + 'false and not false) or not true'
        expected = '!(' * outer + '(' + '!(' * inner + 'false' + ')' * inner + ' && !(false))' + ')' * outer + ' || !(true)'
        source.write_text('fn main()->int{if(' + condition + '){return 42}else{return 1}}', encoding="utf-8")
        outputs = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
        code, generated, error = outputs[0]
        assert code == 0 and not error and "if " + expected + " {" in generated, (outer, inner, error)
        assert outputs[1:] == outputs[:1] * 2
    source.write_text('fn main()->int{if(' + 'not ' * 2049 + '){return 42}else{return 1}}', encoding="utf-8")
    for cli in (seed, stage, next_stage):
        code, generated, error = invoke(cli, "bootstrap-compiler", source)
        assert code == 1 and not generated and error and '預算耗盡' not in error, error

    # 修改編譯器自身的一個合法發射動作，必須反映在兩代的輸出。
    compiler = repo / "bootstrap/compiler.voil"
    modified = root / "compiler.voil"
    modified.write_text(compiler.read_text(encoding="utf-8").replace('host.emit("fn ")',
                        'host.emit("/*probe*/fn ")'), encoding="utf-8")
    for cli in [seed, stage, next_stage]:
        code, generated, error = invoke(cli, "bootstrap-compiler", modified)
        assert code == 0 and "/*probe*/fn " in generated and not error
    cases = [
        ("fn main()->int{ return true }", "check", 1),
        ("fn main()->int{ return 9223372036854775807 + 1 }", "run", 1),
        ('share s:str = "A"\nfn main()->int{\nconst a:str = s.borrow()\ns = "B"\nreturn a[0][0]\n}', "check", 1),
        ("import host\nfn main()->int{ return host.unknown() }", "bootstrap-compiler", 1),
        ("import host\nfn main()->int{ return 3 + 4 }", "bootstrap-compiler", 0),
    ]
    for raw, mode, expected in cases:
        source.write_text(raw, encoding="utf-8")
        actual = [invoke(cli, mode, source) for cli in [seed, stage, next_stage]]
        assert actual[0] == actual[1] == actual[2] and actual[0][0] == expected, actual
    multi = repo / "examples/入門/多檔/main.voil"
    for idx, cli in enumerate([seed, stage, next_stage]):
        assert invoke(cli, "run", multi) == (0, "42\n", "")
        for action in ["build", "pack"]:
            exe = root / f"{action}-{idx}"
            assert invoke(cli, action, multi, "-o", exe)[0] == 0
            assert invoke(exe) == (42, "", "")

    # 自舉解析器真正載入相依模組、解析限定呼叫並產生可連結的模組身分名稱。
    rust_source = root / "expression.rs"
    native = root / "expression"
    word_tests = repo / "examples/詞數統計/test.voil"
    word_outputs = [invoke(cli, "bootstrap-project", word_tests) for cli in (seed, stage, next_stage)]
    code, generated, error = word_outputs[0]
    assert code == 0 and not error and all(item == word_outputs[0] for item in word_outputs), error
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (0, "", "")
    assert invoke(next_stage, "run", word_tests) == (0, "0\n", "")
    project = root / "project"
    project.mkdir()
    module = project / "math.voil"
    entry_module = project / "main.voil"
    public = root / "public.voil"
    module.write_text("fn combine(a:int,b:int)->int{ return a*10+b }\n", encoding="utf-8")
    entry_module.write_text("import math\nfn main()->int{ return math.combine(4,2) }\n", encoding="utf-8")
    generated_projects = [invoke(cli, "bootstrap-project", entry_module) for cli in (seed, stage, next_stage)]
    assert generated_projects[0] == generated_projects[1] == generated_projects[2]
    code, generated, error = generated_projects[2]
    assert code == 0 and not error and "v_math_combine" in generated and "v_main_main" in generated
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Limit} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    assert invoke(next_stage, "check", entry_module) == (0, "", "")
    assert invoke(next_stage, "run", entry_module) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"module-{mode}"
        assert invoke(next_stage, mode, entry_module, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    # 跨模組輸出需傳遞正式 int/str 簽章，而不只是參數數量。
    # 保留跨模組 int 呼叫，並以正式簽章檢查獨立 str 常值及明確 move。
    typed_module_success = (
        'fn combine(a:int,b:int)->int{return a*10+b}\n'
        'fn unused()->str{return "海龜"}\n'
    )
    module.write_text(typed_module_success, encoding="utf-8")
    entry_module.write_text(
        "import math\nfn main()->int{return math.combine(4,2)}\n", encoding="utf-8")
    generated_modules = [invoke(cli, "bootstrap-project", entry_module)
                         for cli in (seed, stage, next_stage)]
    assert generated_modules[0] == generated_modules[1] == generated_modules[2]
    code, generated, error = generated_modules[2]
    assert code == 0 and not error and "v_math_combine" in generated and "v_math_unused" in generated, (
        code, error, generated)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    assert invoke(next_stage, "check", entry_module) == (0, "", "")
    assert invoke(next_stage, "run", entry_module) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"typed-module-{mode}"
        assert invoke(next_stage, mode, entry_module, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    invalid_typed_module_signatures = (
        ('fn decode(text:str)->int{return text.to_int()}\n',
         'import math\nfn main()->int{return math.decode(42)}',
         '實參型別不符'),
        ('fn combine(a:int,b:str)->int{return 42}\n',
         'import math\nfn main()->int{return math.combine(4,2)}',
         '實參型別不符'),
        ('fn make()->str{return "42"}\n',
         'import math\nfn main()->int{return math.make()}',
         '不回傳 int'),
    )
    for exported, caller, diagnostic_label in invalid_typed_module_signatures:
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text(caller, encoding="utf-8")
        rejected = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic_label in diagnostic
                   for code, generated, diagnostic in rejected), (caller, rejected)
        assert invoke(next_stage, "check", entry_module)[0] == 1, caller

    # 跨模組 str 常值建立獨立 String，按正式簽章交給 int 返回函式。
    literal_module_cases = (
        ('fn decode(text:str)->int{return text.to_int()}\n',
         'import math\nfn main()->int{return math.decode("42")}'),
        ('fn combine(a:int,text:str,b:int)->int{return a*10+text.to_int()+b}\n',
         'import math\nfn main()->int{return math.combine(3,"10",2)}'),
    )
    for exported, caller in literal_module_cases:
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text(caller, encoding="utf-8")
        generated_modules = [invoke(cli, "bootstrap-project", entry_module)
                             for cli in (seed, stage, next_stage)]
        assert generated_modules[0] == generated_modules[1] == generated_modules[2]
        code, generated, diagnostic = generated_modules[2]
        assert code == 0 and not diagnostic and "String::from(" in generated
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", "")
        assert invoke(next_stage, "check", entry_module) == (0, "", "")
        assert invoke(next_stage, "run", entry_module) == (0, "42\n", "")
        for mode in ("build", "pack"):
            exe = root / f"literal-module-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", exe) == (0, "", "")
            assert invoke(exe) == (42, "", "")
            exe.unlink()

    # 模組內函式的型別化呼叫應使用模組符號，但形參和所有者仍使用區域符號。
    module.write_text(
        'fn _make(text:str)->str{return text.move()}\n'
        'fn _decode(text:str)->int{return text.to_int()}\n'
        'fn decode(text:str)->int{return _decode(_make(text.move()))}\n',
        encoding="utf-8")
    entry_module.write_text(
        'import math\nfn main()->int{return math.decode("42")}', encoding="utf-8")
    generated_modules = [invoke(cli, "bootstrap-project", entry_module)
                         for cli in (seed, stage, next_stage)]
    assert generated_modules[0] == generated_modules[1] == generated_modules[2]
    code, generated, diagnostic = generated_modules[2]
    assert code == 0 and not diagnostic and "v_math__make(s" in generated, (
        code, generated, diagnostic)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")

    # 常值支援不能放寬錯誤簽章或私有函式限制。
    literal_module_rejections = (
        ('fn decode(text:int)->int{return text}\n',
         'import math\nfn main()->int{return math.decode("42")}', '實參型別不符'),
        ('fn decode(text:str)->int{return text.to_int()}\n',
         'import math\nfn main()->int{return math.decode("4","2")}', '個實參'),
        ('fn _decode(text:str)->int{return text.to_int()}\n',
         'import math\nfn main()->int{return math._decode("42")}', '未知函式'),
        ('fn make(text:str)->str{return text.move()}\n',
         'import math\nfn main()->int{return math.make("42")}', '不回傳 int'),
    )
    for exported, caller, diagnostic_label in literal_module_rejections:
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text(caller, encoding="utf-8")
        for cli in (seed, stage, next_stage):
            code, generated, diagnostic = invoke(cli, "bootstrap-project", entry_module)
            assert code == 1 and not generated and diagnostic_label in diagnostic, (
                caller, code, generated, diagnostic)
        assert invoke(next_stage, "check", entry_module)[0] == 1

    # 跨模組 move 依同一名稱狀態轉移，var / const 皆不得重複消耗。
    move_module_cases = (
        ('fn decode(text:str)->int{return text.to_int()}\n',
         'import math\nfn main()->int{var raw:str = "42"\nreturn math.decode(raw.move())}'),
        ('fn decode(text:str)->int{return text.to_int()}\n',
         'import math\nfn main()->int{const raw:str = "42"\nreturn math.decode(raw.move())}'),
        ('fn combine(a:str,b:str)->int{return a.to_int()+b.to_int()}\n',
         'import math\nfn main()->int{var first:str = "40"\nconst second:str = "2"\n'
         'return math.combine(first.move(),second.move())}'),
        ('fn combine(a:int,text:str,b:int)->int{return a*10+text.to_int()+b}\n',
         'import math\nfn main()->int{const raw:str = "10"\nreturn math.combine(3,raw.move(),2)}'),
        ('fn combine(a:str,b:str)->int{return a.to_int()+b.to_int()}\n',
         'import math\nfn main()->int{var raw:str = "40"\nreturn math.combine(raw.move(),"2")}'),
    )
    for case_number, (exported, caller) in enumerate(move_module_cases):
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text(caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic and ".clone()" not in generated, (
            caller, code, generated, diagnostic)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, "42\n", ""), caller
        for mode in ("build", "pack"):
            exe = root / f"move-module-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", exe) == (0, "", ""), caller
            assert invoke(exe) == (42, "", ""), caller

    move_module_rejections = (
        ('fn decode(text:str)->int{return text.to_int()}',
         'var raw:str = "42"\nreturn math.decode(raw.move())+raw.to_int()'),
        ('fn combine(a:str,b:str)->int{return a.to_int()+b.to_int()}',
         'var raw:str = "42"\nreturn math.combine(raw.move(),raw.move())'),
        ('fn decode(text:int)->int{return text}',
         'var raw:str = "42"\nreturn math.decode(raw.move())'),
        ('fn _decode(text:str)->int{return text.to_int()}',
         'var raw:str = "42"\nreturn math._decode(raw.move())'),
        ('fn decode(text:str)->int{return text.to_int()}',
         'var raw:str = "42"\nreturn math.decode(raw.move(),1)'),
    )
    for exported, body in move_module_rejections:
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text('import math\nfn main()->int{\n'+body+'\n}', encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (body, failures)
        assert invoke(next_stage, "check", entry_module)[0] == 1, body

    # 終端 if 只有一臂移交，仍由分支資源合流守門拒絕。
    module.write_text('fn decode(text:str)->int{return text.to_int()}', encoding="utf-8")
    entry_module.write_text(
        'import math\nfn main()->int{var raw:str = "42"\n'
        'if (1 == 1){return math.decode(raw.move())}else{return 0}}', encoding="utf-8")
    for cli in (seed, stage, next_stage):
        code, generated, diagnostic = invoke(cli, "bootstrap-project", entry_module)
        assert code == 1 and not generated and "資源狀態無法安全合流" in diagnostic, (
            code, generated, diagnostic)

    # while 條件移交無法在條件為 false 時重建，本體移交則必須在
    # 每輪出口前重建；這些既有未重建案例仍於靜態階段拒絕。
    for body in (
        'while (math.decode(raw.move()) != 0){math.noop()}\nreturn 0',
        'while (1 != 0){math.decode(raw.move())}\nreturn 0',
        'while (1 != 0){local(raw.move())}\nreturn 0',
        'while (1 != 0){local(identity(raw.move()))}\nreturn 0',
    ):
        module.write_text(
            'fn decode(text:str)->int{return text.to_int()}\nfn noop()->int{return 0}',
            encoding="utf-8")
        entry_module.write_text(
            'import math\nfn main()->int{var raw:str = "42"\n'+body+'}\n'
            'fn local(text:str)->int{return text.to_int()}\n'
            'fn identity(text:str)->str{return text.move()}', encoding="utf-8")
        for cli in (seed, stage, next_stage):
            code, generated, diagnostic = invoke(cli, "bootstrap-project", entry_module)
            assert code == 1 and not generated and "while 每輪" in diagnostic, (
                body, code, generated, diagnostic)

    # 正常離開迴圈後，直線移交仍合法；不可把守門狀態洩漏到後續語句。
    entry_module.write_text(
        'import math\nfn main()->int{var raw:str = "42"\n'
        'while (0 != 0){math.noop()}\nreturn math.decode(raw.move())}', encoding="utf-8")
    generations = [invoke(cli, "bootstrap-project", entry_module)
                   for cli in (seed, stage, next_stage)]
    assert generations[0] == generations[1] == generations[2]
    code, generated, diagnostic = generations[2]
    assert code == 0 and not diagnostic, (code, generated, diagnostic)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")

    # 限定 str 返回直接取得所有權，沿用逐項實參暫存與靜態簽章核對。
    str_module_return_cases = (
        ('fn make()->str{return "42"}',
         'fn main()->int{var text:str = math.make()\nreturn text.to_int()}'),
        ('fn make()->str{return "42"}',
         'fn main()->int{const text:str = math.make()\nreturn text.to_int()}'),
        ('fn identity(text:str)->str{return text.move()}',
         'fn main()->int{var raw:str = "42"\nconst text:str = math.identity(raw.move())\nreturn text.to_int()}'),
        ('fn identity(text:str)->str{return text.move()}',
         'fn main()->int{var text:str = "0"\ntext = math.identity("42")\nreturn text.to_int()}'),
        ('fn identity(text:str)->str{return text.move()}',
         'fn main()->int{var text:str = "42"\ntext = math.identity(text.move())\nreturn text.to_int()}'),
        ('fn make(n:int,text:str)->str{return text.move()}',
         'fn main()->int{const text:str = relay()\nreturn text.to_int()}\n'
         'fn relay()->str{return math.make(1,"42")}'),
        ('fn make()->str{return "海龜"}',
         'fn main()->int{const text:str = math.make()\nreturn len(text)+40}'),
    )
    for case_number, (exported, caller) in enumerate(str_module_return_cases):
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic and ".clone()" not in generated, (
            caller, code, generated, diagnostic)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (caller, invoke(native))
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, "42\n", ""), caller
        for mode in ("build", "pack"):
            exe = root / f"str-return-module-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", exe) == (0, "", ""), caller
            assert invoke(exe) == (42, "", ""), caller

    str_module_return_rejections = (
        ('fn make()->int{return 42}',
         'var text:str = math.make()\nreturn 0'),
        ('fn _make()->str{return "42"}',
         'var text:str = math._make()\nreturn 0'),
        ('fn make()->str{return "42"}',
         'var text:str = math.unknown()\nreturn 0'),
        ('fn make(n:int)->str{return "42"}',
         'var text:str = math.make("42")\nreturn 0'),
        ('fn make(n:int)->str{return "42"}',
         'var text:str = math.make()\nreturn 0'),
        ('fn identity(text:str)->str{return text.move()}',
         'var raw:str = "42"\nconst text:str = math.identity(raw.move())\nreturn raw.to_int()'),
        ('fn identity(a:str,b:str)->str{return a.move()}',
         'var raw:str = "42"\nconst text:str = math.identity(raw.move(),raw.move())\nreturn 0'),
        ('fn make()->str{return "42"}',
         'const text:str = "0"\ntext = math.make()\nreturn 0'),
    )
    for exported, body in str_module_return_rejections:
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text('import math\nfn main()->int{\n'+body+'\n}', encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (body, failures)
        assert invoke(next_stage, "check", entry_module)[0] == 1, body

    # 巢狀結果使用完整模組限定簽章；實參先逐項暫存，不重複借用 Machine。
    qualified_nested_cases = (
        ('fn make()->str{return "42"}\nfn decode(text:str)->int{return text.to_int()}',
         'fn main()->int{return math.decode(math.make())}'),
        ('fn make()->str{return "42"}',
         'fn main()->int{return decode(math.make())}\nfn decode(text:str)->int{return text.to_int()}'),
        ('fn decode(text:str)->int{return text.to_int()}',
         'fn main()->int{return math.decode(make())}\nfn make()->str{return "42"}'),
        ('fn number()->int{return 40}\nfn make()->str{return "2"}',
         'fn main()->int{return combine(math.number(),math.make())}\n'
         'fn combine(n:int,text:str)->int{return n+text.to_int()}'),
        ('fn identity(text:str)->str{return text.move()}\nfn decode(text:str)->int{return text.to_int()}',
         'fn main()->int{var raw:str = "42"\nreturn math.decode(math.identity(raw.move()))}'),
        ('fn make()->str{return "42"}\nfn identity(text:str)->str{return text.move()}',
         'fn main()->int{const text:str = math.identity(math.make())\nreturn text.to_int()}'),
        ('fn make()->str{return "42"}\nfn identity(text:str)->str{return text.move()}',
         'fn main()->int{const text:str = relay()\nreturn text.to_int()}\n'
         'fn relay()->str{return math.identity(math.make())}'),
        ('fn make()->str{return "2"}\nfn combine(a:str,b:str)->int{return a.to_int()+b.to_int()}',
         'fn main()->int{return math.combine("40",math.make())}'),
    )
    for case_number, (exported, caller) in enumerate(qualified_nested_cases):
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic and "__voiles_str_arg_" in generated, (
            caller, code, generated, diagnostic)
        assert ".clone()" not in generated, caller
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, "42\n", ""), caller
        for mode in ("build", "pack"):
            exe = root / f"qualified-nested-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", exe) == (0, "", ""), caller
            assert invoke(exe) == (42, "", ""), caller

    qualified_nested_rejections = (
        ('fn make()->int{return 42}\nfn decode(text:str)->int{return text.to_int()}',
         'return math.decode(math.make())'),
        ('fn make()->str{return "42"}\nfn decode(n:int)->int{return n}',
         'return math.decode(math.make())'),
        ('fn _make()->str{return "42"}\nfn decode(text:str)->int{return text.to_int()}',
         'return math.decode(math._make())'),
        ('fn make()->str{return "42"}\nfn decode(text:str)->int{return text.to_int()}',
         'return math.decode(math.make(1))'),
        ('fn decode(text:str)->int{return text.to_int()}',
         'return math.decode(math.missing())'),
        ('fn identity(text:str)->str{return text.move()}\nfn decode(text:str)->int{return text.to_int()}',
         'var raw:str = "42"\nvar n:int = math.decode(math.identity(raw.move()))\nreturn raw.to_int()'),
        ('fn identity(text:str)->str{return text.move()}\nfn combine(a:str,b:str)->int{return a.to_int()+b.to_int()}',
         'var raw:str = "42"\nreturn math.combine(math.identity(raw.move()),raw.move())'),
    )
    for exported, body in qualified_nested_rejections:
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text('import math\nfn main()->int{\n'+body+'\n}', encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (body, failures)
        assert invoke(next_stage, "check", entry_module)[0] == 1, body

    # 具名實參按書寫序求值，只有呼叫的暫存槽依正式參數順序排列。
    named_cases = (
        ('fn combine(a:int,b:int)->int{return a*10+b}',
         'fn main()->int{return math.combine(b=2,a=4)}'),
        ('fn combine(a:int,b:int)->int{return a*10+b}',
         'fn main()->int{return local(b=2,a=4)}\nfn local(a:int,b:int)->int{return a*10+b}'),
        ('fn combine(a:int,text:str)->int{return a+text.to_int()}',
         'fn main()->int{var raw:str = "2"\nreturn math.combine(text=raw.move(),a=40)}'),
        ('fn choose(n:int,text:str)->str{return text.move()}',
         'fn main()->int{const text:str = math.choose(text="42",n=0)\nreturn text.to_int()}'),
        ('fn make()->str{return "2"}\nfn combine(a:int,text:str)->int{return a+text.to_int()}',
         'fn main()->int{return math.combine(text=math.make(),a=40)}'),
        ('fn combine(a:int,b:int)->int{return a*10+b}',
         'fn main()->int{return math.combine(b=2,a=local(y=1,x=3))}\n'
         'fn local(x:int,y:int)->int{return x+y}'),
    )
    for case_number, (exported, caller) in enumerate(named_cases):
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic and ".clone()" not in generated, (
            caller, code, generated, diagnostic)
        assert ("__voiles_str_arg_1_1, __voiles_str_arg_1_0" in generated
                or "__voiles_str_arg_1_1, &__voiles_str_arg_1_0" in generated), generated
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, "42\n", ""), caller
        for mode in ("build", "pack"):
            exe = root / f"named-module-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", exe) == (0, "", ""), caller
            assert invoke(exe) == (42, "", ""), caller

    named_rejections = (
        ('fn combine(a:int,b:int)->int{return a*10+b}', 'return math.combine(b=2,b=4)'),
        ('fn combine(a:int,b:int)->int{return a*10+b}', 'return math.combine(b=2,c=4)'),
        ('fn combine(a:int,b:int)->int{return a*10+b}', 'return math.combine(b=2)'),
        ('fn combine(a:int,b:int)->int{return a*10+b}', 'return math.combine(b=2,a="4")'),
        ('fn _combine(a:int,b:int)->int{return a*10+b}', 'return math._combine(b=2,a=4)'),
        ('fn combine(a:str,b:str)->int{return a.to_int()+b.to_int()}',
         'var raw:str = "42"\nreturn math.combine(b=raw.move(),a=raw.move())'),
        ('fn combine(a:int,text:str)->int{return a+text.to_int()}',
         'var raw:str = "2"\nvar n:int = math.combine(text=raw.move(),a=40)\nreturn raw.to_int()'),
    )
    for exported, body in named_rejections:
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text('import math\nfn main()->int{\n'+body+'\n}', encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (body, failures)
        assert invoke(next_stage, "check", entry_module)[0] == 1, body

    # 型別化實參保留 checked 算術、左結合、乘除優先及來源序。
    arithmetic_cases = (
        ('fn combine(a:int,b:int)->int{return a*10+b}',
         'fn main()->int{return math.combine(b=(8-2)/3,a=1+3)}'),
        ('fn combine(a:int,b:int)->int{return a*10+b}',
         'fn main()->int{return math.combine(b=10-5-3,a=2*3-2)}'),
        ('fn number()->int{return 20}\nfn identity(n:int)->int{return n}',
         'fn main()->int{return math.identity(math.number()*2+2)}'),
        ('fn number()->int{return 20}\nfn identity(n:int)->int{return n}',
         'fn main()->int{return math.identity((math.number()+1)*2)}'),
        ('fn combine(a:int,text:str)->int{return a+text.to_int()}',
         'fn main()->int{const raw:str = "2"\nreturn math.combine(text=raw.move(),a=2*20)}'),
        ('fn choose(n:int,text:str)->str{return text.move()}',
         'fn main()->int{const raw:str = math.choose(text="42",n=(1+2)*3)\nreturn raw.to_int()}'),
        ('fn number()->int{return 20}\nfn identity(n:int)->int{return n}',
         'fn main()->int{const text:str = "2"\nreturn math.identity(n=math.number()*2+text.to_int())}'),
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{const text:str = "ab"\nreturn math.identity(n=len(text)+40)}'),
    )
    for case_number, (exported, caller) in enumerate(arithmetic_cases):
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic and ".clone()" not in generated, (
            caller, code, generated, diagnostic)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, "42\n", ""), caller
        for mode in ("build", "pack"):
            exe = root / f"typed-arithmetic-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", exe) == (0, "", ""), caller
            assert invoke(exe) == (42, "", ""), caller

    arithmetic_rejections = (
        ('fn identity(n:int)->int{return n}', 'return math.identity(n="2"+40)'),
        ('fn make()->str{return "2"}\nfn identity(n:int)->int{return n}',
         'return math.identity(n=math.make()+40)'),
        ('fn make()->str{return "2"}\nfn identity(n:int)->int{return n}',
         'return math.identity(n=40+math.make())'),
        ('fn identity(n:int)->int{return n}',
         'var raw:str = "42"\nreturn math.identity(n=raw.move()+1)'),
        ('fn combine(a:int,text:str)->int{return a+text.to_int()}',
         'var raw:str = "2"\nreturn math.combine(text=raw.move(),a=raw.to_int()+40)'),
    )
    for exported, body in arithmetic_rejections:
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text('import math\nfn main()->int{\n'+body+'\n}', encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (body, failures)
        assert invoke(next_stage, "check", entry_module)[0] == 1, body

    # 溢位與除零必須是真執行期失敗，不能產出 wrapping 值。
    module.write_text('fn identity(n:int)->int{return n}', encoding="utf-8")
    for expression in ("9223372036854775807+1", "42/0"):
        entry_module.write_text(
            'import math\nfn main()->int{return math.identity(n='+expression+')}',
            encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2]
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic, (expression, code, diagnostic)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(match v_main(&mut Machine,0){Err(Fault::Overflow)=>73,_=>1})}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (73, "", ""), expression

    # 型別化欄位讀取與正式具名尾逗號使用同一個來源序暫存。
    read_cases = (
        ('fn identity(n:int)->int{return n}',
         'struct Box{var value:int = 40}\nfn main()->int{var b:Box = Box()\nreturn math.identity(n=b.value+2)}'),
        ('fn identity(n:int)->int{return n}',
         'struct Box{var value:int = 42}\nfn main()->int{var b:Box = Box()\nreturn local(n=b.value,)}\n'
         'fn local(n:int)->int{return n}'),
        ('fn combine(a:int,b:int)->int{return a*10+b}',
         'fn main()->int{return math.combine(b=2,a=4,)}'),
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{return math.identity(n=local(n=42,),)}\nfn local(n:int)->int{return n}'),
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{var xs:list[int] = [1,2]\nreturn math.identity(n=len(xs)+40,)}'),
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{var entries:dict{str,int} = {"甲":1,"乙":2}\nreturn math.identity(n=len(entries)+40,)}'),
        ('fn combine(n:int,text:str)->int{return n+text.to_int()}',
         'fn main()->int{var raw:str = "21"\nreturn math.combine(n=raw.to_int(),text=raw.move(),)}'),
    )
    for case_number, (exported, caller) in enumerate(read_cases):
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic, (caller, code, generated, diagnostic)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, "42\n", ""), caller
        for mode in ("build", "pack"):
            exe = root / f"typed-read-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", exe) == (0, "", ""), caller
            assert invoke(exe) == (42, "", ""), caller

    read_rejections = (
        ('fn identity(n:int)->int{return n}',
         'struct Box{var value:int = 42}\nfn main()->int{var b:Box = Box()\nreturn math.identity(n=b.missing,)}'),
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{var x:int = 42\nreturn math.identity(n=x.value,)}'),
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{return math.identity(n=42,,)}'),
        ('fn combine(a:int,b:int)->int{return a+b}',
         'fn main()->int{return math.combine(a=21,a=21,)}'),
        ('fn combine(n:int,text:str)->int{return n+text.to_int()}',
         'fn main()->int{var raw:str = "21"\nreturn math.combine(text=raw.move(),n=raw.to_int(),)}'),
    )
    for exported, caller in read_rejections:
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        assert invoke(next_stage, "check", entry_module)[0] == 1, caller

    # 容器修改依來源序完成，之後才依具名槽順序執行外層呼叫。
    container_argument_cases = (
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{var xs:list[int] = [42]\nreturn math.identity(n=xs.pop())}'),
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{var xs:list[int] = [40]\nreturn math.identity(n=xs.append(2)+40)}'),
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{var entries:dict{str,int} = {"甲":1}\nreturn math.identity(n=entries.set("乙",2)+40)}'),
        ('fn combine(a:int,b:int)->int{return a*10+b}',
         'fn main()->int{var xs:list[int] = [4,2]\nreturn math.combine(b=xs.pop(),a=xs.pop())}'),
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{var xs:list[int] = [42]\nreturn math.identity(xs.pop())}'),
        ('fn number()->int{return 2}\nfn identity(n:int)->int{return n}',
         'fn main()->int{var xs:list[int] = [40]\nreturn math.identity(n=xs.append(math.number())+40)}'),
        ('fn combine(a:int,b:int)->int{return a+b}',
         'fn main()->int{var xs:list[int] = [1]\nreturn math.combine(a=xs.append(40),b=xs.pop())}'),
    )
    for case_number, (exported, caller) in enumerate(container_argument_cases):
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic, (caller, code, generated, diagnostic)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, "42\n", ""), caller
        for mode in ("build", "pack"):
            exe = root / f"typed-container-argument-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", exe) == (0, "", ""), caller
            assert invoke(exe) == (42, "", ""), caller

    module.write_text('fn identity(n:int)->int{return n}', encoding="utf-8")
    container_argument_rejections = (
        'var x:int = 42\nreturn math.identity(n=x.pop())',
        'var xs:list[int] = [1]\nreturn math.identity(n=xs.append("2"))',
        'var entries:dict{str,int} = {}\nreturn math.identity(n=entries.set(1,2))',
        'var xs:list[int] = [42]\nwith xs[0] as item {return math.identity(n=xs.pop())}',
        'var xs:list[int] = [42]\nwith xs[0] as item {return math.identity(n=xs.append(2))}',
        'var entries:dict{str,int} = {"甲":42}\nwith entries["甲"] as item {return math.identity(n=entries.set("乙",2))}',
    )
    for body in container_argument_rejections:
        entry_module.write_text('import math\nfn main()->int{\n'+body+'\n}', encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (body, failures)
        assert invoke(next_stage, "check", entry_module)[0] == 1, body

    # Private bootstrap keeps a conservative pending mutation frame restriction.
    entry_module.write_text(
        'import math\nfn main()->int{var xs:list[int] = [42]\nreturn math.identity(n=xs.append(xs.pop()))}',
        encoding="utf-8")
    for cli in (seed, stage, next_stage):
        code, generated, diagnostic = invoke(cli, "bootstrap-project", entry_module)
        assert code == 1 and not generated and "巢狀容器修改" in diagnostic, (code, generated, diagnostic)

    # int 區域值在 initializer 完成後才發布，const 不可覆寫。
    int_local_cases = (
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{var n:int = 40\nreturn n+2}'),
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{const n:int = (8-2)*7\nreturn n}'),
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{var n:int = math.identity(n=40)\nconst m:int = n+2\nreturn m}'),
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{var n:int = 40\nn = n+2\nreturn n}'),
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{var n:int = 0\nif (1 == 1){n = 42}else{n = 1}\nreturn n}'),
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{if (1 == 1){const n:int = 42\nreturn n}else{const n:int = 0\nreturn n}}'),
        ('fn identity(n:int)->int{return n}',
         'fn main()->int{var entries:dict{str,int} = {"甲":1}\nvar n:int = math.identity(n=entries.set("甲",42))\n'
         'with entries["甲"] as item {return item}\n}'),
        ('fn decode(text:str)->int{return text.to_int()}',
         'fn main()->int{var text:str = "42"\nconst n:int = math.decode(text.move())\nreturn n}'),
    )
    for case_number, (exported, caller) in enumerate(int_local_cases):
        module.write_text(exported, encoding="utf-8")
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic, (caller, code, generated, diagnostic)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, "42\n", ""), caller
        for mode in ("build", "pack"):
            exe = root / f"int-local-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", exe) == (0, "", ""), caller
            assert invoke(exe) == (42, "", ""), caller

    # var int 延後初始化：RHS 完整成功後才提交可讀狀態。
    definite_init_cases = (
        'fn main()->int{var n:int\nn = 42\nreturn n}',
        'fn main()->int{const source:int = 42\nvar n:int\nn = source\nreturn n}',
        'fn main()->int{return initialized(42)}\nfn initialized(source:int)->int{var n:int\nn = source\nreturn n}',
        'fn main()->int{var n:int\nn = (20*2)+2\nreturn n}',
        'fn main()->int{var n:int\nn = add(40,2)\nreturn n}\nfn add(a:int,b:int)->int{return a+b}',
        'fn main()->int{var n:int\nif (1 == 1){n = 40+2}else{n = 0}\nreturn n}',
        'fn main()->int{var n:int\nif (0 == 1){n = 0}else{n = 42}\nreturn n}',
        'fn main()->int{var n:int = 0\nwhile (n < 42){var step:int\nstep = 1+1\nn = n+step}\nreturn n}',
        'fn main()->int{var xs:list[int] = [40]\nwith xs[0] as item {var delta:int\ndelta = add(1,1)\nreturn item+delta}}\nfn add(a:int,b:int)->int{return a+b}',
    )
    module.write_text('fn identity(n:int)->int{return n}', encoding="utf-8")
    for case_number, caller in enumerate(definite_init_cases):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic and "let mut v_" in generated, (caller, code, generated, diagnostic)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, "42\n", ""), caller
        for mode in ("build", "pack"):
            exe = root / f"definite-init-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", exe) == (0, "", ""), caller
            assert invoke(exe) == (42, "", ""), caller

    definite_init_rejections = (
        'fn main()->int{var n:int\nreturn n}',
        'fn main()->int{var n:int\nn = n\nreturn n}',
        'fn main()->int{var n:int\nn = n+1\nreturn n}',
        'fn main()->int{var n:int\nn = identity(n)\nreturn n}\nfn identity(value:int)->int{return value}',
        'fn main()->int{var n:int\nif (1 == 1){n = 42}else{const other:int = 0}\nreturn n}',
        'fn main()->int{var n:int\nwhile (0 != 0){n = 42}\nreturn n}',
        'fn main()->int{const n:int\nreturn 42}',
    )
    for case_number, caller in enumerate(definite_init_rejections):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        for mode in ("check", "run", "build", "pack"):
            output = root / f"definite-init-rejected-{case_number}-{mode}"
            result = invoke(next_stage, mode, entry_module, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, entry_module)
            assert result[0] == 1, (caller, mode, result)

    # match 確定初始化：窮盡的所有可達 case 都完成首次賦值才可帶出。
    match_definite_init_cases = (
        ('fn main()->int{var n:int\nmatch(2){case 1{n = 0}case _{n = 40+2}}\nreturn n}', 42),
        ('fn main()->int{var n:int\nmatch(true){case false{n = 0}case true{n = 42}}\nreturn n}', 42),
        ('fn main()->int{var n:int\nmatch(1){case 1{var source:int\nsource = 42\nn = source}'
         'case _{n = 0}}\nreturn n}', 42),
    )
    for case_number, (caller, expected) in enumerate(match_definite_init_cases):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic and "match " in generated, (caller, generations[2])
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (expected, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, f"{expected}\n", ""), caller
        for mode in ("build", "pack"):
            output = root / f"match-definite-init-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", output) == (0, "", ""), caller
            assert invoke(output) == (expected, "", ""), caller

    match_definite_init_rejections = (
        'fn main()->int{var n:int\nmatch(1){case 1{n = 42}}\nreturn n}',
        'fn main()->int{var n:int\nmatch(true){case true{n = 42}}\nreturn n}',
        'fn main()->int{var n:int\nmatch(1){case 1{n = 42}case _{const other:int = 0}}\nreturn n}',
        'fn main()->int{var n:int\nmatch(1){case 1{return n}case _{return 0}}}',
    )
    for case_number, caller in enumerate(match_definite_init_rejections):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        for mode in ("check", "run", "build", "pack"):
            output = root / f"match-definite-init-rejected-{case_number}-{mode}"
            result = invoke(next_stage, mode, entry_module, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, entry_module)
            assert result[0] == 1, (caller, mode, result)

    # try／except 確定初始化：兩條可達路徑各自建立局部槽，安全合流後才提交外層值。
    try_definite_init_cases = (
        ('fn main()->int{var n:int\ntry{var probe:int = 40+2\nn = probe}'
         'except EvaluationError{n = 0}\nreturn n}', 42),
        ('fn main()->int{var n:int\ntry{var probe:int = 1/0\nn = 0}'
         'except EvaluationError{n = 42}\nreturn n}', 42),
        ('fn main()->int{var n:int\ntry{var probe:int = 1/0\nn = 0}'
         'except EvaluationError as message{n = len(message)+38}\nreturn n}', 42),
        ('fn main()->int{var a:int\nvar b:int\ntry{a = 40\nb = 2}'
         'except EvaluationError{a = 0\nb = 42}\nreturn a+b}', 42),
    )
    for case_number, (caller, expected) in enumerate(try_definite_init_cases):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert (code == 0 and not diagnostic and "__voiles_try_values_" in generated
                and "Err(Fault::Overflow)" in generated), (caller, generations[2])
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (expected, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, f"{expected}\n", ""), caller
        for mode in ("build", "pack"):
            output = root / f"try-definite-init-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", output) == (0, "", ""), caller
            assert invoke(output) == (expected, "", ""), caller

    try_definite_init_rejections = (
        ('fn main()->int{var n:int\ntry{n = 42}except EvaluationError{const other:int = 0}'
         '\nreturn n}'),
        ('fn main()->int{var n:int\ntry{const other:int = 0}except EvaluationError{n = 42}'
         '\nreturn n}'),
        ('fn main()->int{var n:int\ntry{n = 42\nvar probe:int = 1/0}'
         'except EvaluationError{n = n+1}\nreturn n}'),
    )
    for case_number, caller in enumerate(try_definite_init_rejections):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        for mode in ("check", "run", "build", "pack"):
            output = root / f"try-definite-init-rejected-{case_number}-{mode}"
            result = invoke(next_stage, mode, entry_module, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, entry_module)
            assert result[0] == 1, (caller, mode, result)

    # try 保護臂仍可能在任意受檢運算失敗，故不允許移交外層字串；
    # except 處理臂已位於捕捉後，可在同臂移交並於合流前重建。
    except_string_move_cases = (
        ('fn main()->int{var item:str = "42"\ntry{var probe:int = 1}'
         'except EvaluationError{var taken:str = item.move()\nitem = "0"}\n'
         'return item.to_int()}', 42),
        ('fn main()->int{var item:str = "0"\ntry{var probe:int = 1/0}'
         'except EvaluationError{var taken:str = item.move()\nitem = "42"}\n'
         'return item.to_int()}', 42),
        ('fn consume(text:str)->int{return len(text)}\nfn main()->int{'
         'var item:str = "A"\nvar size:int = 0\ntry{var probe:int = 1/0}'
         'except EvaluationError{size = consume(item.move())\nitem = "40"}\n'
         'return item.to_int()+size+1}', 42),
        ('fn main()->int{var first:str = "0"\nvar second:str = "0"\n'
         'try{var probe:int = 1/0}except EvaluationError as message{'
         'var old_first:str = first.move()\nfirst = "40"\n'
         'var old_second:str = second.move()\nsecond = "2"\n'
         'var message_size:int = len(message)}\nreturn first.to_int()+second.to_int()}', 42),
    )
    for case_number, (caller, expected) in enumerate(except_string_move_cases):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert (code == 0 and not diagnostic and "Err(Fault::Overflow)" in generated
                and ".clone()" not in generated), (caller, generations[2])
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (expected, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, f"{expected}\n", ""), caller
        for mode in ("build", "pack"):
            output = root / f"except-string-move-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", output) == (0, "", ""), caller
            assert invoke(output) == (expected, "", ""), caller

    except_string_move_rejections = (
        # 保護臂可能於重建前故障，維持保守禁止。
        ('fn main()->int{var item:str = "42"\ntry{var taken:str = item.move()\n'
         'item = "42"\nvar probe:int = 1/0}except EvaluationError{item = "42"}\n'
         'return item.to_int()}'),
        # 處理臂移交後未重建，或離開 try 後才重建，都不能安全合流。
        ('fn main()->int{var item:str = "42"\ntry{var probe:int = 1/0}'
         'except EvaluationError{var taken:str = item.move()}\nreturn 0}'),
        ('fn main()->int{var item:str = "42"\ntry{var probe:int = 1/0}'
         'except EvaluationError{var taken:str = item.move()}\nitem = "42"\n'
         'return item.to_int()}'),
        # 重建前不可讀取；const 擁有者也無法在處理臂重新初始化。
        ('fn main()->int{var item:str = "42"\ntry{var probe:int = 1/0}'
         'except EvaluationError{var taken:str = item.move()\n'
         'var value:int = item.to_int()\nitem = "42"}\nreturn item.to_int()}'),
        ('fn main()->int{const item:str = "42"\ntry{var probe:int = 1/0}'
         'except EvaluationError{var taken:str = item.move()}\nreturn 0}'),
    )
    for case_number, caller in enumerate(except_string_move_rejections):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        for mode in ("check", "run", "build", "pack"):
            output = root / f"except-string-move-rejected-{case_number}-{mode}"
            result = invoke(next_stage, mode, entry_module, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, entry_module)
            assert result[0] == 1, (caller, mode, result)

    # 可續行 try 的保護臂可以安全移交該臂內新建的字串：來源與接收者
    # 都不逃逸，正常與故障出口分別由詞彙 RAII 及例外清理表釋放。
    # 進入 try 前已存在的外層擁有者仍維持保守禁止。
    protected_local_string_move_cases = (
        ('fn main()->int{try{var local:str = "42"\n'
         'var taken:str = local.move()\nvar answer:int = taken.to_int()}'
         'except TypeConversationError{var fallback:int = 0}\nreturn 42}', 42),
        ('fn main()->int{try{const local:str = "四十二"\n'
         'const taken:str = local.move()\nvar size:int = len(taken)}'
         'except EvaluationError{var fallback:int = 0}\nreturn 42}', 42),
        ('fn consume(text:str)->int{return len(text)}\nfn main()->int{var result:int\n'
         'try{var local:str = "A"\nresult = consume(local.move())}'
         'except EvaluationError{result = 0}\nreturn result+41}', 42),
        ('fn main()->int{var result:int\ntry{var local:str = "A"\n'
         'var taken:str = local.move()\nvar probe:int = 1/0\nresult = 0}'
         'except EvaluationError{result = 42}\nreturn result}', 42),
        ('fn main()->int{try{var target:str = "0"\nvar local:str = "42"\n'
         'target = local.move()\nvar value:int = target.to_int()}'
         'except TypeConversationError{var fallback:int = 0}\nreturn 42}', 42),
    )
    for case_number, (caller, expected) in enumerate(protected_local_string_move_cases):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic and ".clone()" not in generated, (caller, generations[2])
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (expected, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, f"{expected}\n", ""), caller
        for mode in ("build", "pack"):
            output = root / f"try-protected-local-string-move-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", output) == (0, "", ""), caller
            assert invoke(output) == (expected, "", ""), caller

    protected_local_string_move_rejections = (
        # 來源在進入 try 前已存在，故障可能發生在移交後、重建前。
        ('fn main()->int{var text:str = "42"\ntry{var taken:str = text.move()\n'
         'text = "42"\nvar probe:int = 1/0}except EvaluationError{text = "42"}\n'
         'return text.to_int()}'),
        # 區域來源移交後也不能在同一保護臂再次移交。
        ('fn main()->int{try{var text:str = "42"\nvar first:str = text.move()\n'
         'var second:str = text.move()}except EvaluationError{var fallback:int = 0}\n'
         'return 42}'),
        # 移交後仍不得讀取原來源。
        ('fn main()->int{try{var text:str = "42"\nvar taken:str = text.move()\n'
         'var answer:int = text.to_int()}except TypeConversationError{var fallback:int = 0}\n'
         'return 42}'),
    )
    for case_number, caller in enumerate(protected_local_string_move_rejections):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        for mode in ("check", "run", "build", "pack"):
            output = root / f"try-protected-local-string-move-rejected-{case_number}-{mode}"
            result = invoke(next_stage, mode, entry_module, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, entry_module)
            assert result[0] == 1, (caller, mode, result)

    # 無後續語句的終端 try 兩臂都離開目前函式；臂內新建的字串可以
    # 移交並由返回或故障展開清理，但進入 try 前的外層持有者仍不得移交。
    terminal_try_local_string_move_cases = (
        ('fn main()->int{try{var local:str = "42"\nvar taken:str = local.move()\n'
         'return taken.to_int()}except TypeConversationError{return 0}}', 42),
        ('fn main()->int{try{const local:str = "四十二"\nconst taken:str = local.move()\n'
         'return len(taken)+39}except EvaluationError{return 0}}', 42),
        ('fn main()->int{try{var probe:int = 1/0\nreturn 0}'
         'except EvaluationError{var local:str = "42"\nvar taken:str = local.move()\n'
         'return taken.to_int()}}', 42),
        ('fn consume(text:str)->int{return len(text)}\nfn main()->int{try{return 1/0}'
         'except EvaluationError{var local:str = "A"\n'
         'return consume(local.move())+41}}', 42),
        ('fn main()->int{try{var local:str = "錯"\nvar taken:str = local.move()\n'
         'return taken.to_int()}except TypeConversationError{const fallback:str = "42"\n'
         'const answer:str = fallback.move()\nreturn answer.to_int()}}', 42),
    )
    for case_number, (caller, expected) in enumerate(terminal_try_local_string_move_cases):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic and ".clone()" not in generated, (caller, generations[2])
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (expected, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, f"{expected}\n", ""), caller
        for mode in ("build", "pack"):
            output = root / f"terminal-try-local-string-move-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", output) == (0, "", ""), caller
            assert invoke(output) == (expected, "", ""), caller

    terminal_try_local_string_move_rejections = (
        # 保護臂與處理臂都不能消耗進入 try 前已存在的外層持有者。
        ('fn main()->int{var text:str = "42"\ntry{var taken:str = text.move()\n'
         'return taken.to_int()}except TypeConversationError{return 0}}'),
        ('fn main()->int{var text:str = "42"\ntry{return 1/0}'
         'except EvaluationError{var taken:str = text.move()\nreturn len(taken)}}'),
        # 區域來源移後不可讀取或重複移交。
        ('fn main()->int{try{var text:str = "42"\nvar taken:str = text.move()\n'
         'return text.to_int()}except TypeConversationError{return 0}}'),
        ('fn main()->int{try{var text:str = "42"\nvar first:str = text.move()\n'
         'var second:str = text.move()\nreturn len(first)}except EvaluationError{return 0}}'),
    )
    for case_number, caller in enumerate(terminal_try_local_string_move_rejections):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        for mode in ("check", "run", "build", "pack"):
            output = root / f"terminal-try-local-string-move-rejected-{case_number}-{mode}"
            result = invoke(next_stage, mode, entry_module, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, entry_module)
            assert result[0] == 1, (caller, mode, result)

    # 第一批直接 str 借用接通 var／const 擁有者到 const 共享別名；別名可
    # 唯讀使用，詞彙作用域結束即歸還，來源不會被複製或轉成第二擁有者。
    shared_string_borrow_cases = (
        ('fn main()->int{const owner:str = "42"\n'
         'const alias:str = owner.borrow()\nreturn alias.to_int()}', 42),
        ('fn main()->int{const owner:str = "甲乙丙"\n'
         'const alias:str = owner.borrow()\nreturn len(alias)+39}', 42),
        ('fn main()->int{const owner:str = "21"\nconst first:str = owner.borrow()\n'
         'const second:str = owner.borrow()\nreturn first.to_int()+second.to_int()}', 42),
        ('fn read(text:str)->int{const alias:str = text.borrow()\nreturn alias.to_int()}\n'
         'fn main()->int{return read("42")}', 42),
        ('fn main()->int{var owner:str = "42"\n'
         'const alias:str = owner.borrow()\nreturn alias.to_int()}', 42),
    )
    for case_number, (caller, expected) in enumerate(shared_string_borrow_cases):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert (code == 0 and not diagnostic and ".clone()" not in generated
                and (".as_str()" in generated
                     or "let v_alias: &str = v_text;" in generated)), (caller, generations[2])
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (expected, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, f"{expected}\n", ""), caller
        for mode in ("build", "pack"):
            output = root / f"shared-string-borrow-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", output) == (0, "", ""), caller
            assert invoke(output) == (expected, "", ""), caller

    shared_string_borrow_rejections = (
        # 有效共享別名存活期間不能移交來源，別名本身也不是擁有者。
        ('fn main()->int{var owner:str = "42"\nconst alias:str = owner.borrow()\n'
         'var moved:str = owner.move()\nreturn len(alias)}'),
        ('fn main()->int{var owner:str = "42"\nconst alias:str = owner.borrow()\n'
         'var moved:str = alias.move()\nreturn len(moved)}'),
        # 已移交來源不能再建立借用。
        ('fn main()->int{var owner:str = "42"\nvar moved:str = owner.move()\n'
         'const alias:str = owner.borrow()\nreturn len(alias)}'),
    )
    for case_number, caller in enumerate(shared_string_borrow_rejections):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        for mode in ("check", "run", "build", "pack"):
            output = root / f"shared-string-borrow-rejected-{case_number}-{mode}"
            result = invoke(next_stage, mode, entry_module, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, entry_module)
            assert result[0] == 1, (caller, mode, result)

    exclusive_string_borrow_cases = (
        ('fn main()->int{var owner:str = "42"\n'
         'var alias:str = owner.borrow()\nreturn alias.to_int()}', 42),
        ('fn main()->int{var owner:str = "甲乙"\n'
         'var alias:str = owner.borrow()\nreturn len(alias)+40}', 42),
    )
    for case_number, (caller, expected) in enumerate(exclusive_string_borrow_cases):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert (code == 0 and not diagnostic and ".clone()" not in generated
                and ".as_mut_str()" in generated), (caller, generations[2])
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (expected, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, f"{expected}\n", ""), caller
        for mode in ("build", "pack"):
            output = root / f"exclusive-string-borrow-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", output) == (0, "", ""), caller
            assert invoke(output) == (expected, "", ""), caller

    exclusive_string_borrow_rejections = (
        # const 擁有者不能提供獨占借用。
        ('fn main()->int{const owner:str = "42"\n'
         'var alias:str = owner.borrow()\nreturn alias.to_int()}'),
        # 獨占借用與任何同源共享／獨占借用互斥。
        ('fn main()->int{var owner:str = "42"\nvar first:str = owner.borrow()\n'
         'var second:str = owner.borrow()\nreturn len(first)}'),
        ('fn main()->int{var owner:str = "42"\nvar exclusive:str = owner.borrow()\n'
         'const shared:str = owner.borrow()\nreturn len(exclusive)}'),
        ('fn main()->int{var owner:str = "42"\nconst shared:str = owner.borrow()\n'
         'var exclusive:str = owner.borrow()\nreturn len(shared)}'),
        # 有效獨占別名期間不能移交來源，別名本身亦非擁有者。
        ('fn main()->int{var owner:str = "42"\nvar alias:str = owner.borrow()\n'
         'var moved:str = owner.move()\nreturn len(alias)}'),
        ('fn main()->int{var owner:str = "42"\nvar alias:str = owner.borrow()\n'
         'var moved:str = alias.move()\nreturn len(moved)}'),
    )
    for case_number, caller in enumerate(exclusive_string_borrow_rejections):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        for mode in ("check", "run", "build", "pack"):
            output = root / f"exclusive-string-borrow-rejected-{case_number}-{mode}"
            result = invoke(next_stage, mode, entry_module, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, entry_module)
            assert result[0] == 1, (caller, mode, result)

    # VA15/P15.5：借用別名最後一次使用後，原持有者可再次提供借用；
    # 這不是 alias.borrow() 的重借用，也不能解除仍會再使用的有效別名。
    owner_reborrow_cases = (
        ('fn main()->int{var owner:str = "21"\nconst first:str = owner.borrow()\n'
         'var before:int = first.to_int()\nconst second:str = owner.borrow()\n'
         'return before+second.to_int()}', 42),
        ('fn main()->int{var owner:str = "21"\nvar first:str = owner.borrow()\n'
         'var before:int = first.to_int()\nvar second:str = owner.borrow()\n'
         'return before+second.to_int()}', 42),
        ('fn main()->int{var owner:str = "21"\nvar first:str = owner.borrow()\n'
         'var before:int = first.to_int()\nconst second:str = owner.borrow()\n'
         'return before+second.to_int()}', 42),
        ('fn main()->int{var owner:str = "21"\nconst first:str = owner.borrow()\n'
         'var before:int = first.to_int()\nvar second:str = owner.borrow()\n'
         'return before+second.to_int()}', 42),
    )
    for case_number, (caller, expected) in enumerate(owner_reborrow_cases):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert (code == 0 and not diagnostic and ".clone()" not in generated
                and ".borrow()" not in generated), (caller, generations[2])
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (expected, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, f"{expected}\n", ""), caller
        for mode in ("build", "pack"):
            output = root / f"owner-reborrow-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", output) == (0, "", ""), caller
            assert invoke(output) == (expected, "", ""), caller

    owner_reborrow_rejections = (
        # 正式 VB14 邊界：借用別名不能直接再次借用。
        ('fn main()->int{var owner:str = "42"\nconst alias:str = owner.borrow()\n'
         'const nested:str = alias.borrow()\nreturn nested.to_int()}'),
        # first 尚有未來使用，獨占借用仍不能與它重疊。
        ('fn main()->int{var owner:str = "21"\nconst first:str = owner.borrow()\n'
         'var second:str = owner.borrow()\nreturn first.to_int()+second.to_int()}'),
        # 最後使用點前亦不能移交原持有者。
        ('fn main()->int{var owner:str = "42"\nvar alias:str = owner.borrow()\n'
         'var moved:str = owner.move()\nreturn alias.to_int()}'),
    )
    for case_number, caller in enumerate(owner_reborrow_rejections):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        for mode in ("check", "run", "build", "pack"):
            output = root / f"owner-reborrow-rejected-{case_number}-{mode}"
            result = invoke(next_stage, mode, entry_module, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, entry_module)
            assert result[0] == 1, (caller, mode, result)

    # 同名別名有各自的詞彙生命週期；外層別名則可透過 while 回邊再次使用。
    branch = ('fn main()->int{var owner:str = "21"\nvar n:int = 0\n'
              'if (1 == FLAG){const alias:str = owner.borrow()\nn = alias.to_int()\n'
              'owner = "42"} else {const alias:str = owner.borrow()\nn = alias.to_int()}\n'
              'return owner.to_int()}')
    loop = ('fn main()->int{var owner:str = "20"\nconst alias:str = owner.borrow()\n'
            'var n:int = 0\nwhile (n < 2){var before:int = alias.to_int()\n'
            'owner = "21"\nn = n+1\nEXIT}\nreturn owner.to_int()}')
    for program, expected in [
        (branch.replace("FLAG", "1"), 42), (branch.replace("FLAG", "0"), 21),
        (branch.replace("FLAG", "1").replace('owner = "42"', 'owner = "42"\nn = alias.to_int()'), None),
        (loop.replace("EXIT", ""), None), (loop.replace("EXIT", "continue"), None),
        (loop.replace("EXIT", "break"), 21),
        (loop.replace("EXIT", "").replace('var before:int = alias.to_int()', 'while (n < 0){break}\nvar before:int = alias.to_int()'), None),
    ]:
        entry_module.write_text(program, encoding="utf-8")
        outputs = [invoke(cli, "bootstrap-project", entry_module) for cli in (seed, stage, next_stage)]
        assert outputs[0] == outputs[1] == outputs[2], (program, outputs)
        code, generated, error = outputs[0]
        if expected is None:
            assert code == 1 and not generated and "有效借用" in error, (program, outputs[0])
            continue
        assert code == 0 and not error, (program, outputs[0])
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (expected, "", ""), program

    # 原持有者只有在別名最後使用後才能覆寫；有效借用期間不得以
    # 字面值、函式結果或另一擁有者的 move 提前取代被借用的資源。
    borrowed_owner_reassignment_cases = (
        ('fn main()->int{var owner:str = ""\nconst alias:str = owner.borrow()\n'
         'var before:int = len(alias)\nowner = "42"\nreturn owner.to_int()+before}', 42),
        ('fn main()->int{var owner:str = ""\nvar alias:str = owner.borrow()\n'
         'var before:int = len(alias)\nowner = "42"\nreturn owner.to_int()+before}', 42),
        ('fn main()->int{var owner:str = ""\nconst alias:str = owner.borrow()\n'
         'var before:int = len(alias)\nvar incoming:str = "42"\n'
         'owner = incoming.move()\nreturn owner.to_int()+before}', 42),
    )
    for case_number, (caller, expected) in enumerate(borrowed_owner_reassignment_cases):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic and ".clone()" not in generated, (caller, generations[2])
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (expected, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, f"{expected}\n", ""), caller
        for mode in ("build", "pack"):
            output = root / f"borrowed-owner-reassignment-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", output) == (0, "", ""), caller
            assert invoke(output) == (expected, "", ""), caller

    borrowed_owner_reassignment_rejections = (
        ('fn main()->int{var owner:str = "0"\nconst alias:str = owner.borrow()\n'
         'owner = "42"\nreturn alias.to_int()}'),
        ('fn main()->int{var owner:str = "0"\nvar alias:str = owner.borrow()\n'
         'owner = "42"\nreturn alias.to_int()}'),
        ('fn main()->int{var owner:str = "0"\nconst alias:str = owner.borrow()\n'
         'var incoming:str = "42"\nowner = incoming.move()\nreturn alias.to_int()}'),
        ('fn make()->str{return "42"}\nfn main()->int{var owner:str = "0"\n'
         'var alias:str = owner.borrow()\nowner = make()\nreturn alias.to_int()}'),
    )
    for case_number, caller in enumerate(borrowed_owner_reassignment_rejections):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        for mode in ("check", "run", "build", "pack"):
            output = root / f"borrowed-owner-reassignment-rejected-{case_number}-{mode}"
            result = invoke(next_stage, mode, entry_module, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, entry_module)
            assert result[0] == 1, (caller, mode, result)

    # 正式 HC14-A 對共享與獨占採相同原來源封鎖：別名最後使用前
    # 不得繞過別名讀 owner；最後使用後由 NLL 恢復正常讀取。
    exclusive_borrow_owner_read_cases = (
        ('fn main()->int{var owner:str = "21"\nconst alias:str = owner.borrow()\n'
         'var observed:int = alias.to_int()\nreturn observed+owner.to_int()}', 42),
        ('fn main()->int{var owner:str = "42"\nvar alias:str = owner.borrow()\n'
         'var observed:int = alias.to_int()\nreturn owner.to_int()}', 42),
        ('fn main()->int{var owner:str = "甲乙"\nvar alias:str = owner.borrow()\n'
         'var observed:int = len(alias)\nreturn observed+len(owner)+38}', 42),
    )
    for case_number, (caller, expected) in enumerate(exclusive_borrow_owner_read_cases):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic and ".clone()" not in generated, (caller, generations[2])
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (expected, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, f"{expected}\n", ""), caller
        for mode in ("build", "pack"):
            output = root / f"exclusive-borrow-owner-read-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", output) == (0, "", ""), caller
            assert invoke(output) == (expected, "", ""), caller

    exclusive_borrow_owner_read_rejections = (
        ('fn main()->int{var owner:str = "42"\nconst alias:str = owner.borrow()\n'
         'var invalid:int = owner.to_int()\nreturn alias.to_int()}'),
        ('fn main()->int{var owner:str = "42"\nvar alias:str = owner.borrow()\n'
         'var invalid:int = owner.to_int()\nreturn alias.to_int()}'),
        ('fn main()->int{var owner:str = "甲乙"\nvar alias:str = owner.borrow()\n'
         'var invalid:int = len(owner)\nreturn len(alias)}'),
    )
    for case_number, caller in enumerate(exclusive_borrow_owner_read_rejections):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        for mode in ("check", "run", "build", "pack"):
            output = root / f"exclusive-borrow-owner-read-rejected-{case_number}-{mode}"
            result = invoke(next_stage, mode, entry_module, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, entry_module)
            assert result[0] == 1, (caller, mode, result)

    # VA15：別名最後使用後借用已歸還，原持有者可再次移交；若移交
    # 後仍會使用別名，最後使用點掃描必須保留借用並在生成前拒絕。
    borrowed_owner_move_after_release_cases = (
        ('fn main()->int{var owner:str = "42"\nconst alias:str = owner.borrow()\n'
         'var observed:int = alias.to_int()\nvar moved:str = owner.move()\n'
         'return moved.to_int()}', 42),
        ('fn main()->int{var owner:str = "42"\nvar alias:str = owner.borrow()\n'
         'var observed:int = alias.to_int()\nvar moved:str = owner.move()\n'
         'return moved.to_int()}', 42),
        ('fn main()->int{const owner:str = "42"\nconst alias:str = owner.borrow()\n'
         'var observed:int = len(alias)\nconst moved:str = owner.move()\n'
         'return moved.to_int()}', 42),
        ('fn consume(text:str)->int{return text.to_int()}\n'
         'fn main()->int{var owner:str = "42"\nconst alias:str = owner.borrow()\n'
         'var observed:int = len(alias)\nreturn consume(owner.move())}', 42),
    )
    for case_number, (caller, expected) in enumerate(borrowed_owner_move_after_release_cases):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic and ".clone()" not in generated, (caller, generations[2])
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (expected, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, f"{expected}\n", ""), caller
        for mode in ("build", "pack"):
            output = root / f"borrowed-owner-move-after-release-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", output) == (0, "", ""), caller
            assert invoke(output) == (expected, "", ""), caller

    borrowed_owner_move_before_release_rejections = (
        ('fn main()->int{var owner:str = "42"\nconst alias:str = owner.borrow()\n'
         'var moved:str = owner.move()\nreturn alias.to_int()}'),
        ('fn main()->int{var owner:str = "42"\nvar alias:str = owner.borrow()\n'
         'var moved:str = owner.move()\nreturn len(alias)}'),
        ('fn consume(text:str)->int{return text.to_int()}\n'
         'fn main()->int{var owner:str = "42"\nconst alias:str = owner.borrow()\n'
         'var result:int = consume(owner.move())\nreturn len(alias)+result}'),
    )
    for case_number, caller in enumerate(borrowed_owner_move_before_release_rejections):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        for mode in ("check", "run", "build", "pack"):
            output = root / f"borrowed-owner-move-before-release-rejected-{case_number}-{mode}"
            result = invoke(next_stage, mode, entry_module, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, entry_module)
            assert result[0] == 1, (caller, mode, result)

    # P15.6：唯讀 str 形參的正常 ABI 是暫時借用。形參本體明確
    # move 才改用擁有型 String；前向與跨模組呼叫都由完整簽章決定。
    default_parameter_borrow_cases = (
        ('fn observe(text:str)->int{return len(text)}\nfn main()->int{'
         'var owner:str = "40"\nreturn observe(owner)+owner.to_int()}', 42,
         'v_observe(s: &mut Machine, depth: usize, v_text: &str)'),
        ('fn twice(left:str,right:str)->int{return len(left)+len(right)}\n'
         'fn main()->int{var owner:str = "甲"\nreturn twice(owner,owner)+40}', 42,
         'v_twice(s: &mut Machine, depth: usize, v_left: &str, v_right: &str)'),
        ('fn main()->int{const owner:str = "甲"\nreturn twice(owner,owner)+40}\n'
         'fn twice(left:str,right:str)->int{return len(left)+len(right)}', 42,
         'v_twice(s: &mut Machine, depth: usize, v_left: &str, v_right: &str)'),
        ('fn observe(text:str)->int{return len(text)}\n'
         'fn main()->int{return observe("水母")+40}', 42,
         '&String::from("水母")'),
        ('fn observe(text:str)->int{return text.to_int()}\nfn main()->int{'
         'var owner:str = "42"\nreturn observe(owner.move())}', 42,
         '&{v_owner}'),
        ('fn take(text:str)->int{var owned:str = text.move()\nreturn owned.to_int()}\n'
         'fn main()->int{var owner:str = "42"\nreturn take(owner.move())}', 42,
         'v_take(s: &mut Machine, depth: usize, v_text: String)'),
    )
    for case_number, (program, expected, marker) in enumerate(default_parameter_borrow_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-compiler", source)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (program, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic and marker in generated, (program, generations[2])
        assert ".clone()" not in generated, generated
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (expected, "", ""), program
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public) == (0, "", ""), program
        assert invoke(next_stage, "run", public) == (0, f"{expected}\n", ""), program
        for mode in ("build", "pack"):
            output = root / f"default-parameter-borrow-{case_number}-{mode}"
            assert invoke(next_stage, mode, public, "-o", output) == (0, "", ""), program
            assert invoke(output) == (expected, "", ""), program

    module.write_text('fn observe(text:str)->int{return len(text)}', encoding="utf-8")
    module_parameter_borrow = ('import math\nfn main()->int{const owner:str = "甲乙"\n'
                               'return math.observe(owner)+40}')
    entry_module.write_text(module_parameter_borrow, encoding="utf-8")
    module_generations = [invoke(cli, "bootstrap-project", entry_module)
                          for cli in (seed, stage, next_stage)]
    assert module_generations[0] == module_generations[1] == module_generations[2]
    code, generated, diagnostic = module_generations[2]
    assert (code == 0 and not diagnostic
            and 'v_math_observe(s: &mut Machine, depth: usize, v_text: &str)' in generated
            and 'v_math_observe(s, depth + 1, &v_owner)' in generated
            and '.clone()' not in generated), module_generations[2]
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    assert invoke(next_stage, "check", entry_module) == (0, "", "")
    assert invoke(next_stage, "run", entry_module) == (0, "42\n", "")
    for mode in ("build", "pack"):
        output = root / f"module-parameter-borrow-{mode}"
        assert invoke(next_stage, mode, entry_module, "-o", output) == (0, "", "")
        assert invoke(output) == (42, "", "")

    default_parameter_borrow_rejections = (
        # 有效直接別名期間不可繞過別名把原持有者借給函式。
        ('fn observe(text:str)->int{return len(text)}\nfn main()->int{'
         'var owner:str = "甲"\nconst alias:str = owner.borrow()\n'
         'var value:int = observe(owner)\nreturn len(alias)+value}'),
        # 擁有型形參仍須由呼叫者明確移交。
        ('fn take(text:str)->int{var owned:str = text.move()\nreturn len(owned)}\n'
         'fn main()->int{var owner:str = "甲"\nreturn take(owner)}'),
    )
    for case_number, program in enumerate(default_parameter_borrow_rejections):
        source.write_text("import host\n" + program, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-compiler", source)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (program, failures)
        public.write_text(program, encoding="utf-8")
        for mode in ("check", "run", "build", "pack"):
            output = root / f"default-parameter-borrow-rejected-{case_number}-{mode}"
            result = invoke(next_stage, mode, public, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, public)
            assert result[0] == 1, (program, mode, result)

    int_local_rejections = (
        'fn main()->int{var n:int = n+1\nreturn n}',
        'fn main()->int{const n:int = 42\nn = 1\nreturn n}',
        'fn main()->int{var n:int = "42"\nreturn n}',
        'fn main()->int{var n:int = 1\nvar n:int = 42\nreturn n}',
        'fn main()->int{if (1 == 1){var n:int = 42}else{var n:int = 0}\nreturn n}',
        'fn main()->int{return local(42)}\nfn local(n:int)->int{var n:int = 1\nreturn n}',
    )
    module.write_text('fn identity(n:int)->int{return n}', encoding="utf-8")
    for caller in int_local_rejections:
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        assert invoke(next_stage, "check", entry_module)[0] == 1, caller

    # while 內的整數區域值每輪重建；離域後只有外層已初始化名稱可讀。
    while_int_cases = (
        'fn main()->int{var n:int = 0\nwhile (n < 42){n = n+1}\nreturn n}',
        'fn main()->int{var n:int = 0\nwhile (n < 42){const step:int = 2\nn = n+step}\nreturn n}',
        'fn main()->int{var n:int = 0\nwhile (n < 42){var step:int = 1\nstep = step+1\nn = n+step}\nreturn n}',
        'fn main()->int{var n:int = 42\nwhile (n < 0){var step:int = 1\nn = step}\nreturn n}',
        'fn main()->int{var n:int = 0\nwhile (n < 42){const step:int = math.identity(n=2)\nn = n+step}\nreturn n}',
        'fn main()->int{var n:int = 0\nwhile (n < 1){var step:int = 1\nn = n+step}\nconst step:int = 41\nreturn n+step}',
        'fn main()->int{var n:int = 0\nvar i:int = 0\nwhile (i < 6){var j:int = 0\nwhile (j < 7){n = n+1\nj = j+1}\ni = i+1}\nreturn n}',
        'fn main()->int{var n:int = 0\nwhile (n < 42){var j:int = 0\nwhile (j < 2){const step:int = 3\nn = n+step\nj = j+1}}\nreturn n}',
        'fn main()->int{var n:int = 40\nwhile (n < 42){const step:int = 2\nwhile (n < 0){var inner:int = 1\nn = inner}\nn = n+step}\nreturn n}',
        'fn main()->int{var n:int = 0\nwhile (n < 1){var j:int = 0\nwhile (j < 1){const step:int = 1\nj = j+step}\nconst step:int = 1\nn = n+step}\nconst step:int = 41\nreturn n+step}',
        'fn main()->int{var n:int = 0\nvar i:int = 0\nwhile (i < 2){var j:int = 0\nwhile (j < 3){var k:int = 0\nwhile (k < 7){n = n+1\nk = k+1}\nj = j+1}\ni = i+1}\nreturn n}',
        'fn main()->int{var n:int = 41\nwhile (n < 99){n = n+1\nbreak}\nreturn n}',
        'fn main()->int{var n:int = 0\nwhile (n < 42){n = n+1\ncontinue}\nreturn n}',
        'fn main()->int{var n:int = 0\nvar i:int = 0\nwhile (i < 6){var j:int = 0\nwhile (j < 7){n = n+7\nbreak}\ni = i+1}\nreturn n}',
        'fn main()->int{var n:int = 0\nvar i:int = 0\nwhile (i < 6){var j:int = 0\nwhile (j < 7){j = j+1\ncontinue}\nn = n+7\ni = i+1}\nreturn n}',
    )
    module.write_text('fn identity(n:int)->int{return n}', encoding="utf-8")
    for case_number, caller in enumerate(while_int_cases):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-project", entry_module)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (caller, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic, (caller, code, generated, diagnostic)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), caller
        assert invoke(next_stage, "check", entry_module) == (0, "", ""), caller
        assert invoke(next_stage, "run", entry_module) == (0, "42\n", ""), caller
        for mode in ("build", "pack"):
            exe = root / f"while-int-{case_number}-{mode}"
            assert invoke(next_stage, mode, entry_module, "-o", exe) == (0, "", ""), caller
            assert invoke(exe) == (42, "", ""), caller

    while_int_rejections = (
        'fn main()->int{var n:int = 0\nwhile (n < 1){var step:int = 42\nn = n+1}\nreturn step}',
        'fn main()->int{var n:int = 0\nwhile (n < 1){const step:int = 42\nstep = 1\nn = n+1}\nreturn n}',
        'fn main()->int{const n:int = 42\nwhile (n < 0){n = 1}\nreturn n}',
        'fn main()->int{var n:int = 0\nwhile (n < 1){var step:int = step+1\nn = n+1}\nreturn n}',
        'fn main()->int{var n:int = 0\nwhile (n < 1){var j:int = 0\nwhile (j < 1){const step:int = 42\nj = j+1}\nn = step}\nreturn n}',
        'fn main()->int{var n:int = 0\nwhile (n < 1){var j:int = 0\nwhile (j < 1){j = j+1}\nn = n+1}\nreturn j}',
        'fn main()->int{var n:int = 0\nwhile (n < 1){const step:int = 1\nwhile (n < 1){step = 2\nn = n+1}}\nreturn n}',
    )
    for caller in while_int_rejections:
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        assert invoke(next_stage, "check", entry_module)[0] == 1, caller

    # break／continue 只在 while 本體合法；公開四入口都不得延後到 Rust 才拒絕。
    for caller in (
        'fn main()->int{break\nreturn 42}',
        'fn main()->int{continue\nreturn 42}',
        'fn main()->int{var n:int = 0\nwhile (n < 1){break\nn = 1}\nreturn 42}',
    ):
        entry_module.write_text("import math\n"+caller, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-project", entry_module)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (caller, failures)
        for mode in ("check", "run", "build", "pack"):
            output = root / f"loop-control-rejected-{mode}"
            result = invoke(next_stage, mode, entry_module, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, entry_module)
            assert result[0] == 1, (caller, mode, result)

    # Closing an inner loop must not clear the outer per-iteration ownership proof.
    module.write_text('fn decode(text:str)->int{return text.to_int()}\nfn noop()->int{return 0}', encoding="utf-8")
    for body in (
        'while (1 != 0){while (1 != 0){math.decode(raw.move())}}\nreturn 0',
        'while (1 != 0){while (0 != 0){math.noop()}\nmath.decode(raw.move())}\nreturn 0',
        'while (1 != 0){while (math.decode(raw.move()) != 0){math.noop()}}\nreturn 0',
    ):
        entry_module.write_text('import math\nfn main()->int{var raw:str = "42"\n'+body+'}', encoding="utf-8")
        for cli in (seed, stage, next_stage):
            code, generated, diagnostic = invoke(cli, "bootstrap-project", entry_module)
            assert code == 1 and not generated and "while 每輪" in diagnostic, (
                body, code, generated, diagnostic)

    entry_module.write_text(
        'import math\nfn main()->int{var raw:str = "42"\n'
        'while (0 != 0){while (0 != 0){math.noop()}}\nreturn math.decode(raw.move())}',
        encoding="utf-8")
    generations = [invoke(cli, "bootstrap-project", entry_module) for cli in (seed, stage, next_stage)]
    assert generations[0] == generations[1] == generations[2]
    code, generated, diagnostic = generations[2]
    assert code == 0 and not diagnostic, (code, generated, diagnostic)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Limit,Conversion,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")

    invalid_projects = (
        ("import missing\nfn main()->int{ return 0 }", None),
        ("import math\nfn main()->int{ return math.unknown() }", None),
        ("import math\nfn main()->int{ return math.combine(1) }", None),
        ("import math\nfn main()->int{ return math._hidden() }", "fn _hidden()->int{ return 1 }\n"),
    )
    for entry_text, module_text in invalid_projects:
        entry_module.write_text(entry_text, encoding="utf-8")
        if module_text is not None:
            module.write_text(module_text, encoding="utf-8")
        elif "missing" not in entry_text:
            module.write_text("fn combine(a:int,b:int)->int{ return a*10+b }\n", encoding="utf-8")
        results = [invoke(cli, "bootstrap-project", entry_module) for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not output and diagnostic for code, output, diagnostic in results), results
        assert invoke(next_stage, "check", entry_module)[0] == 1
    entry_module.write_text("import math\nfn main()->int{ return 0 }", encoding="utf-8")
    module.write_text("import main\nfn value()->int{ return 1 }", encoding="utf-8")
    results = [invoke(cli, "bootstrap-project", entry_module) for cli in (seed, stage, next_stage)]
    assert all(code == 1 and "模組循環" in diagnostic for code, output, diagnostic in results), results

    # 改變 voiles 掃描器的合法分類，真實的自舉解析結果必須跟著改變。
    scanner_dir = repo / "bootstrap/lexer"
    scanner = (scanner_dir / "scanner.voil").read_text(encoding="utf-8")
    original = "kind = 2"
    assert scanner.count(original) == 1
    (root / "scanner.voil").write_text(scanner.replace(original, "kind = 1"), encoding="utf-8")
    entry = root / "lexer.voil"
    entry.write_text((scanner_dir / "main.voil").read_text(encoding="utf-8"), encoding="utf-8")
    for cli in (stage, next_stage):
        tokens = root / "compiler.tokens"
        for lexer, success in ((scanner_dir / "main.voil", True), (entry, False)):
            code, rows, error = invoke(cli, "bootstrap-run", lexer, "--", compiler, "--compact")
            assert code == 0 and not error and rows.endswith("\n0\n"), (code, error)
            tokens.write_text(rows[:-2], encoding="utf-8")
            code, generated, error = invoke(cli, "bootstrap-compiler", compiler, "--tokens", tokens)
            if success:
                assert code == 0 and not error and generated == (repo / "bootstrap/compiler_seed.inc").read_text(encoding="utf-8")
            else:
                assert code == 1 and not generated and "預期函式名稱" in error, (code, error)

    # 編譯並執行 voiles 產生的 Rust，與公開四入口交叉核對。
    public = root / "public.voil"
    rust_source = root / "expression.rs"
    native = root / "expression"
    for expr, expected in [("2 + 5 * 8", 42), ("(2 + 5) * 6", 42),
                           ("95 - 8 - 45", 42), ("252 / 2 / 3", 42),
                           ("(0 - 7) / 3 + 44", 42), ("1 / 0", None),
                           ("9223372036854775807 * 2", None)]:
        body = f"fn main()->int{{ return {expr} }}"
        public.write_text(body, encoding="utf-8")
        source.write_text("import host\n" + body, encoding="utf-8")
        result = invoke(next_stage, "bootstrap-compiler", source)
        assert result[0] == 0 and not result[2], result
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + result[1] + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        status = 1 if expected is None else expected
        assert invoke(native) == (status, "", "")
        assert invoke(next_stage, "check", public) == (0, "", "")
        interpreted = invoke(next_stage, "run", public)
        if expected is None:
            assert interpreted[0] == 1 and "運算失敗" in interpreted[2], interpreted
        else:
            assert interpreted == (0, f"{expected}\n", ""), interpreted
        for mode in ("build", "pack"):
            exe = root / f"public-{mode}"
            assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
            execution = invoke(exe)
            assert execution == (status, "", interpreted[2]), execution
            exe.unlink()
    for expr in ("1 + )", "(2 + 3", "4 * / 2"):
        source.write_text("import host\nfn main()->int{ return " + expr + " }", encoding="utf-8")
        for cli in (seed, stage, next_stage):
            code, generated, diagnostic = invoke(cli, "bootstrap-compiler", source)
            assert code == 1 and not generated and diagnostic, (expr, code, diagnostic)

    # 用可觀察的游標前進，核對迴圈真實次數及每次回邊的預算檢查。
    loop = ("import host\nfn main()->int{ while(host.at(\"x\") == 1){ host.expect(\"x\") } "
            "if(host.at_end() >= 1){ return 42 } else { return 0 } }")
    source.write_text(loop, encoding="utf-8")
    code, generated, error = invoke(next_stage, "bootstrap-compiler", source)
    assert (code, error) == (0, ""), error
    harness = """
type R=Result<i64,Fault>; enum Fault{Overflow}
struct Machine{items:i64,steps:i64}
impl Machine{
    fn enter(&mut self,_:usize)->Result<(),Fault>{self.steps+=1; Ok(())}
    fn at(&self,_:&str)->R{Ok(i64::from(self.items>0))}
    fn expect(&mut self,_:&str)->R{self.items-=1;Ok(0)}
    fn at_end(&self)->R{Ok(i64::from(self.items==0))}
}
fn main(){
    for n in [0,3]{
        let mut s=Machine{items:n,steps:0};
        assert_eq!(v_main(&mut s,0).ok(),Some(42));
        assert_eq!((s.items,s.steps),(0,n+1));
    }
}
"""
    rust_source.write_text(harness + generated, encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (0, "", "")

    for op, ok in [("!=",True),("==",True),("<",True),(">",True),
                   ("<=",True),(">=",True),("! =",False),("< =",False)]:
        body = f"fn main()->int{{ if(1 {op} 2){{ return 42 }} else {{ return 0 }} }}"
        public.write_text(body, encoding="utf-8")
        source.write_text("import host\n" + body, encoding="utf-8")
        generated = invoke(next_stage, "bootstrap-compiler", source)
        assert (generated[0] == 0) == ok, (op, generated)
        assert (invoke(next_stage, "check", public)[0] == 0) == ok, op

    # if／else 是互斥詞彙環境，兩臂各自可有同名唯讀 str；巢狀分支也必須還原。
    scoped_if = ('fn main()->int{\nif(1==1){\nconst text:str = "42"\n'
                 'return text.to_int()\n}else{\nconst text:str = "0"\n'
                 'return text.to_int()\n}\n}')
    nested_if = ('fn main()->int{\nif(1==1){\nif(0==1){\n'
                 'const text:str = "0"\nreturn text.to_int()\n}else{\n'
                 'const text:str = "42"\nreturn text.to_int()\n}\n'
                 '}else{\nreturn 0\n}\n}')
    for case_number, program in enumerate((scoped_if, nested_if)):
        source.write_text("import host\n" + program, encoding="utf-8")
        generated_branches = [invoke(cli, "bootstrap-compiler", source)
                              for cli in (seed, stage, next_stage)]
        assert generated_branches[0] == generated_branches[1] == generated_branches[2]
        code, generated, error = generated_branches[2]
        assert code == 0 and not error and generated.count("let v_text: String = String::from(") == 2
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", "")
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public) == (0, "", "")
        assert invoke(next_stage, "run", public) == (0, "42\n", "")
        for mode in ("build", "pack"):
            exe = root / f"scoped-if-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (mode, program, built)
            assert invoke(exe) == (42, "", "")

    invalid_if_scopes = (
        'fn main()->int{ if(1==1){const hidden:str = "42" return hidden.to_int()} '
        'else{return hidden.to_int()} }',
        'fn main()->int{ if(1==1){return hidden.to_int()} '
        'else{const hidden:str = "42" return hidden.to_int()} }',
        'fn main()->int{ if(1==1){const text:str = "42" const text:str = "7" '
        'return text.to_int()} else{return 0} }',
    )
    for invalid in invalid_if_scopes:
        source.write_text("import host\n" + invalid, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not output and diagnostic for code, output, diagnostic in results), results
        public.write_text(invalid, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1

    # 自舉 var str 建立真正擁有的 Rust String，依分支／例外詞彙作用域清理。
    owned_string_programs = (
        'fn main()->int{\nvar text:str = "42"\nreturn text.to_int()\n}',
        'fn main()->int{\nvar text:str = "abcd"\nreturn len(text)+38\n}',
        ('fn main()->int{\nvar text:str = "非數字"\ntry{\n'
         'return text.to_int()\n}\nexcept TypeConversationError{\nreturn 42\n}\n}'),
        ('fn main()->int{\nif(1==1){\nvar text:str = "42"\nreturn text.to_int()\n'
         '}else{\nvar text:str = "0"\nreturn text.to_int()\n}\n}'),
    )
    for case_number, program in enumerate(owned_string_programs):
        source.write_text("import host\n" + program, encoding="utf-8")
        three_generations = [invoke(cli, "bootstrap-compiler", source)
                             for cli in (seed, stage, next_stage)]
        assert three_generations[0] == three_generations[1] == three_generations[2]
        code, generated, error = three_generations[2]
        assert code == 0 and not error and 'let mut v_text: String = String::from(' in generated, (case_number, code, generated, error)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", "")
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public) == (0, "", "")
        assert invoke(next_stage, "run", public) == (0, "42\n", "")
        for mode in ("build", "pack"):
            exe = root / f"owned-string-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", "")

    invalid_owned_string = (
        'fn main()->int{var text:str = "42" var text:str = "0" return text.to_int()}',
        'fn main()->int{var text:str = 42 return 0}',
    )
    for invalid in invalid_owned_string:
        source.write_text("import host\n" + invalid, encoding="utf-8")
        failed = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not output and diagnostic for code, output, diagnostic in failed), failed
        public.write_text(invalid, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1

    # 受限 var str 重新賦值先建立新擁有字串，原有 String 由 Rust RAII 清理。
    # 覆蓋、分支、例外與 Unicode 長度均以三代自舉生成的真原生程式比對公開四入口。
    string_reassignment_cases = (
        ('fn main()->int{\nvar text:str = "0"\ntext = "18"\n'
         'text = "42"\nreturn text.to_int()\n}'),
        ('fn main()->int{\nvar text:str = "0"\ntext = "海龜"\n'
         'return len(text)+40\n}'),
        ('fn main()->int{\nvar text:str = "0"\nif(1==1){\n'
         'text = "42"\nreturn text.to_int()\n}else{\n'
         'text = "1"\nreturn text.to_int()\n}\n}'),
        ('fn main()->int{\nvar text:str = "0"\ntry{\n'
         'text = "非數字"\nreturn text.to_int()\n}\n'
         'except TypeConversationError{\ntext = "42"\n'
         'return text.to_int()\n}\n}'),
        ('fn main()->int{\nvar text:str = "0"\n'
         'match(1){case 1{\ntext = "42"\nreturn text.to_int()\n}'
         'case _{\nreturn 0\n}}\n}'),
    )
    for case_number, program in enumerate(string_reassignment_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-compiler", source)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (case_number, generations)
        code, generated, error = generations[2]
        assert code == 0 and not error, (case_number, code, error)
        assert 'v_text = String::from(' in generated, (case_number, generated)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (case_number, invoke(native))
        public.write_text(program, encoding="utf-8")
        checked = invoke(next_stage, "check", public)
        assert checked == (0, "", ""), (case_number, program, checked)
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), case_number
        for mode in ("build", "pack"):
            exe = root / f"string-reassignment-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    # 未捕捉的轉換錯誤也不得保留被覆寫的舊擁有者。
    unhandled_reassignment = ('fn main()->int{\nvar text:str = "42"\n'
                              'text = "非數字"\nreturn text.to_int()\n}')
    source.write_text("import host\n" + unhandled_reassignment, encoding="utf-8")
    generated_failures = [invoke(cli, "bootstrap-compiler", source)
                          for cli in (seed, stage, next_stage)]
    assert generated_failures[0] == generated_failures[1] == generated_failures[2]
    code, generated, error = generated_failures[2]
    assert code == 0 and not error and "String::from" in generated
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native)[0] == 1
    public.write_text(unhandled_reassignment, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public)[0] == 1
    for mode in ("build", "pack"):
        exe = root / f"unhandled-string-reassignment-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe)[0] == 1

    invalid_string_reassignment = (
        'fn main()->int{const text:str = "42" text = "1" return text.to_int()}',
        'fn main()->int{var text:str = "42" text = 1 return text.to_int()}',
        'fn main()->int{var text:str = "42" text = true return text.to_int()}',
        'fn main()->int{text = "42" return 0}',
        ('fn main()->int{const text:str = "a"\ntry{\nreturn text.to_int()\n}'
         'except TypeConversationError as msg{\nmsg = "42"\nreturn 0\n}}'),
    )
    for invalid in invalid_string_reassignment:
        source.write_text("import host\n" + invalid, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source)
                   for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not output and diagnostic
                   for code, output, diagnostic in results), (invalid, results)
        public.write_text(invalid, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, invalid

    # 直接 move 是真正 String 所有權移交；來源此後不可再使用。
    owned_move_cases = (
        ('fn main()->int{\nvar first:str = "42"\n'
         'var second:str = first.move()\nreturn second.to_int()\n}'),
        ('fn main()->int{\nvar first:str = "海龜"\n'
         'var second:str = first.move()\nreturn len(second)+40\n}'),
        ('fn main()->int{\nvar first:str = "4"\n'
         'var middle:str = first.move()\n'
         'var last:str = middle.move()\nreturn last.to_int()+38\n}'),
        ('fn main()->int{\nvar first:str = "0"\nfirst = "42"\n'
         'var second:str = first.move()\nreturn second.to_int()\n}'),
    )
    for case_number, program in enumerate(owned_move_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source)
                   for cli in (seed, stage, next_stage)]
        assert results[0] == results[1] == results[2], (case_number, results)
        code, generated, error = results[2]
        expected_move = ("let mut v_middle: String = v_first;" if case_number == 2
                         else "let mut v_second: String = v_first;")
        assert code == 0 and not error and expected_move in generated, (
            case_number, code, error, generated)
        assert ".clone()" not in generated, (case_number, generated)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), case_number
        public.write_text(program, encoding="utf-8")
        checked = invoke(next_stage, "check", public)
        assert checked == (0, "", ""), (case_number, checked)
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), case_number
        for mode in ("build", "pack"):
            exe = root / f"owned-move-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    invalid_owned_moves = (
        ('fn main()->int{\nvar first:str = "42"\n'
         'var second:str = first.move()\nreturn first.to_int()\n}'),
        ('fn main()->int{\nvar first:str = "42"\n'
         'var second:str = first.move()\nreturn len(first)\n}'),
        ('fn main()->int{\nvar first:str = "42"\n'
         'var second:str = first.move()\n'
         'var third:str = first.move()\nreturn 0\n}'),
        ('fn main()->int{\nvar first:str = "42"\n'
         'var second:str = first\nreturn len(second)\n}'),
    )
    for program in invalid_owned_moves:
        source.write_text("import host\n" + program, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source)
                   for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and error
                   for code, generated, error in results), (program, results)
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program

    # move 之後可以重新初始化原持有者；賦值也可用明確 move 取代既有字串。
    # 比對三代自舉真正的 Rust String 移交、公開完整四入口與原生產物。
    str_reinitialization_cases = (
        ('fn main()->int{\nvar first:str = "42"\n'
         'var second:str = first.move()\nfirst = "42"\nreturn first.to_int()\n}'),
        ('fn main()->int{\nvar first:str = "42"\n'
         'var second:str = first.move()\nfirst = "0"\n'
         'first = second.move()\nreturn first.to_int()\n}'),
        ('fn main()->int{\nvar first:str = "42"\nvar second:str = "0"\n'
         'second = first.move()\nreturn second.to_int()\n}'),
        ('fn main()->int{\nvar first:str = "42"\n'
         'var second:str = first.move()\n'
         'var third:str = "0"\nthird = second.move()\nreturn third.to_int()\n}'),
        ('fn main()->int{\nvar first:str = "海龜"\nvar second:str = "0"\n'
         'second = first.move()\nreturn len(second)+40\n}'),
        ('fn main()->int{\nvar first:str = "42"\n'
         'var second:str = first.move()\nfirst = "0"\n'
         'first = "42"\nreturn first.to_int()\n}'),
    )
    for case_number, program in enumerate(str_reinitialization_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generated_by = [invoke(cli, "bootstrap-compiler", source)
                        for cli in (seed, stage, next_stage)]
        assert generated_by[0] == generated_by[1] == generated_by[2], (case_number, generated_by)
        code, generated, error = generated_by[2]
        assert code == 0 and not error, (case_number, code, error)
        assert "let mut v_first: String = String::from(" in generated
        expected_updates = (
            ("v_first = String::from(",),
            ("v_first = v_second;",),
            ("v_second = v_first;",),
            ("v_third = v_second;",),
            ("v_second = v_first;",),
            ("v_first = String::from(",),
        )
        assert all(fragment in generated for fragment in expected_updates[case_number]), (
            case_number, generated)
        assert ".clone()" not in generated
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (case_number, invoke(native))
        public.write_text(program, encoding="utf-8")
        checked = invoke(next_stage, "check", public)
        assert checked == (0, "", ""), (case_number, checked, program)
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), case_number
        for mode in ("build", "pack"):
            exe = root / f"str-reinitialize-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    invalid_str_reinitialization = (
        ('fn main()->int{\nvar first:str = "42"\n'
         'var second:str = first.move()\nreturn first.to_int()\n}'),
        ('fn main()->int{\nvar first:str = "42"\n'
         'var second:str = first.move()\nfirst = 42\nreturn 0\n}'),
        ('fn main()->int{\nvar first:str = "42"\nvar second:str = "0"\n'
         'second = first\nreturn second.to_int()\n}'),
        ('fn main()->int{\nvar first:str = "42"\nvar second:str = "0"\n'
         'second = first.move()\nsecond = first.move()\nreturn 0\n}'),
    )
    for program in invalid_str_reinitialization:
        source.write_text("import host\n" + program, encoding="utf-8")
        rejected = [invoke(cli, "bootstrap-compiler", source)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in rejected), (program, rejected)
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program

    # const str 現由不可變的 Rust String 持有：可明確移交，但不可變更綁定。
    const_owner_move_cases = (
        ('fn main()->int{\nconst first:str = "42"\n'
         'var second:str = "0"\nsecond = first.move()\n'
         'return second.to_int()\n}'),
        ('fn main()->int{\nconst first:str = "42"\n'
         'var second:str = first.move()\nreturn second.to_int()\n}'),
        ('fn main()->int{\nconst first:str = "海龜"\n'
         'var second:str = first.move()\nreturn len(second)+40\n}'),
    )
    for case_number, program in enumerate(const_owner_move_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-compiler", source)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (case_number, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic and (
            'let v_first: String = String::from(' in generated), (case_number, generated, diagnostic)
        assert (("v_second = v_first;" in generated)
                if case_number == 0 else ("let mut v_second: String = v_first;" in generated))
        assert ".clone()" not in generated
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), case_number
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public) == (0, "", ""), case_number
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), case_number
        for mode in ("build", "pack"):
            exe = root / f"const-owner-move-{case_number}-{mode}"
            assert invoke(next_stage, mode, public, "-o", exe) == (0, "", ""), case_number
            assert invoke(exe) == (42, "", ""), case_number

    invalid_const_owner_move = (
        ('fn main()->int{\nconst first:str = "42"\n'
         'var second:str = first.move()\nreturn first.to_int()\n}'),
        ('fn main()->int{\nconst first:str = "42"\n'
         'var second:str = first.move()\nvar third:str = first.move()\nreturn 0\n}'),
        ('fn main()->int{\nconst first:str = "42"\n'
         'first = "7"\nreturn first.to_int()\n}'),
        ('fn main()->int{\nconst first:str = "42"\n'
         'var second:str = first.move()\nfirst = "42"\nreturn 0\n}'),
    )
    for program in invalid_const_owner_move:
        source.write_text("import host\n" + program, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source)
                   for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in results), (program, results)
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program

    # const str 宣告可以接受明確 move() 的完整擁有權，
    # 但宣告後不可改綁定；不依賴 &str 隱含複製。
    const_move_initializer_cases = (
        ('fn main()->int{\nvar source:str = "42"\n'
         'const target:str = source.move()\nreturn target.to_int()\n}'),
        ('fn main()->int{\nconst source:str = "42"\n'
         'const target:str = source.move()\nreturn target.to_int()\n}'),
        ('fn main()->int{\nvar source:str = "海龜"\n'
         'const target:str = source.move()\nreturn len(target)+40\n}'),
        ('fn main()->int{\nconst source:str = "42"\n'
         'const middle:str = source.move()\n'
         'const target:str = middle.move()\nreturn target.to_int()\n}'),
    )
    for case_number, program in enumerate(const_move_initializer_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source)
                   for cli in (seed, stage, next_stage)]
        assert results[0] == results[1] == results[2], (case_number, results)
        code, generated, err = results[2]
        expected = ("let v_middle: String = v_source;" if case_number == 3
                    else "let v_target: String = v_source;")
        assert code == 0 and not err and expected in generated, (case_number, generated, err)
        assert ".clone()" not in generated
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), case_number
        public.write_text(program, encoding="utf-8")
        checked = invoke(next_stage, "check", public)
        assert checked == (0, "", ""), (case_number, program, checked)
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), case_number
        for mode in ("build", "pack"):
            exe = root / f"const-move-init-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    invalid_const_move_initializers = (
        ('fn main()->int{\nvar source:str = "42"\n'
         'const target:str = source.move()\nreturn source.to_int()\n}'),
        ('fn main()->int{\nvar source:str = "42"\n'
         'const target:str = source.move()\n'
         'var again:str = source.move()\nreturn 0\n}'),
        ('fn main()->int{\nvar source:str = "42"\n'
         'const target:str = source.move()\ntarget = "42"\nreturn 0\n}'),
        ('fn main()->int{\nvar source:str = "42"\n'
         'const target:str = source\nreturn len(target)\n}'),
    )
    for program in invalid_const_move_initializers:
        source.write_text("import host\n" + program, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source)
                   for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and err for code, generated, err in results), (
            program, results)
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program

    # 自身移交拒絕：只能在初始化及轉移完整的前置值之間交換所有權。
    self_move = 'fn main()->int{\nvar text:str = "42"\ntext = text.move()\nreturn 0\n}'
    source.write_text("import host\n" + self_move, encoding="utf-8")
    assert all(invoke(cli, "bootstrap-compiler", source)[0] == 1
               for cli in (seed, stage, next_stage))

    # if/else 兩臂都正常續行時，測試區域名稱不洩漏，以及外層擁有字串的
    # 路徑一致覆寫。公開 Checker 尚拒絕分支內的外層持有者 move，
    # 所以不把未公開核准的移交冒充已支援的自舉路徑。
    if_string_flow_cases = (
        ('fn main()->int{var flag:bool = true\nvar n:int = 0\n'
         'while(flag){n = n+42\nflag = false}\n'
         'if(flag){n = 1}else{const other:bool = flag}\nreturn n}'),
        ('fn main()->int{\nvar text:str = "0"\n'
         'if(1==1){text = "42"}else{text = "0"}\n'
         'return text.to_int()\n}'),
        ('fn main()->int{\nvar text:str = "0"\n'
         'if(0==1){text = "0"}else{text = "海龜"}\n'
         'return len(text)+40\n}'),
        ('fn main()->int{\nvar text:str = "0"\n'
         'if(0==1){text = "0"}else{text = "42"}\n'
         'return text.to_int()\n}'),
        ('fn main()->int{\nvar text:str = "0"\n'
         'if(1==1){text = "0"\ntext = "42"}\n'
         'else{text = "0"\ntext = "7"}\n'
         'return text.to_int()\n}'),
        ('fn main()->int{\nconst text:str = "42"\n'
         'if(1==1){const local:str = "A"}\n'
         'else{const local:str = "B"}\n'
         'return text.to_int()\n}'),
    )
    separator = (repo / "examples/詞數統計/words.voil").read_text(
        encoding="utf-8").split("\nfn count", 1)[0]
    predicate_cases = (
        separator + "\nfn main()->int{if(separator(32) and not separator(33)){return 42}else{return 0}}",
        "fn main()->int{if(probe()){return 42}else{return 0}}\n"
        "fn probe()->bool{return false and 1/0 == 0 or true or 1/0 == 0}",
        "fn probe()->bool{try{return (2+1) == 1/0}except EvaluationError{return true}}\n"
        "fn main()->int{if(probe()){return 42}else{return 0}}",
    )
    nested_loop_cases = (
        'fn main()->int{const text:str = "é🧑‍💻"\n'
        'if(len(text) == 2 and text[-2][-1] == 129){return 42}else{return 0}}',
        'fn main()->int{const text:str = ""\ntry{return text[0][0]}'
        'except EvaluationError{if(len(text) == 0){return 42}else{return 0}}}',

        "fn main()->int{var i:int = 0\nvar n:int = 0\n"
        "while(i < 3){if(i == 1){n = n+40}else{if(i != 9){n = n+1}}\ni = i+1}\nreturn n}",
        "fn main()->int{var i:int = 0\nvar n:int = 0\n"
        "while(i < 2){if(i == 0){const value:int = 40\nn = n+value}"
        "else{const value:int = 2\nn = n+value}\ni = i+1}\nreturn n}",
    )
    for case_number, program in enumerate(if_string_flow_cases + predicate_cases + nested_loop_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-compiler", source)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (case_number, generations)
        code, generated, err = generations[2]
        assert code == 0 and not err and "if " in generated and "} else {" in generated, (
            case_number, code, err, generated)
        assert ".clone()" not in generated, (case_number, generated)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (case_number, invoke(native))
        public.write_text(program, encoding="utf-8")
        checked = invoke(next_stage, "check", public)
        assert checked == (0, "", ""), (case_number, program, checked)
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), case_number
        for mode in ("build", "pack"):
            exe = root / f"if-string-flow-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    invalid_predicates = (
        'fn both(a:str,b:str)->int{return a[0][0]+b[0][0]}\n'
        'fn main()->int{var s:str = "*"\nreturn both(s,s.move())}',
        'fn both(a:str,b:str)->int{return a[0][0]+b[0][0]}\n'
        'fn main()->int{var s:str = "*"\nreturn both(a=s,b=s.move())}',

        "fn main()->bool{return true}",
        "fn wrong()->bool{return 7}\nfn main()->int{return 0}",
        "fn wrong()->int{return 7}\nfn main()->int{if(wrong()){return 42}else{return 0}}",
        "fn ok()->bool{return true}\nfn main()->int{return ok()}",
    )
    for program in invalid_predicates:
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program
        source.write_text("import host\n" + program, encoding="utf-8")
        for cli in (seed, stage, next_stage):
            code, generated, error = invoke(cli, "bootstrap-compiler", source)
            assert code == 1 and not generated and error, (program, code, generated, error)

    # if 內的明確 str 移交只在每條可達分支都於合流前
    # 重建來源所有權時開放；生成的 Rust 不 clone，也不留下條件式清理。
    if_string_move_flow_cases = (
        ('fn main()->int{\nvar item:str = "0"\n'
         'if(1==1){var left:str = item.move()\nitem = "42"}'
         'else{var right:str = item.move()\nitem = "0"}\nreturn item.to_int()\n}'),
        ('fn main()->int{\nvar item:str = "0"\nvar target:str = "old"\n'
         'if(1==1){target = item.move()\nitem = "42"}'
         'else{target = item.move()\nitem = "0"}\nreturn item.to_int()\n}'),
        ('fn consume(text:str)->int{return len(text)}\nfn main()->int{\n'
         'var item:str = "A"\nvar n:int = 0\n'
         'if(1==1){n = consume(item.move())\nitem = "40"}'
         'else{n = consume(item.move())\nitem = "0"}\nreturn item.to_int()+n+1\n}'),
        ('fn main()->int{\nvar first:str = "0"\nvar second:str = "0"\n'
         'if(1==1){var left_a:str = first.move()\nfirst = "40"\n'
         'var left_b:str = second.move()\nsecond = "2"}'
         'else{var right_a:str = first.move()\nfirst = "0"\n'
         'var right_b:str = second.move()\nsecond = "0"}\n'
         'return first.to_int()+second.to_int()\n}'),
    )
    for case_number, program in enumerate(if_string_move_flow_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-compiler", source)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (case_number, generations)
        code, generated, err = generations[2]
        assert code == 0 and not err and "} else {" in generated, (
            case_number, code, err, generated)
        has_moved_source = "v_item" in generated or (
            "v_first" in generated and "v_second" in generated)
        assert ".clone()" not in generated and has_moved_source, (
            case_number, generated)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (case_number, invoke(native))
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public) == (0, "", ""), (case_number, program)
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), case_number
        for mode in ("build", "pack"):
            exe = root / f"if-string-move-flow-{case_number}-{mode}"
            assert invoke(next_stage, mode, public, "-o", exe) == (0, "", ""), (
                case_number, mode)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    # 布林右值共用分支條件文法，宣告在初始化完成後才可讀取。
    program = ("fn main()->int{var selected:bool=1 < 2 and (true or again())\n"
               "selected=not selected or (answer() and 4 != 5)\n"
               "if(selected){return 42}else{return 0}}\n"
               "fn answer()->bool{return true}\nfn again()->bool{return again()}")
    source.write_text("import host\n" + program, encoding="utf-8")
    generations = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
    assert generations[0] == generations[1] == generations[2], generations
    code, generated, error = generations[0]
    assert code == 0 and not error, (code, error)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow} struct Machine; "
        "impl Machine{fn enter(&mut self,d:usize)->Result<(),Fault>{assert!(d<64);Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")

    invalid_if_string_move_flow = (
        ('fn main()->int{const b:bool = true\nb = false\nreturn 0}', True),
        ('fn main()->int{var b:bool = b\nreturn 0}', True),
        ('fn main()->int{var b:bool = 1\nreturn 0}', True),
        ('fn main()->int{const b:bool = true\nreturn b}', True),
        (('fn main()->int{if(1==1){return 1}else{return 2}\nreturn 3}'), True),
        (('fn main()->int{var owner:str = "42"\nif(1==1){return 1}'
          'else{var taken:str = owner.move()}\nreturn owner.to_int()}'), True),
        # 只有一臂移交：離開 if 時舊值的清理負任不確定。
        (('fn main()->int{var item:str = "42"\n'
          'if(1==1){var taken:str = item.move()}else{var keep:int = 0}\nreturn 0}'), True),
        # 兩臂都移交但未在臂內重建：本批不把移交狀態帶過合流點。
        (('fn main()->int{var item:str = "42"\n'
          'if(1==1){var left:str = item.move()}else{var right:str = item.move()}\nreturn 0}'), True),
        # 僅一臂重建，仍有可達路徑使來源失效。
        (('fn main()->int{var item:str = "42"\n'
          'if(1==1){var left:str = item.move()\nitem = "42"}'
          'else{var right:str = item.move()}\nreturn 0}'), True),
        # 合流後才覆寫不能證明條件式舊值已清理。
        (('fn main()->int{var item:str = "42"\n'
          'if(1==1){var left:str = item.move()}else{var keep:int = 0}\n'
          'item = "42"\nreturn item.to_int()}'), True),
        # 分支內移後、重建前不可讀取。
        (('fn main()->int{var item:str = "42"\n'
          'if(1==1){var taken:str = item.move()\nvar n:int = item.to_int()\nitem = "42"}'
          'else{item = "42"}\nreturn item.to_int()}'), True),
    )
    for program, public_rejects in invalid_if_string_move_flow:
        source.write_text("import host\n" + program, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source)
                   for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and err
                   for code, generated, err in results), (program, results)
        public.write_text(program, encoding="utf-8")
        checked = invoke(next_stage, "check", public)
        assert checked[0] == (1 if public_rejects else 0), (program, checked)

    invalid_if_string_flow = (
        # 分支內移交後未同臂重建，公開命令與自舉路徑均保守拒絕。
        ('fn main()->int{\nvar text:str = "42"\n'
         'if(1==1){var taken:str = text.move()}\n'
         'else{var taken:str = text.move()}\n'
         'text = "42"\nreturn text.to_int()\n}'),
        # 不可變綁定不允許進行覆寫。
        ('fn main()->int{\nconst text:str = "42"\n'
         'if(1==1){text = "0"}else{var local:str = "0"}\n'
         'return text.to_int()\n}'),
        # 分支新增的名稱不會進入外層詞彙作用域。
        ('fn main()->int{\nvar text:str = "0"\n'
         'if(1==1){const hidden:str = "42"}\n'
         'else{const hidden:str = "42"}\nreturn hidden.to_int()\n}'),
        # 非 Copy 的擁有字串不能未經明確 move 進行隱含複製。
        ('fn main()->int{\nvar text:str = "42"\nvar second:str = "0"\n'
         'if(1==1){second = text}else{second = "0"}\n'
         'return second.to_int()\n}'),
    )
    for program in invalid_if_string_flow:
        source.write_text("import host\n" + program, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source)
                   for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and err for code, generated, err in results), (
            program, results)
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program

    # 跨函式 str 擁有權移交：呼叫端明確 move；唯讀形參先移交到
    # 呼叫暫時值再借用，函式內再次 move 的形參則接收單一擁有 String。
    str_function_parameter_cases = (
        ('fn main()->int{\nvar raw:str = "42"\nreturn decode(raw.move())\n}\n'
         'fn decode(text:str)->int{return text.to_int()}'),
        ('fn main()->int{\nvar raw:str = "2"\nreturn calc(40,raw.move())\n}\n'
         'fn calc(base:int,text:str)->int{return base+text.to_int()}'),
        ('fn main()->int{\nconst raw:str = "2"\nreturn calc(raw.move(),40)\n}\n'
         'fn calc(text:str,base:int)->int{return base+text.to_int()}'),
        ('fn main()->int{\nvar raw:str = "海龜"\nreturn size(raw.move())\n}\n'
         'fn size(text:str)->int{return len(text)+40}'),
        ('fn main()->int{\nvar raw:str = "42"\nreturn relay(raw.move())\n}\n'
         'fn relay(value:str)->int{return decode(value.move())}\n'
         'fn decode(text:str)->int{return text.to_int()}'),
    )
    for case_number, program in enumerate(str_function_parameter_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-compiler", source)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (case_number, generations)
        code, generated, error = generations[2]
        assert code == 0 and not error and ": String" in generated, (
            case_number, code, error, generated)
        assert ((", v_raw" in generated or "&{v_raw}" in generated)
                and ".clone()" not in generated), (case_number, generated)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (case_number, invoke(native))
        public.write_text(program, encoding="utf-8")
        checked = invoke(next_stage, "check", public)
        assert checked == (0, "", ""), (case_number, program, checked)
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), (case_number, program)
        for mode in ("build", "pack"):
            exe = root / f"str-fn-param-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    invalid_str_function_parameters = (
        ('fn main()->int{return decode(42)}\n'
         'fn decode(text:str)->int{return text.to_int()}'),
        ('fn main()->int{\nvar raw:str = "42"\nreturn number(raw.move())\n}\n'
         'fn number(value:int)->int{return value}'),
        ('fn main()->int{\nvar raw:str = "42"\nreturn decode(raw.move())+raw.to_int()\n}\n'
         'fn decode(text:str)->int{return text.to_int()}'),
        ('fn main()->int{\nvar raw:str = "42"\nreturn decode(raw.move())\n}\n'
         'fn decode(text:str)->int{return text+1}'),
        ('fn main()->int{\nvar raw:str = "42"\nreturn decode(raw.move())\n}\n'
         'fn decode(text:str,text:int)->int{return 42}'),
    )
    for program in invalid_str_function_parameters:
        source.write_text("import host\n" + program, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-compiler", source)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and error
                   for code, generated, error in failures), (program, failures)
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program

    # 公開 Checker 的未顯式 move str 實參已接通自舉共享借用 ABI。
    implicit_str_argument = ('fn main()->int{\nvar raw:str = "42"\n'
                             'return decode(raw)\n}\n'
                             'fn decode(text:str)->int{return text.to_int()}')
    source.write_text("import host\n" + implicit_str_argument, encoding="utf-8")
    implicit_generations = [invoke(cli, "bootstrap-compiler", source)
                            for cli in (seed, stage, next_stage)]
    assert implicit_generations[0] == implicit_generations[1] == implicit_generations[2]
    code, generated, diagnostic = implicit_generations[2]
    assert (code == 0 and not diagnostic and "&v_raw" in generated
            and ".clone()" not in generated), implicit_generations[2]
    public.write_text(implicit_str_argument, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")

    # str 返回第一批：零參數函式建立一個獨立的擁有 String，呼叫端可以
    # 用 var／const 接收；具名來源須明確 move，不透過 clone 或 &'static str。
    str_return_factory_cases = (
        ('fn main()->int{\nvar text:str = make()\nreturn text.to_int()\n}\n'
         'fn make()->str{return "42"}'),
        ('fn main()->int{\nconst text:str = make()\nreturn len(text)+40\n}\n'
         'fn make()->str{return "海龜"}'),
        ('fn main()->int{\nvar text:str = make()\nreturn text.to_int()\n}\n'
         'fn make()->str{\nvar result:str = "42"\nreturn result.move()\n}'),
        ('fn main()->int{\nconst text:str = make()\n'
         'var other:str = text.move()\nreturn other.to_int()\n}\n'
         'fn make()->str{\nconst result:str = "42"\nreturn result.move()\n}'),
    )
    for case_number, program in enumerate(str_return_factory_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-compiler", source)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (case_number, generations)
        code, generated, error = generations[2]
        assert code == 0 and not error and "-> Result<String,Fault>" in generated, (
            case_number, code, error, generated)
        assert "v_make(s, depth + 1)?" in generated and ".clone()" not in generated, (
            case_number, generated)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (case_number, invoke(native))
        public.write_text(program, encoding="utf-8")
        checked = invoke(next_stage, "check", public)
        assert checked == (0, "", ""), (case_number, program, checked)
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), (case_number, program)
        for mode in ("build", "pack"):
            exe = root / f"str-fn-return-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    invalid_str_return_factories = (
        'fn main()->int{var text:str = missing() return text.to_int()}',
        ('fn main()->int{\nvar text:str = number()\nreturn text.to_int()\n}\n'
         'fn number()->int{return 42}'),
        ('fn main()->int{return make()}\nfn make()->str{return "42"}'),
        ('fn main()->int{var text:str = make() return text.to_int()}\n'
         'fn make()->str{return 42}'),
        ('fn main()->int{var text:str = make() return text.to_int()}\n'
         'fn make()->str{var t:str = "42" return t}'),
        'fn main()->str{return "42"}',
    )
    for program in invalid_str_return_factories:
        source.write_text("import host\n" + program, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source)
                   for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in results), (program, results)
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program

    # str 返回函式擴展至帶型別實參：單一路徑擁有資源從 caller
    # 移入 callee，再以 Result<String, Fault> 返回。既有零參數工廠保留。
    str_return_parameter_cases = (
        ('fn main()->int{\nvar raw:str = "42"\n'
         'var result:str = identity(raw.move())\nreturn result.to_int()\n}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nconst raw:str = "海龜"\n'
         'const result:str = identity(raw.move())\nreturn len(result)+40\n}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar result:str = make(17)\nreturn result.to_int()\n}\n'
         'fn make(n:int)->str{return "42"}'),
        ('fn main()->int{\nvar raw:str = "42"\n'
         'var result:str = handover(7,raw.move())\nreturn result.to_int()\n}\n'
         'fn handover(n:int,value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar raw:str = "42"\n'
         'const result:str = handover(raw.move(),7)\nreturn result.to_int()\n}\n'
         'fn handover(value:str,n:int)->str{return value.move()}'),
        ('fn main()->int{\nvar raw:str = "42"\n'
         'var intermediate:str = identity(raw.move())\n'
         'const result:str = identity(intermediate.move())\nreturn result.to_int()\n}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nconst result:str = identity("42")\n'
         'return result.to_int()\n}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{return wrap(42)}\n'
         'fn wrap(base:int)->int{\n'
         'var result:str = make(base)\nreturn result.to_int()\n}\n'
         'fn make(n:int)->str{return "42"}'),
        ('fn main()->int{\nvar first:str = "0"\nvar second:str = "42"\n'
         'const result:str = select(first.move(),second.move())\n'
         'return result.to_int()\n}\n'
         'fn select(a:str,b:str)->str{return b.move()}'),
    )
    for case_number, program in enumerate(str_return_parameter_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-compiler", source)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (
            case_number, generations)
        code, generated, error = generations[2]
        assert code == 0 and not error and "-> Result<String,Fault>" in generated, (
            case_number, code, error, generated)
        assert "let " in generated and ".clone()" not in generated, (case_number, generated)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (case_number, invoke(native))
        public.write_text(program, encoding="utf-8")
        checked = invoke(next_stage, "check", public)
        assert checked == (0, "", ""), (case_number, program, checked)
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), (case_number, program)
        for mode in ("build", "pack"):
            exe = root / f"str-return-params-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    # str 返回函式的唯讀 str 形參同樣使用共享借用；位置、具名、
    # 巢狀結果、形參轉送與明確移交到暫時值均由完整簽章決定。
    str_return_borrow_parameter_cases = (
        ('fn main()->int{var raw:str = "甲"\nvar result:str = make(raw)\n'
         'return result.to_int()+len(raw)}\n'
         'fn make(label:str)->str{return "41"}'),
        ('fn main()->int{const raw:str = "甲"\n'
         'var result:str = make(n=7,label=raw)\nreturn result.to_int()}\n'
         'fn make(label:str,n:int)->str{return "42"}'),
        ('fn main()->int{const raw:str = "甲"\n'
         'var result:str = wrap(make(raw))\nreturn result.to_int()}\n'
         'fn make(label:str)->str{return "水母"}\n'
         'fn wrap(text:str)->str{return "42"}'),
        ('fn main()->int{var raw:str = "甲"\n'
         'var result:str = outer(raw)\nreturn result.to_int()+len(raw)}\n'
         'fn outer(text:str)->str{return inner(text)}\n'
         'fn inner(label:str)->str{return "41"}'),
        ('fn main()->int{var raw:str = "甲"\n'
         'var result:str = make(raw.move())\nreturn result.to_int()}\n'
         'fn make(label:str)->str{return "42"}'),
    )
    choose = ('fn choose(label:str,flag:int)->str{var text:str = "42"\nBODY}\n'
              'fn main()->int{var answer:str = choose("unused",FLAG)\nreturn answer.to_int()}')
    str_return_borrow_parameter_cases += tuple(
        choose.replace("BODY", body).replace("FLAG", str(flag)) for body, flag in [
            ('if(flag==1){return text.move()}else{return "42"}', 1),
            ('if(flag==1){return text.move()}else{text = "42"}\nreturn text.move()', 0),
            ('if(flag==1){return text.move()}else{text = "0"}\nreturn text.move()', 1),
            ('if(flag==1){text = "0"}else{return text.move()}\nreturn text.move()', 0),
            ('if(flag==1){if(flag==1){return text.move()}else{return "0"}}else{return "0"}', 1),
        ])
    for case_number, program in enumerate(str_return_borrow_parameter_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-compiler", source)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (
            case_number, generations)
        code, generated, diagnostic = generations[2]
        assert (code == 0 and not diagnostic and "v_label: &str" in generated
                and ".clone()" not in generated), (case_number, generations[2])
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (case_number, invoke(native))
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public) == (0, "", ""), program
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), program
        for mode in ("build", "pack"):
            exe = root / f"str-return-borrow-params-{case_number}-{mode}"
            assert invoke(next_stage, mode, public, "-o", exe) == (0, "", ""), program
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    module.write_text('fn make(label:str)->str{return "42"}', encoding="utf-8")
    module_str_return_borrow = ('import math\nfn main()->int{const raw:str = "甲"\n'
                                'var result:str = math.make(raw)\nreturn result.to_int()}')
    entry_module.write_text(module_str_return_borrow, encoding="utf-8")
    module_generations = [invoke(cli, "bootstrap-project", entry_module)
                          for cli in (seed, stage, next_stage)]
    assert module_generations[0] == module_generations[1] == module_generations[2]
    code, generated, diagnostic = module_generations[2]
    assert (code == 0 and not diagnostic
            and 'v_math_make(s: &mut Machine, depth: usize, v_label: &str)' in generated
            and '.clone()' not in generated), module_generations[2]
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    assert invoke(next_stage, "check", entry_module) == (0, "", "")
    assert invoke(next_stage, "run", entry_module) == (0, "42\n", "")
    for mode in ("build", "pack"):
        output = root / f"module-str-return-borrow-{mode}"
        assert invoke(next_stage, mode, entry_module, "-o", output) == (0, "", "")
        assert invoke(output) == (42, "", "")

    module.write_text('fn add(a:int,b:int)->int{return a+b}\nfn make()->str{return "40"}\n'
                      'fn _hidden()->int{return 7}', encoding="utf-8")
    imports = "import add from math as combine\nimport make from math as label\n"
    aliased = imports + 'fn main()->int{const t:str = label()\nreturn combine(b=t.to_int(),a=2)}'
    entry_module.write_text(aliased, encoding="utf-8")
    outputs = [invoke(cli, "bootstrap-project", entry_module) for cli in (seed, stage, next_stage)]
    assert outputs[0] == outputs[1] == outputs[2], outputs
    code, generated, diagnostic = outputs[0]
    assert code == 0 and not diagnostic and "v_math_add" in generated, outputs[0]
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    from m7_public_cases import verify
    verify(next_stage, [(aliased, 42)], {"math.voil":module.read_text(encoding="utf-8")})
    for program in [
        imports + "fn main()->int{return math.add(2,40)}",
        imports + "fn combine()->int{return 42}\nfn main()->int{return 42}",
        imports + "import math\nimport math\nfn main()->int{return 42}",
        "import _hidden from math as reader\nfn main()->int{return 42}",
        "import missing from math as reader\nfn main()->int{return 42}",
        "import add from math\nfn main()->int{return 42}",
    ]:
        entry_module.write_text(program, encoding="utf-8")
        for cli in (seed, stage, next_stage):
            code, output, error = invoke(cli, "bootstrap-project", entry_module)
            assert code == 1 and not output and error, (program, code, output, error)
        assert invoke(next_stage, "check", entry_module)[0] == 1, program

    invalid_str_return_parameters = (
        ('fn main()->int{var raw:str = "42"\n'
         'var result:str = identity(raw)\nreturn result.to_int()}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar raw:str = "42"\n'
         'var result:str = identity(raw.move(),7)\nreturn result.to_int()\n}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar result:str = identity(42)\n'
         'return result.to_int()\n}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar raw:str = "42"\n'
         'var result:str = make(raw.move())\nreturn result.to_int()\n}\n'
         'fn make(n:int)->str{return "42"}'),
        ('fn main()->int{\nvar raw:str = "42"\n'
         'var result:str = identity(raw.move())\nreturn raw.to_int()\n}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar raw:str = "42"\n'
         'var result:str = select(raw.move(),raw.move())\nreturn 42\n}\n'
         'fn select(a:str,b:str)->str{return a.move()}'),
        ('fn main()->int{\nvar raw:str = "42"\n'
         'var result:str = identity(raw.move())\nreturn result.to_int()\n}\n'
         'fn identity(value:int)->str{return "42"}'),
        ('fn main()->int{\nvar result:str = missing(42)\n'
         'return result.to_int()\n}'),
        ('fn main()->int{\nvar result:str = make(42)\n'
         'return result.to_int()\n}\nfn make(n:int)->int{return n}'),
    )
    for program in invalid_str_return_parameters:
        source.write_text("import host\n" + program, encoding="utf-8")
        rejected = [invoke(cli, "bootstrap-compiler", source)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and error
                   for code, generated, error in rejected), (program, rejected)
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program

    # 歷史能力邊界回歸：非顯式字串傳參現由共享借用接通。
    implicit_str_int_argument = (
        'fn main()->int{\nvar raw:str = "42"\n'
        'return decode(raw)\n}\n'
        'fn decode(value:str)->int{return value.to_int()}'
    )
    source.write_text("import host\n" + implicit_str_int_argument, encoding="utf-8")
    implicit_results = [invoke(cli, "bootstrap-compiler", source)
                        for cli in (seed, stage, next_stage)]
    assert implicit_results[0] == implicit_results[1] == implicit_results[2]
    code, generated, diagnostic = implicit_results[2]
    assert (code == 0 and not diagnostic and "&v_raw" in generated
            and ".clone()" not in generated), implicit_results[2]
    public.write_text(implicit_str_int_argument, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")

    # str 函式結果可直接賦值給已存在的可變持有者；另一個 ->str
    # 函式亦可返回該結果，而不必經過中間的字串宣告與移交。
    str_return_forwarding_cases = (
        ('fn main()->int{\nvar text:str = "0"\ntext = make()\n'
         'return text.to_int()\n}\nfn make()->str{return "42"}'),
        ('fn main()->int{\nvar text:str = "0"\ntext = make(7)\n'
         'return text.to_int()\n}\nfn make(x:int)->str{return "42"}'),
        ('fn main()->int{\nvar text:str = "0"\n'
         'var before:str = text.move()\ntext = make()\n'
         'return text.to_int()\n}\nfn make()->str{return "42"}'),
        ('fn main()->int{\nvar text:str = "0"\nvar raw:str = "42"\n'
         'text = identity(raw.move())\nreturn text.to_int()\n}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar text:str = "0"\ntext = identity(text.move())\n'
         'return text.to_int()+42\n}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar raw:str = "42"\n'
         'const text:str = forward(raw.move())\nreturn text.to_int()\n}\n'
         'fn forward(value:str)->str{return identity(value.move())}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar text:str = forward(17)\n'
         'return text.to_int()\n}\n'
         'fn forward(x:int)->str{return make(x)}\n'
         'fn make(x:int)->str{return "42"}'),
        ('fn main()->int{\nconst text:str = forward()\n'
         'return text.to_int()\n}\n'
         'fn forward()->str{return make()}\n'
         'fn make()->str{return "42"}'),
    )
    for case_number, program in enumerate(str_return_forwarding_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generated_by = [invoke(cli, "bootstrap-compiler", source)
                        for cli in (seed, stage, next_stage)]
        assert generated_by[0] == generated_by[1] == generated_by[2], (
            case_number, generated_by)
        code, generated, error = generated_by[2]
        assert code == 0 and not error and ".clone()" not in generated, (
            case_number, code, error, generated)
        if case_number <= 4:
            assert "v_text = {" in generated and "v_" in generated, (case_number, generated)
        else:
            assert "Ok({" in generated and "v_" in generated, (case_number, generated)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (case_number, invoke(native))
        public.write_text(program, encoding="utf-8")
        checked = invoke(next_stage, "check", public)
        assert checked == (0, "", ""), (case_number, program, checked)
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), (case_number, program)
        for mode in ("build", "pack"):
            exe = root / f"str-forward-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    invalid_str_return_forwarding = (
        ('fn main()->int{\nconst text:str = "0"\ntext = make()\n'
         'return 0\n}\nfn make()->str{return "42"}'),
        ('fn main()->int{\nvar text:str = "0"\ntext = number()\n'
         'return 0\n}\nfn number()->int{return 42}'),
        ('fn main()->int{\nvar text:str = "0"\ntext = missing()\n'
         'return 0\n}'),
        ('fn main()->int{return 0}\n'
         'fn forward()->str{return number()}\n'
         'fn number()->int{return 42}'),
        ('fn main()->int{return 0}\n'
         'fn forward()->str{return missing()}\n'),
        ('fn main()->int{return 0}\n'
         'fn forward()->str{return make(1,2)}\n'
         'fn make(n:int)->str{return "42"}'),
        ('fn main()->int{\nvar raw:str = "42"\nvar text:str = "0"\n'
         'text = identity(raw.move())\nreturn raw.to_int()\n}\n'
         'fn identity(value:str)->str{return value.move()}'),
    )
    for program in invalid_str_return_forwarding:
        source.write_text("import host\n" + program, encoding="utf-8")
        rejected = [invoke(cli, "bootstrap-compiler", source)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in rejected), (program, rejected)
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program

    # 巢狀 str 函式返回是獨立暫時擁有者：呼叫者無須寫 move，
    # 但任何有名稱的 str 實參仍需明確 move 並立即失效。
    nested_str_factory_cases = (
        ('fn main()->int{\nvar text:str = identity(make())\nreturn text.to_int()\n}\n'
         'fn identity(value:str)->str{return value.move()}\n'
         'fn make()->str{return "42"}'),
        ('fn main()->int{\nconst text:str = identity(identity(make()))\n'
         'return text.to_int()\n}\n'
         'fn identity(value:str)->str{return value.move()}\n'
         'fn make()->str{return "42"}'),
        ('fn main()->int{\nvar value:str = "42"\n'
         'const text:str = identity(identity(value.move()))\n'
         'return text.to_int()\n}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar text:str = "0"\n'
         'text = identity(make())\nreturn text.to_int()\n}\n'
         'fn identity(value:str)->str{return value.move()}\n'
         'fn make()->str{return "42"}'),
        ('fn main()->int{\nvar value:str = "42"\n'
         'const text:str = route(7,identity(value.move()),"x")\n'
         'return text.to_int()\n}\n'
         'fn route(flag:int,a:str,b:str)->str{return a.move()}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar value:str = "42"\n'
         'var text:str = relay(value.move())\nreturn text.to_int()\n}\n'
         'fn relay(raw:str)->str{return identity(identity(raw.move()))}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar result:str = outer(inner("42"),make())\n'
         'return result.to_int()\n}\n'
         'fn outer(a:str,b:str)->str{return a.move()}\n'
         'fn inner(a:str)->str{return a.move()}\n'
         'fn make()->str{return "0"}'),
    )
    for case_number, program in enumerate(nested_str_factory_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generated_by = [invoke(cli, "bootstrap-compiler", source)
                        for cli in (seed, stage, next_stage)]
        assert generated_by[0] == generated_by[1] == generated_by[2], (
            case_number, generated_by)
        code, generated, error = generated_by[2]
        assert code == 0 and not error and ".clone()" not in generated, (
            case_number, code, error, generated)
        assert generated.count("depth + 1") >= 2 and "__voiles_str_arg_" in generated, (case_number, generated)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (case_number, invoke(native))
        public.write_text(program, encoding="utf-8")
        checked = invoke(next_stage, "check", public)
        assert checked == (0, "", ""), (case_number, program, checked)
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), (case_number, program)
        for mode in ("build", "pack"):
            exe = root / f"nested-str-factory-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    invalid_nested_str_factory_cases = (
        ('fn main()->int{\nvar value:str = "42"\n'
         'const text:str = identity(identity(value.move()))\n'
         'return value.to_int()\n}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar value:str = "42"\n'
         'const text:str = pair(identity(value.move()),value.move())\n'
         'return 0\n}\n'
         'fn pair(a:str,b:str)->str{return a.move()}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nconst text:str = identity(number())\n'
         'return 0\n}\n'
         'fn identity(value:str)->str{return value.move()}\n'
         'fn number()->int{return 42}'),
        ('fn main()->int{\nconst text:str = identity(missing())\n'
         'return 0\n}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nconst text:str = identity(make(1))\n'
         'return 0\n}\n'
         'fn identity(value:str)->str{return value.move()}\n'
         'fn make()->str{return "42"}'),
        ('fn main()->int{\nconst text:str = choose(identity("42"))\n'
         'return 0\n}\n'
         'fn choose(n:int)->str{return "42"}\n'
         'fn identity(value:str)->str{return value.move()}'),
    )
    for program in invalid_nested_str_factory_cases:
        source.write_text("import host\n" + program, encoding="utf-8")
        rejected = [invoke(cli, "bootstrap-compiler", source)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in rejected), (program, rejected)
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program

    # 來源無限制會導致宿主 Rust 遞迴堆疊溢位；此限額屬自舉
    # 執行安全措施，不改動公開 Checker 的語言設計。
    deeply_nested = 'fn main()->int{\nvar text:str = ' + ('identity(' * 33)
    deeply_nested += '"42"' + (')' * 33)
    deeply_nested += '\nreturn text.to_int()\n}\n'
    deeply_nested += 'fn identity(value:str)->str{return value.move()}'
    source.write_text("import host\n" + deeply_nested, encoding="utf-8")
    for cli in (seed, stage, next_stage):
        code, generated, diagnostic = invoke(cli, "bootstrap-compiler", source)
        assert code == 1 and not generated and "32" in diagnostic, (
            code, generated, diagnostic)

    # 前向或已宣告的 ->int 函式結果可作為 ->str 工廠的整數實參，
    # 與前批 ->str 巢狀實參共用先求值的 Rust 暫存區塊。
    nested_int_to_str_cases = (
        ('fn main()->int{\nvar text:str = make(number())\n'
         'return text.to_int()\n}\n'
         'fn number()->int{return 42}\nfn make(n:int)->str{return "42"}'),
        ('fn main()->int{\nvar text:str = choose(number(42),identity("42"))\n'
         'return text.to_int()\n}\n'
         'fn choose(n:int,value:str)->str{return value.move()}\n'
         'fn number(n:int)->int{return n}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar text:str = outer(number(inner("42")))\n'
         'return text.to_int()\n}\n'
         'fn outer(n:int)->str{return "42"}\n'
         'fn number(value:str)->int{return value.to_int()}\n'
         'fn inner(value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar text:str = "0"\n'
         'text = make(number(42))\nreturn text.to_int()\n}\n'
         'fn make(n:int)->str{return "42"}\n'
         'fn number(n:int)->int{return n}'),
        ('fn main()->int{\nvar text:str = relay()\nreturn text.to_int()\n}\n'
         'fn relay()->str{return make(number())}\n'
         'fn make(n:int)->str{return "42"}\nfn number()->int{return 42}'),
        ('fn number()->int{return 42}\n'
         'fn main()->int{\nvar text:str = make(number())\n'
         'return text.to_int()\n}\nfn make(n:int)->str{return "42"}'),
        ('fn number(n:int)->int{return n}\n'
         'fn main()->int{\nconst text:str = make(number(42))\n'
         'return text.to_int()\n}\nfn make(n:int)->str{return "42"}'),
        ('fn number()->int{return 42}\n'
         'fn main()->int{\nvar text:str = identity(make(number()))\n'
         'return text.to_int()\n}\n'
         'fn identity(value:str)->str{return value.move()}\n'
         'fn make(n:int)->str{return "42"}'),
        ('fn number()->int{return 42}\n'
         'fn main()->int{\nvar value:str = "42"\n'
         'const text:str = choose(number(),identity(value.move()))\n'
         'return text.to_int()\n}\n'
         'fn choose(n:int,value:str)->str{return value.move()}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn number(n:int)->int{return n}\n'
         'fn main()->int{\nvar text:str = "0"\n'
         'text = make(number(42))\nreturn text.to_int()\n}\n'
         'fn make(n:int)->str{return "42"}'),
        ('fn number()->int{return 42}\n'
         'fn main()->int{\nconst text:str = forward(number())\n'
         'return text.to_int()\n}\n'
         'fn forward(n:int)->str{return make(n)}\n'
         'fn make(n:int)->str{return "42"}'),
    )
    for case_number, program in enumerate(nested_int_to_str_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generated_by = [invoke(cli, "bootstrap-compiler", source)
                        for cli in (seed, stage, next_stage)]
        assert generated_by[0] == generated_by[1] == generated_by[2], (
            case_number, generated_by)
        code, generated, error = generated_by[2]
        assert code == 0 and not error and ".clone()" not in generated, (
            case_number, code, error, generated)
        assert "__voiles_str_arg_" in generated and "v_number(s, depth + 1" in generated, (
            case_number, generated)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (case_number, invoke(native))
        public.write_text(program, encoding="utf-8")
        checked = invoke(next_stage, "check", public)
        assert checked == (0, "", ""), (case_number, program, checked)
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), (case_number, program)
        for mode in ("build", "pack"):
            exe = root / f"nested-int-str-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    invalid_nested_int_to_str_cases = (
        ('fn main()->int{\nvar text:str = identity(number())\nreturn 0\n}\n'
         'fn identity(value:str)->str{return value.move()}\nfn number()->int{return 42}'),
        ('fn main()->int{\nvar text:str = make(number())\nreturn 0\n}\n'
         'fn make(n:int)->str{return "42"}\nfn number()->str{return "42"}'),
        ('fn main()->int{\nvar text:str = make(number(1))\nreturn 0\n}\n'
         'fn make(n:int)->str{return "42"}\nfn number()->int{return 42}'),
        ('fn main()->int{\nvar text:str = make(number(missing()))\nreturn 0\n}\n'
         'fn make(n:int)->str{return "42"}\nfn number(n:int)->int{return n}'),
        ('fn main()->int{\nvar raw:str = "42"\n'
         'var text:str = choose(number(raw.move()),raw.move())\nreturn 0\n}\n'
         'fn choose(n:int,value:str)->str{return value.move()}\n'
         'fn number(value:str)->int{return value.to_int()}'),
        ('fn number()->int{return 42}\n'
         'fn main()->int{\nvar text:str = identity(number())\n'
         'return 0\n}\nfn identity(value:str)->str{return value.move()}'),
        ('fn number()->int{return 42}\n'
         'fn main()->int{\nvar text:str = make(number(1))\n'
         'return 0\n}\nfn make(n:int)->str{return "42"}'),
        ('fn number(n:int)->int{return n}\n'
         'fn main()->int{\nvar text:str = make(number("42"))\n'
         'return 0\n}\nfn make(n:int)->str{return "42"}'),
        ('fn number()->int{return 42}\n'
         'fn main()->int{\nvar text:str = make(number())\n'
         'return 0\n}\nfn make(value:str)->str{return value.move()}'),
        ('fn number()->int{return 42}\n'
         'fn main()->int{\nvar text:str = make(number())\n'
         'return 0\n}\nfn make()->str{return "42"}'),
    )
    for program in invalid_nested_int_to_str_cases:
        source.write_text("import host\n" + program, encoding="utf-8")
        rejected = [invoke(cli, "bootstrap-compiler", source)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in rejected), (program, rejected)
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program

    # 普通 ->int 呼叫的字串常值為獨立暫時擁有者，不需要 move。
    str_literal_argument_cases = (
        'fn main()->int{return decode("42")}\nfn decode(text:str)->int{return text.to_int()}',
        'fn main()->int{return decode("海龜")}\nfn decode(text:str)->int{return len(text)+40}',
        'fn main()->int{return decode(40,"2")}\nfn decode(n:int,text:str)->int{return n+text.to_int()}',
        'fn main()->int{return decode("2",40)}\nfn decode(text:str,n:int)->int{return n+text.to_int()}',
        'fn main()->int{return sum("40","2")}\nfn sum(a:str,b:str)->int{return a.to_int()+b.to_int()}',
        ('fn main()->int{\nvar raw:str = "40"\nreturn sum(raw.move(),"2")\n}\n'
         'fn sum(a:str,b:str)->int{return a.to_int()+b.to_int()}'),
    )
    for case_number, program in enumerate(str_literal_argument_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generated_by = [invoke(cli, "bootstrap-compiler", source)
                        for cli in (seed, stage, next_stage)]
        assert generated_by[0] == generated_by[1] == generated_by[2], (
            case_number, generated_by)
        code, generated, error = generated_by[2]
        assert code == 0 and not error and "String::from(" in generated and ".clone()" not in generated, (
            case_number, code, error, generated)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (case_number, invoke(native))
        public.write_text(program, encoding="utf-8")
        checked = invoke(next_stage, "check", public)
        assert checked == (0, "", ""), (case_number, program, checked)
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), (case_number, program)
        for mode in ("build", "pack"):
            exe = root / f"str-literal-argument-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    invalid_str_literal_arguments = (
        'fn main()->int{return number("42")}\nfn number(n:int)->int{return n}',
        'fn main()->int{return decode("42","0")}\nfn decode(text:str)->int{return text.to_int()}',
        'fn main()->int{return decode("42")}\nfn decode()->int{return 42}',
        'fn main()->int{return missing("42")}',
        ('fn main()->int{\nvar raw:str = "40"\nvar n:int = sum(raw.move(),"2")\n'
         'return raw.to_int()\n}\nfn sum(a:str,b:str)->int{return a.to_int()+b.to_int()}'),
    )
    for program in invalid_str_literal_arguments:
        source.write_text("import host\n" + program, encoding="utf-8")
        rejected = [invoke(cli, "bootstrap-compiler", source)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in rejected), (program, rejected)
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program

    # 普通 ->int 呼叫接收由 ->str 函式產生的獨立暫時所有者。
    # 受控巢狀呼叫實參必須先求值後借用 Machine，避免 Rust E0499。
    int_call_nested_str_cases = (
        ('fn main()->int{return decode(make())}\n'
         'fn decode(text:str)->int{return text.to_int()}\n'
         'fn make()->str{return "42"}'),
        ('fn main()->int{return decode(make(7))}\n'
         'fn decode(text:str)->int{return text.to_int()}\n'
         'fn make(n:int)->str{return "42"}'),
        ('fn main()->int{return decode(relay(make()))}\n'
         'fn decode(text:str)->int{return text.to_int()}\n'
         'fn relay(text:str)->str{return text.move()}\n'
         'fn make()->str{return "42"}'),
        ('fn main()->int{return combine(number(),make())}\n'
         'fn combine(n:int,s:str)->int{return n+s.to_int()}\n'
         'fn number()->int{return 40}\n'
         'fn make()->str{return "2"}'),
        ('fn main()->int{return combine(make(),number())}\n'
         'fn combine(s:str,n:int)->int{return n+s.to_int()}\n'
         'fn number()->int{return 40}\n'
         'fn make()->str{return "2"}'),
        ('fn main()->int{\nvar raw:str = "42"\n'
         'return decode(identity(raw.move()))\n}\n'
         'fn decode(text:str)->int{return text.to_int()}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{return 40+decode(make())-40}\n'
         'fn decode(text:str)->int{return text.to_int()}\n'
         'fn make()->str{return "42"}'),
        ('fn main()->int{return relay()}\n'
         'fn relay()->int{return decode(make())}\n'
         'fn decode(text:str)->int{return text.to_int()}\n'
         'fn make()->str{return "42"}'),
        ('fn main()->int{return decode(make(),"2")}\n'
         'fn decode(a:str,b:str)->int{return a.to_int()+b.to_int()}\n'
         'fn make()->str{return "40"}'),
        ('fn main()->int{return decode("40",make())}\n'
         'fn decode(a:str,b:str)->int{return a.to_int()+b.to_int()}\n'
         'fn make()->str{return "2"}'),
    )
    for case_number, program in enumerate(int_call_nested_str_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-compiler", source)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (
            case_number, generations)
        code, generated, error = generations[2]
        assert code == 0 and not error and "__voiles_str_arg_" in generated, (
            case_number, code, error, generated)
        assert ".clone()" not in generated and "s, depth + 1" in generated, (
            case_number, generated)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (case_number, invoke(native))
        public.write_text(program, encoding="utf-8")
        checked = invoke(next_stage, "check", public)
        assert checked == (0, "", ""), (case_number, program, checked)
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), (case_number, program)
        for mode in ("build", "pack"):
            exe = root / f"int-nested-str-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    invalid_int_call_nested_str = (
        ('fn main()->int{return decode(number())}\n'
         'fn decode(text:str)->int{return text.to_int()}\n'
         'fn number()->int{return 42}'),
        ('fn main()->int{return decode(make())}\n'
         'fn decode(text:int)->int{return text}\n'
         'fn make()->str{return "42"}'),
        ('fn main()->int{return decode(make(1))}\n'
         'fn decode(text:str)->int{return text.to_int()}\n'
         'fn make()->str{return "42"}'),
        ('fn main()->int{return decode(missing())}\n'
         'fn decode(text:str)->int{return text.to_int()}'),
        ('fn main()->int{return decode(make(),make())}\n'
         'fn decode(text:str)->int{return text.to_int()}\n'
         'fn make()->str{return "42"}'),
        ('fn main()->int{\nvar raw:str = "42"\n'
         'var n:int = decode(identity(raw.move()))\n'
         'return raw.to_int()\n}\n'
         'fn decode(text:str)->int{return text.to_int()}\n'
         'fn identity(value:str)->str{return value.move()}'),
        ('fn main()->int{\nvar raw:str = "42"\n'
         'return both(identity(raw.move()),identity(raw.move()))\n}\n'
         'fn both(a:str,b:str)->int{return a.to_int()+b.to_int()}\n'
         'fn identity(value:str)->str{return value.move()}'),
    )
    for program in invalid_int_call_nested_str:
        source.write_text("import host\n" + program, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-compiler", source)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and error
                   for code, generated, error in failures), (program, failures)
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program

    # 非巢狀的既有 int 運算實參維持原路徑，不套用型別化子集限制。
    arithmetic_argument = (
        'fn main()->int{return combine(2+3,37)}\n'
        'fn combine(a:int,b:int)->int{return a+b}'
    )
    source.write_text("import host\n" + arithmetic_argument, encoding="utf-8")
    assert all(invoke(cli, "bootstrap-compiler", source)[0] == 0
               for cli in (seed, stage, next_stage))
    public.write_text(arithmetic_argument, encoding="utf-8")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")

    # int 參數、參數值及多實參呼叫由自舉編譯器產生真 Rust，再與公開四入口比較。
    # main 刻意先於 combine，驗證名稱階段完成整份宣告後才核對前向呼叫。
    functions = "fn main()->int{ return combine(4,2) }\nfn combine(a:int,b:int)->int{ return a*10+b }"
    source.write_text("import host\n" + functions, encoding="utf-8")
    code, generated, error = invoke(next_stage, "bootstrap-compiler", source)
    assert (code, error) == (0, ""), error
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(functions, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"function-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    # 具 int 預設欄位的結構由自舉來源宣告、空建立並讀取，生成真 Rust 結構。
    structures = ("struct Box{\nvar value:int = 40\nvar extra:int = 2\n}\n"
                  "fn main()->int{\nvar b:Box = Box(extra=1,value=39,)\n"
                  "b.value = b.value+1\nb.extra = b.extra+1\nreturn b.value+b.extra\n}")
    source.write_text("import host\n" + structures, encoding="utf-8")
    generated_structs = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
    assert generated_structs[0] == generated_structs[1] == generated_structs[2]
    code, generated, error = generated_structs[2]
    assert code == 0 and not error and "struct S_Box" in generated and "v_b.f_value = " in generated
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(structures, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"struct-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    invalid_structures = (
        "struct Box{ var value:int } fn main()->int{ return 0 }",
        "struct Box{ var value:int = 1 var value:int = 2 } fn main()->int{ return 0 }",
        "struct Box{ var value:bool = 1 } fn main()->int{ return 0 }",
        "fn main()->int{ var b:Missing = Missing() return 0 }",
        "struct Box{ var value:int = 1 } struct Other{ var value:int = 2 } fn main()->int{ var b:Box = Other() return 0 }",
        "struct Box{ var value:int = 1 } fn main()->int{ var b:Box = Box() return b.missing }",
        "struct Box{ var value:int = 1 } fn main()->int{ var b:Box = Box(value=1,value=2) return 0 }",
        "struct Box{ var value:int = 1 } fn main()->int{ var b:Box = Box(missing=1) return 0 }",
    )
    for invalid in invalid_structures:
        source.write_text("import host\n" + invalid, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not output and diagnostic for code, output, diagnostic in results), results
        public.write_text(invalid, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1

    # list[int] 常值與公開 with 唯讀索引共用已解析的區域容器身分。
    lists = ("fn main()->int{\nvar xs:list[int] = [3,42]\n"
             "with xs[1] as item {\nreturn item\n}\n}")
    source.write_text("import host\n" + lists, encoding="utf-8")
    generated_lists = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
    assert generated_lists[0] == generated_lists[1] == generated_lists[2]
    code, generated, error = generated_lists[2]
    assert (code == 0 and not error and "Vec<i64> = vec![" in generated
            and "v_xs.get(i)" in generated)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(lists, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"list-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    # with 每層保存完整詞彙名稱表；區塊內 int 宣告只在借用區塊有效。
    with_scoped_int_cases = (
        "fn main()->int{var xs:list[int] = [40]\n"
        "with xs[0] as item {const delta:int = 2\nreturn item+delta}}",
        'fn main()->int{var entries:dict{str,int} = {"答案":40}\n'
        'with entries["答案"] as item {var delta:int = 1\ndelta = delta+1\nreturn item+delta}}',
        "fn main()->int{var matrix:list[list[int]] = [[39]]\n"
        "with matrix[0] as row {with row[0] as item {var delta:int = 3\nreturn item+delta}}}",
    )
    for case_number, program in enumerate(with_scoped_int_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-compiler", source)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (program, generations)
        code, generated, diagnostic = generations[2]
        assert code == 0 and not diagnostic, (program, code, generated, diagnostic)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), program
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public) == (0, "", ""), program
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), program
        for mode in ("build", "pack"):
            exe = root / f"with-scoped-int-{case_number}-{mode}"
            assert invoke(next_stage, mode, public, "-o", exe) == (0, "", ""), program
            assert invoke(exe) == (42, "", ""), program

    with_scoped_int_rejections = (
        "fn main()->int{var xs:list[int] = [42]\n"
        "with xs[0] as item {var item:int = 0\nreturn item}}",
        "fn main()->int{var xs:list[int] = [42]\n"
        "with xs[0] as item {var delta:int = delta+1\nreturn item}}",
        'fn main()->int{var entries:dict{str,int} = {"答案":42}\n'
        'with entries["答案"] as item {const delta:int = 0\ndelta = 1\nreturn item}}',
    )
    for case_number, program in enumerate(with_scoped_int_rejections):
        source.write_text("import host\n" + program, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-compiler", source)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (program, failures)
        public.write_text(program, encoding="utf-8")
        for mode in ("check", "run", "build", "pack"):
            output = root / f"with-scoped-int-rejected-{case_number}-{mode}"
            result = invoke(next_stage, mode, public, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, public)
            assert result[0] == 1, (program, mode, result)

    # with 的唯讀別名只借用清單／字典元素；無別名關係的字串可以明確
    # 移交。外層持有者須於區塊出口前重建，區塊內新持有者則由 RAII 清理。
    with_string_move_cases = (
        ('fn main()->int{var xs:list[int] = [40]\nvar text:str = "0"\n'
         'with xs[0] as item {var taken:str = text.move()\ntext = "2"\n'
         'return item+text.to_int()}}'),
        ('fn main()->int{var entries:dict{str,int} = {"答案":40}\n'
         'var text:str = "0"\nwith entries["答案"] as item {'
         'var taken:str = text.move()\ntext = "2"\nreturn item+text.to_int()}}'),
        ('fn main()->int{var matrix:list[list[int]] = [[39]]\nvar text:str = "0"\n'
         'with matrix[0] as row {with row[0] as item {'
         'var taken:str = text.move()\ntext = "3"\nreturn item+text.to_int()}}}'),
        ('fn consume(text:str)->int{return len(text)}\nfn main()->int{'
         'var xs:list[int] = [40]\nvar text:str = "A"\nwith xs[0] as item {'
         'var size:int = consume(text.move())\ntext = "1"\n'
         'return item+size+text.to_int()}}'),
        ('fn main()->int{var xs:list[int] = [41]\nwith xs[0] as item {'
         'var local:str = "A"\nvar taken:str = local.move()\nreturn item+len(taken)}}'),
    )
    for case_number, program in enumerate(with_string_move_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-compiler", source)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (program, generations)
        code, generated, diagnostic = generations[2]
        assert (code == 0 and not diagnostic and ".clone()" not in generated), (
            program, code, generated, diagnostic)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), program
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public) == (0, "", ""), program
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), program
        for mode in ("build", "pack"):
            exe = root / f"with-string-move-{case_number}-{mode}"
            assert invoke(next_stage, mode, public, "-o", exe) == (0, "", ""), program
            assert invoke(exe) == (42, "", ""), program

    with_string_move_rejections = (
        ('fn main()->int{var xs:list[int] = [42]\nvar text:str = "42"\n'
         'with xs[0] as item {var taken:str = text.move()\nreturn item}}'),
        ('fn main()->int{var entries:dict{str,int} = {"答案":42}\nvar text:str = "42"\n'
         'with entries["答案"] as item {var taken:str = text.move()\nreturn item}}'),
        ('fn main()->int{var xs:list[int] = [42]\nvar text:str = "42"\n'
         'with xs[0] as item {var taken:str = text.move()\n'
         'var value:int = text.to_int()\ntext = "42"\nreturn item}}'),
        ('fn main()->int{var xs:list[int] = [42]\nconst text:str = "42"\n'
         'with xs[0] as item {var taken:str = text.move()\nreturn item}}'),
        # 字串能力不得放寬被借用容器本身的修改限制。
        ('fn main()->int{var xs:list[int] = [41]\nvar text:str = "A"\n'
         'with xs[0] as item {var taken:str = text.move()\ntext = "A"\n'
         'return xs.append(42)}}'),
        # 外層 with 的恢復證據不得穿透可能在重建前故障的 try 保護臂。
        ('fn main()->int{var xs:list[int] = [42]\nvar text:str = "42"\n'
         'with xs[0] as item {try{var taken:str = text.move()\ntext = "42"\n'
         'var probe:int = 1/0}except EvaluationError{text = "42"}\nreturn item}}'),
    )
    for case_number, program in enumerate(with_string_move_rejections):
        source.write_text("import host\n" + program, encoding="utf-8")
        failures = [invoke(cli, "bootstrap-compiler", source)
                    for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and diagnostic
                   for code, generated, diagnostic in failures), (program, failures)
        public.write_text(program, encoding="utf-8")
        for mode in ("check", "run", "build", "pack"):
            output = root / f"with-string-move-rejected-{case_number}-{mode}"
            result = invoke(next_stage, mode, public, "-o", output) \
                if mode in ("build", "pack") else invoke(next_stage, mode, public)
            assert result[0] == 1, (program, mode, result)

    mutations = "fn main()->int{\nvar xs:list[int] = [39]\nreturn xs.append(40)+xs.pop()\n}"
    source.write_text("import host\n" + mutations, encoding="utf-8")
    generated_mutations = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
    assert generated_mutations[0] == generated_mutations[1] == generated_mutations[2]
    code, generated, error = generated_mutations[2]
    assert code == 0 and not error and ".push(40i64)" in generated and ".pop()" in generated
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(mutations, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"list-mutation-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    dictionaries = ('fn main()->int{\nvar empty:dict{str,int} = {}\n'
                    'var entries:dict{str,int} = {"甲":40,"乙":2}\n'
                    'return len(empty)+len(entries)+40\n}')
    source.write_text("import host\n" + dictionaries, encoding="utf-8")
    generated_dicts = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
    assert generated_dicts[0] == generated_dicts[1] == generated_dicts[2]
    code, generated, error = generated_dicts[2]
    assert (code == 0 and not error and "Vec<(&'static str, i64)>" in generated
            and '"甲"' in generated and ".len() as i64" in generated)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(dictionaries, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"dict-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    dict_lookup = ('fn main()->int{\nvar entries:dict{str,int} = {"答案":40}\n'
                   'with entries["答案"] as item {\nreturn item+2\n}\n}')
    source.write_text("import host\n" + dict_lookup, encoding="utf-8")
    generated_lookup = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
    assert generated_lookup[0] == generated_lookup[1] == generated_lookup[2]
    code, generated, error = generated_lookup[2]
    assert (code == 0 and not error and '.find(|(k, _)| *k == "答案")' in generated
            and "字典查找缺少鍵" in generated)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(dict_lookup, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"dict-lookup-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    dict_set = ('fn main()->int{\nvar entries:dict{str,int} = {"既有":1}\n'
                'return entries.set("既有",9)+entries.set("新增",2)+39\n}')
    source.write_text("import host\n" + dict_set, encoding="utf-8")
    generated_set = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
    assert generated_set[0] == generated_set[1] == generated_set[2]
    code, generated, error = generated_set[2]
    assert (code == 0 and not error and ".iter_mut().find" in generated
            and '.push(("新增", v_dict_value))' in generated)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(dict_set, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"dict-set-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    invalid_dicts = (
        'fn main()->int{ var xs:dict{str,int} = {1:2} return 0 }',
        'fn main()->int{ var xs:dict{str,int} = {"a":true} return 0 }',
        'fn main()->int{ var xs:dict{str,int} = {"a":1,"a":2} return 0 }',
        'fn main()->int{ var xs:dict{str,int} = {"a" 1} return 0 }',
        'fn main()->int{ var xs:dict{str,int} = {"a":1,} return 0 }',
        'fn main()->int{ var xs:dict{str,int} = {"a":1} with xs[1] as item { return item } return 0 }',
        'fn main()->int{ var xs:dict{str,int} = {"a":1} with xs["a"] as xs { return xs } return 0 }',
        'fn main()->int{ with missing["a"] as item { return item } return 0 }',
        'fn main()->int{ var xs:dict{str,int} = {} return xs.set(1,2) }',
        'fn main()->int{ var xs:dict{str,int} = {} return xs.set("a",true) }',
        'fn main()->int{ var xs:dict{str,int} = {} return xs.set("a") }',
        'fn main()->int{ var xs:dict{str,int} = {} return xs.set("a",1,2) }',
        'fn main()->int{ var xs:dict{str,int} = {"a":1} with xs["a"] as item { return xs.set("b",2) } }',
    )
    for invalid in invalid_dicts:
        source.write_text("import host\n" + invalid, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not output and diagnostic for code, output, diagnostic in results), results
        public.write_text(invalid, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1

    missing_key = ('fn main()->int{\nvar entries:dict{str,int} = {"有":1}\n'
                   'with entries["無"] as item {\nreturn item\n}\n}')
    source.write_text("import host\n" + missing_key, encoding="utf-8")
    generated_missing_key = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
    assert generated_missing_key[0] == generated_missing_key[1] == generated_missing_key[2]
    code, generated, error = generated_missing_key[2]
    assert code == 0 and not error and "字典查找缺少鍵" in generated
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native)[0] == 1
    public.write_text(missing_key, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public)[0] == 1
    for mode in ("build", "pack"):
        exe = root / f"dict-missing-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe)[0] == 1

    nested_lists = ('fn main()->int{\nvar matrix:list[list[int]] = [[1,2],[],[42]]\n'
                    'with matrix[0] as row {\nreturn len(row)+40\n}\n}')
    source.write_text("import host\n" + nested_lists, encoding="utf-8")
    generated_nested = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
    assert generated_nested[0] == generated_nested[1] == generated_nested[2]
    code, generated, error = generated_nested[2]
    assert (code == 0 and not error and "Vec<Vec<i64>>" in generated
            and "vec![vec![1i64,2i64],vec![],vec![42i64]]" in generated
            and "let v_row: &Vec<i64>" in generated)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(nested_lists, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"nested-list-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    nested_index = ('fn main()->int{\nvar matrix:list[list[int]] = [[1,2],[42]]\n'
                    'with matrix[0] as row {\nwith row[1] as item {\n'
                    'return item+40\n}\n}\n}')
    source.write_text("import host\n" + nested_index, encoding="utf-8")
    generated_nested_index = [invoke(cli, "bootstrap-compiler", source)
                              for cli in (seed, stage, next_stage)]
    assert generated_nested_index[0] == generated_nested_index[1] == generated_nested_index[2]
    code, generated, error = generated_nested_index[2]
    assert (code == 0 and not error and generated.count(".get(i)") == 2
            and "let v_row: &Vec<i64>" in generated
            and "let v_item: i64" in generated)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(nested_index, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"nested-index-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    invalid_nested_lists = (
        "fn main()->int{ var xs:list[list[int]] = [[true]] return 0 }",
        "fn main()->int{ var xs:list[list[int]] = [1] return 0 }",
        "fn main()->int{ var xs:list[list[int]] = [[1,]] return 0 }",
        "fn main()->int{ var xs:list[list[int]] = [[1],] return 0 }",
        "fn main()->int{ var xs:list[list[int]] = [[1]] with xs[0] as xs { return len(xs) } return 0 }",
        "fn main()->int{ var xs:list[list[int]] = [[1]] with xs[0] as row { return row.append(2) } }",
        "fn main()->int{ var xs:list[list[int]] = [[1]] with xs[0] as row { with row[0] as row { return row } } }",
        "fn main()->int{ var xs:list[list[int]] = [[1]] with xs[0] as row { with row[0] as item { with item[0] as value { return value } } } }",
    )
    for invalid in invalid_nested_lists:
        source.write_text("import host\n" + invalid, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not output and diagnostic for code, output, diagnostic in results), results
        public.write_text(invalid, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1

    missing_row = ('fn main()->int{\nvar matrix:list[list[int]] = [[1]]\n'
                   'with matrix[2] as row {\nreturn len(row)\n}\n}')
    source.write_text("import host\n" + missing_row, encoding="utf-8")
    generated_missing_row = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
    assert generated_missing_row[0] == generated_missing_row[1] == generated_missing_row[2]
    code, generated, error = generated_missing_row[2]
    assert code == 0 and not error and "清單索引越界" in generated
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native)[0] == 1
    public.write_text(missing_row, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public)[0] == 1
    for mode in ("build", "pack"):
        exe = root / f"nested-list-missing-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe)[0] == 1

    missing_item = ('fn main()->int{\nvar matrix:list[list[int]] = [[1]]\n'
                    'with matrix[0] as row {\nwith row[4] as item {\n'
                    'return item\n}\n}\n}')
    source.write_text("import host\n" + missing_item, encoding="utf-8")
    generated_missing_item = [invoke(cli, "bootstrap-compiler", source)
                              for cli in (seed, stage, next_stage)]
    assert generated_missing_item[0] == generated_missing_item[1] == generated_missing_item[2]
    code, generated, error = generated_missing_item[2]
    assert code == 0 and not error and generated.count("清單索引越界") == 2
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native)[0] == 1
    public.write_text(missing_item, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public)[0] == 1
    for mode in ("build", "pack"):
        exe = root / f"nested-item-missing-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe)[0] == 1

    nested_dict = ('fn main()->int{\nvar empty:dict{str,list[int]} = {}\n'
                   'var rows:dict{str,list[int]} = {"主":[1,2],"空":[]}\n'
                   'with rows["主"] as row {\nwith row[1] as item {\n'
                   'return item+len(empty)+40\n}\n}\n}')
    source.write_text("import host\n" + nested_dict, encoding="utf-8")
    generated_nested_dict = [invoke(cli, "bootstrap-compiler", source)
                             for cli in (seed, stage, next_stage)]
    assert generated_nested_dict[0] == generated_nested_dict[1] == generated_nested_dict[2]
    code, generated, error = generated_nested_dict[2]
    assert (code == 0 and not error and "Vec<(&'static str, Vec<i64>)>" in generated
            and "let v_empty: Vec<(&'static str, Vec<i64>)> = vec![]" in generated
            and '("主",vec![1i64,2i64]),("空",vec![])' in generated
            and "let v_row: &Vec<i64>" in generated
            and "let v_item: i64" in generated)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(nested_dict, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"nested-dict-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    invalid_nested_dicts = (
        'fn main()->int{ var xs:dict{str,list[int]} = {1:[2]} return 0 }',
        'fn main()->int{ var xs:dict{str,list[int]} = {"a":[true]} return 0 }',
        'fn main()->int{ var xs:dict{str,list[int]} = {"a":1} return 0 }',
        'fn main()->int{ var xs:dict{str,list[int]} = {"a":[1],"a":[]} return 0 }',
        'fn main()->int{ var xs:dict{str,list[int]} = {"a":[1],} return 0 }',
        'fn main()->int{ var xs:dict{str,list[int]} = {"a":[1]} with xs["a"] as row { return row.append(2) } }',
        'fn main()->int{ var xs:dict{str,list[int]} = {"a":[1]} return xs.set("a",2) }',
        'fn main()->int{ var xs:dict{str,list[int]} = {"a":[1]} with xs["a"] as row { with row[0] as row { return row } } }',
    )
    for invalid in invalid_nested_dicts:
        source.write_text("import host\n" + invalid, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not output and diagnostic for code, output, diagnostic in results), results
        public.write_text(invalid, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1

    missing_nested_key = ('fn main()->int{\nvar rows:dict{str,list[int]} = {"有":[1]}\n'
                          'with rows["無"] as row {\nreturn len(row)\n}\n}')
    source.write_text("import host\n" + missing_nested_key, encoding="utf-8")
    generated_missing_nested_key = [invoke(cli, "bootstrap-compiler", source)
                                    for cli in (seed, stage, next_stage)]
    assert generated_missing_nested_key[0] == generated_missing_nested_key[1] == generated_missing_nested_key[2]
    code, generated, error = generated_missing_nested_key[2]
    assert code == 0 and not error and "字典查找缺少鍵" in generated
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native)[0] == 1
    public.write_text(missing_nested_key, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public)[0] == 1
    for mode in ("build", "pack"):
        exe = root / f"nested-dict-missing-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe)[0] == 1

    integer_match = ('fn main()->int{\nmatch(2+3){\ncase 4{ return 1 }\n'
                     'case 5{ return 42 }\ncase _{ return 0 }\n}\n}')
    source.write_text("import host\n" + integer_match, encoding="utf-8")
    generated_matches = [invoke(cli, "bootstrap-compiler", source)
                         for cli in (seed, stage, next_stage)]
    assert generated_matches[0] == generated_matches[1] == generated_matches[2]
    code, generated, error = generated_matches[2]
    assert (code == 0 and not error and "match 2i64.checked_add(3i64)" in generated
            and "4i64 =>" in generated and "5i64 =>" in generated
            and "_ =>" in generated and generated.count("match 2i64") == 1)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(integer_match, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"integer-match-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    negative_match = ('fn main()->int{\nmatch(0-1){\ncase -1{ return 42 }\n}\n'
                      'return 0\n}')
    source.write_text("import host\n" + negative_match, encoding="utf-8")
    generated_negative_matches = [invoke(cli, "bootstrap-compiler", source)
                                  for cli in (seed, stage, next_stage)]
    assert generated_negative_matches[0] == generated_negative_matches[1] == generated_negative_matches[2]
    code, generated, error = generated_negative_matches[2]
    assert code == 0 and not error and "-1i64 =>" in generated and "_ => {}," in generated
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(negative_match, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")

    boolean_match = ('fn main()->int{\nmatch(true){\ncase false{ return 1 }\n'
                     'case true{ return 42 }\n}\n}')
    source.write_text("import host\n" + boolean_match, encoding="utf-8")
    generated_boolean_matches = [invoke(cli, "bootstrap-compiler", source)
                                 for cli in (seed, stage, next_stage)]
    assert generated_boolean_matches[0] == generated_boolean_matches[1] == generated_boolean_matches[2]
    code, generated, error = generated_boolean_matches[2]
    assert (code == 0 and not error and "match true" in generated
            and "false =>" in generated and "true =>" in generated
            and "_ => {}," not in generated and generated.count("match true") == 1)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(boolean_match, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"boolean-match-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    boolean_fallthrough = ('fn main()->int{\nmatch(false){\ncase true{ return 1 }\n}\n'
                           'return 42\n}')
    source.write_text("import host\n" + boolean_fallthrough, encoding="utf-8")
    generated_boolean_fallthrough = [invoke(cli, "bootstrap-compiler", source)
                                     for cli in (seed, stage, next_stage)]
    assert generated_boolean_fallthrough[0] == generated_boolean_fallthrough[1] == generated_boolean_fallthrough[2]
    code, generated, error = generated_boolean_fallthrough[2]
    assert code == 0 and not error and "_ => {}," in generated
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(boolean_fallthrough, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")

    # 互斥 case 各自宣告相同名稱不衝突，名稱也不可從前一臂洩漏至下一臂。
    scoped_match = ('fn main()->int{\nmatch(1){\ncase 0{\n'
                    'const text:str = "0"\nreturn text.to_int()\n}\n'
                    'case 1{\nconst text:str = "42"\nreturn text.to_int()\n}\n}\n'
                    'return 1\n}')
    source.write_text("import host\n" + scoped_match, encoding="utf-8")
    match_scopes = [invoke(cli, "bootstrap-compiler", source)
                    for cli in (seed, stage, next_stage)]
    assert match_scopes[0] == match_scopes[1] == match_scopes[2]
    code, generated, error = match_scopes[2]
    assert code == 0 and not error and generated.count("let v_text: String = String::from(") == 2
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(scoped_match, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"scoped-match-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    # match 各臂可移交外層字串，但每條可達出口都必須在臂內重建來源。
    # 涵蓋萬用臂、窮盡 bool 與非窮盡未命中路徑；生成及原生後端皆不 clone。
    match_string_move_cases = (
        ('fn main()->int{\nvar item:str = "0"\nmatch(1){\n'
         'case 0{var left:str = item.move()\nitem = "0"}\n'
         'case _{var right:str = item.move()\nitem = "42"}\n}\n'
         'return item.to_int()\n}'),
        ('fn consume(text:str)->int{return len(text)}\nfn main()->int{\n'
         'var item:str = "A"\nvar n:int = 0\nmatch(true){\n'
         'case true{n = consume(item.move())\nitem = "40"}\n'
         'case false{n = consume(item.move())\nitem = "0"}\n}\n'
         'return item.to_int()+n+1\n}'),
        ('fn main()->int{\nvar item:str = "0"\nmatch(1){\n'
         'case 1{var taken:str = item.move()\nitem = "42"}\n}\n'
         'return item.to_int()\n}'),
    )
    for case_number, program in enumerate(match_string_move_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-compiler", source)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (
            case_number, generations)
        code, generated, error = generations[2]
        assert code == 0 and not error and "match " in generated, (
            case_number, code, error, generated)
        assert ".clone()" not in generated and "v_item" in generated, (
            case_number, generated)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (case_number, invoke(native))
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public) == (0, "", ""), case_number
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), case_number
        for mode in ("build", "pack"):
            exe = root / f"match-string-move-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    invalid_match_string_move = (
        ('fn main()->int{var item:str = "42"\nmatch(1){\n'
         'case 1{var left:str = item.move()}case _{var right:str = item.move()}\n}\nreturn 0}'),
        ('fn main()->int{var item:str = "42"\nmatch(true){\n'
         'case true{var left:str = item.move()\nitem = "42"}\n'
         'case false{var right:str = item.move()}\n}\nreturn 0}'),
        ('fn main()->int{var item:str = "42"\nmatch(1){\n'
         'case 1{var taken:str = item.move()}\n}\nreturn 0}'),
        ('fn main()->int{var item:str = "42"\nmatch(1){\n'
         'case 1{var taken:str = item.move()\nvar n:int = item.to_int()\nitem = "42"}\n'
         'case _{item = "42"}\n}\nreturn item.to_int()}'),
    )
    for program in invalid_match_string_move:
        source.write_text("import host\n" + program, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source)
                   for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and error
                   for code, generated, error in results), (program, results)
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program

    # while 可能執行零次或多次，因此外層字串只可在同一輪內明確移交並
    # 重新建立。break／continue 也必須在轉移控制前恢復入口持有集合。
    while_string_move_cases = (
        ('fn main()->int{\nvar item:str = "0"\nvar n:int = 0\n'
         'while(n<1){var taken:str = item.move()\nitem = "42"\nn = n+1}\n'
         'return item.to_int()\n}'),
        ('fn consume(text:str)->int{return len(text)}\nfn main()->int{\n'
         'var item:str = "A"\nvar n:int = 0\nvar size:int = 0\n'
         'while(n<1){size = consume(item.move())\nitem = "40"\nn = n+1}\n'
         'return item.to_int()+size+1\n}'),
        ('fn main()->int{\nvar item:str = "0"\nvar n:int = 0\n'
         'while(n<1){var taken:str = item.move()\nitem = "42"\nn = n+1\ncontinue}\n'
         'return item.to_int()\n}'),
        ('fn main()->int{\nvar item:str = "0"\nvar outer:int = 0\n'
         'while(outer<1){var inner:int = 0\nwhile(inner<1){'
         'var taken:str = item.move()\nitem = "42"\ninner = inner+1}\n'
         'outer = outer+1}\nreturn item.to_int()\n}'),
    )
    for case_number, program in enumerate(while_string_move_cases):
        source.write_text("import host\n" + program, encoding="utf-8")
        generations = [invoke(cli, "bootstrap-compiler", source)
                       for cli in (seed, stage, next_stage)]
        assert generations[0] == generations[1] == generations[2], (
            case_number, generations)
        code, generated, error = generations[2]
        assert code == 0 and not error and "while " in generated, (
            case_number, code, error, generated)
        assert ".clone()" not in generated and "v_item" in generated, (
            case_number, generated)
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", ""), (case_number, invoke(native))
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public) == (0, "", ""), case_number
        assert invoke(next_stage, "run", public) == (0, "42\n", ""), case_number
        for mode in ("build", "pack"):
            exe = root / f"while-string-move-{case_number}-{mode}"
            built = invoke(next_stage, mode, public, "-o", exe)
            assert built == (0, "", ""), (case_number, mode, built)
            assert invoke(exe) == (42, "", ""), (case_number, mode)

    invalid_while_string_move = (
        # 迴圈可能零次執行，不能把本體留下的 moved 狀態帶往出口。
        ('fn main()->int{var item:str = "42"\nvar n:int = 0\n'
         'while(n<1){var taken:str = item.move()\nn = n+1}\nreturn 0}'),
        # break 與 continue 都是本輪的可達出口，控制轉移前必須重建。
        ('fn main()->int{var item:str = "42"\nwhile(1==1){'
         'var taken:str = item.move()\nbreak}\nreturn 0}'),
        ('fn main()->int{var item:str = "42"\nvar n:int = 0\nwhile(n<1){'
         'var taken:str = item.move()\nn = n+1\ncontinue}\nreturn 0}'),
        # 不可變擁有者無法在每輪移交後重新初始化。
        ('fn main()->int{const item:str = "42"\nvar n:int = 0\nwhile(n<1){'
         'var taken:str = item.move()\nn = n+1}\nreturn 0}'),
        # 重建前仍不可讀取已移交的來源。
        ('fn main()->int{var item:str = "42"\nvar n:int = 0\nwhile(n<1){'
         'var taken:str = item.move()\nvar value:int = item.to_int()\n'
         'item = "42"\nn = n+1}\nreturn item.to_int()}'),
    )
    for program in invalid_while_string_move:
        source.write_text("import host\n" + program, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source)
                   for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not generated and error
                   for code, generated, error in results), (program, results)
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1, program

    evaluation_exception = ('fn main()->int{\ntry{\nreturn 1/0\n}\n'
                            'except EvaluationError{\nreturn 42\n}\n}')
    source.write_text("import host\n" + evaluation_exception, encoding="utf-8")
    generated_exceptions = [invoke(cli, "bootstrap-compiler", source)
                            for cli in (seed, stage, next_stage)]
    assert generated_exceptions[0] == generated_exceptions[1] == generated_exceptions[2]
    code, generated, error = generated_exceptions[2]
    assert (code == 0 and not error and "match (|| -> R" in generated
            and "Err(Fault::Overflow)" in generated
            and "Err(error) => return Err(error)" in generated)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(evaluation_exception, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"evaluation-exception-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    exception_message = ('fn main()->int{\ntry{\nreturn 1/0\n}\n'
                         'except EvaluationError as msg{\nreturn len(msg)+38\n}\n}')
    source.write_text("import host\n" + exception_message, encoding="utf-8")
    generated_messages = [invoke(cli, "bootstrap-compiler", source)
                          for cli in (seed, stage, next_stage)]
    assert generated_messages[0] == generated_messages[1] == generated_messages[2]
    code, generated, error = generated_messages[2]
    assert (code == 0 and not error and 'let v_msg: &\'static str = "運算失敗"' in generated
            and "::len(&v_msg)" in generated)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(exception_message, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"exception-message-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    conversion_exception = ('fn main()->int{\nconst text:str = "水母"\n'
                            'try{\nreturn text.to_int()\n}\n'
                            'except TypeConversationError{\nreturn 42\n}\n}')
    source.write_text("import host\n" + conversion_exception, encoding="utf-8")
    generated_conversions = [invoke(cli, "bootstrap-compiler", source)
                             for cli in (seed, stage, next_stage)]
    assert generated_conversions[0] == generated_conversions[1] == generated_conversions[2]
    code, generated, error = generated_conversions[2]
    assert (code == 0 and not error and 'let v_text: String = String::from("水母")' in generated
            and "v_text.parse::<i64>()" in generated
            and "Err(Fault::Conversion)" in generated)
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(conversion_exception, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"conversion-exception-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    conversion_message = ('fn main()->int{\nconst text:str = "x"\n'
                          'try{\nreturn text.to_int()\n}\n'
                          'except TypeConversationError as msg{\nreturn len(msg)+36\n}\n}')
    successful_conversion = ('fn main()->int{\nconst text:str = "42"\n'
                             'try{\nreturn text.to_int()\n}\n'
                             'except TypeConversationError{\nreturn 1\n}\n}')
    for program in (conversion_message, successful_conversion):
        source.write_text("import host\n" + program, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
        assert results[0] == results[1] == results[2]
        code, generated, error = results[2]
        assert code == 0 and not error
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", "")
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public) == (0, "", "")
        assert invoke(next_stage, "run", public) == (0, "42\n", "")

    mismatched_conversion = ('fn main()->int{\nconst text:str = "x"\n'
                             'try{\nreturn text.to_int()\n}\n'
                             'except EvaluationError{\nreturn 42\n}\n}')
    source.write_text("import host\n" + mismatched_conversion, encoding="utf-8")
    mismatch_results = [invoke(cli, "bootstrap-compiler", source)
                        for cli in (seed, stage, next_stage)]
    assert mismatch_results[0] == mismatch_results[1] == mismatch_results[2]
    code, generated, error = mismatch_results[2]
    assert code == 0 and not error and "Err(Fault::Overflow)" in generated
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native)[0] == 1
    public.write_text(mismatched_conversion, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public)[0] == 1

    successful_try = ('fn main()->int{\ntry{\nreturn 42\n}\n'
                      'except EvaluationError{\nreturn 1\n}\n}')
    nested_exception = ('fn main()->int{\ntry{\ntry{\nreturn 9223372036854775807+1\n}\n'
                        'except EvaluationError{\nreturn 42\n}\n}\n'
                        'except EvaluationError{\nreturn 1\n}\n}')
    for program in (successful_try, nested_exception):
        source.write_text("import host\n" + program, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
        assert results[0] == results[1] == results[2]
        code, generated, error = results[2]
        assert code == 0 and not error
        rust_source.write_text(
            "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
            "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
            + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
            encoding="utf-8")
        subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
        assert invoke(native) == (42, "", "")
        public.write_text(program, encoding="utf-8")
        assert invoke(next_stage, "check", public) == (0, "", "")
        assert invoke(next_stage, "run", public) == (0, "42\n", "")

    # 自舉產生器的 try 保護臂、處理臂須與公開靜態檢查使用相同詞彙作用域。
    # 兩個獨立臂可以各自宣告同名 str；不能把名稱從一個臂洩漏到另一個臂。
    scoped_strings = ('fn main()->int{\ntry{\nconst text:str = "非數字"\n'
                      'return text.to_int()\n}\nexcept TypeConversationError{\n'
                      'const text:str = "42"\nreturn text.to_int()\n}\n}')
    source.write_text("import host\n" + scoped_strings, encoding="utf-8")
    scoped_generated = [invoke(cli, "bootstrap-compiler", source)
                        for cli in (seed, stage, next_stage)]
    assert scoped_generated[0] == scoped_generated[1] == scoped_generated[2]
    code, generated, error = scoped_generated[2]
    assert code == 0 and not error and generated.count("let v_text: String = String::from(") == 2
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Conversion,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native) == (42, "", "")
    public.write_text(scoped_strings, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public) == (0, "42\n", "")
    for mode in ("build", "pack"):
        exe = root / f"scoped-exception-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe) == (42, "", "")

    invalid_exceptions = (
        "fn main()->int{ try{ return 1 } return 0 }",
        "fn main()->int{ try{ return 1 } except Unknown{ return 2 } }",
        'fn main()->int{ try{ return 1/0 } except EvaluationError as msg{ msg = "x" return 0 } }',
        "fn main()->int{ try{ return 1 } except EvaluationError as msg{ return 0 } return len(msg) }",
        'fn main()->int{ try{ const secret:str = "x" return secret.to_int() } '
        'except TypeConversationError{ return secret.to_int() } }',
        'fn main()->int{ try{ return 1 } except EvaluationError{ '
        'const hidden:str = "42" return hidden.to_int() } return hidden.to_int() }',
        'fn main()->int{ try{ const private:str = "42" return private.to_int() } '
        'except EvaluationError{ return 0 } return private.to_int() }',
    )
    for invalid in invalid_exceptions:
        source.write_text("import host\n" + invalid, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not output and diagnostic for code, output, diagnostic in results), results
        public.write_text(invalid, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1

    invalid_matches = (
        'fn main()->int{ match(1){ case 0{ const secret:str = "42" '
        'return secret.to_int() } case 1{ return secret.to_int() } } return 0 }',
        'fn main()->int{ match(1){ case 0{ const local:str = "42" '
        'return local.to_int() } } return local.to_int() }',
        "fn main()->int{ match(1){} return 0 }",
        "fn main()->int{ match(1){ case 1{ return 0 } case 0x1{ return 1 } } return 0 }",
        "fn main()->int{ match(1){ case true{ return 1 } } return 0 }",
        "fn main()->int{ match(true){ case 1{ return 1 } } return 0 }",
        "fn main()->int{ match(true){ case true{ return 1 } case true{ return 0 } } }",
        "fn main()->int{ match(true){ case true{ return 1 } case false{ return 0 } case _{ return 2 } } }",
        "fn main()->int{ match(1){ case 1+0{ return 1 } } return 0 }",
        "fn main()->int{ match(1){ case _{ return 0 } case 1{ return 1 } } }",
    )
    for invalid in invalid_matches:
        source.write_text("import host\n" + invalid, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not output and diagnostic for code, output, diagnostic in results), results
        public.write_text(invalid, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1

    invalid_lists = (
        "fn main()->int{ var xs:list[int] = [true] return 0 }",
        "fn main()->int{ var xs:list[int] = [1,] return 0 }",
        "fn main()->int{ return len(xs) }",
        "fn main()->int{ var xs:list[int] = [1,2 return 0 }",
        "fn main()->int{ var xs:list[int] = [] var xs:list[int] = [] return 0 }",
        "fn main()->int{ var xs:list[int] = [] return xs.append(true) }",
        "fn main()->int{ var xs:list[int] = [] return xs.append() }",
        "fn main()->int{ var xs:list[int] = [1] return xs.pop(1) }",
        "fn main()->int{ var xs:list[int] = [1] with missing[0] as item { return item } return 0 }",
        "fn main()->int{ var xs:list[int] = [1] with xs[0] as xs { return xs } return 0 }",
        "fn main()->int{ var xs:list[int] = [1] with xs[0] as item { return xs.append(2) } }",
        "fn main()->int{ var xs:list[int] = [1] with xs[0] as item { return xs.pop() } }",
    )
    for invalid in invalid_lists:
        source.write_text("import host\n" + invalid, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not output and diagnostic for code, output, diagnostic in results), results
        public.write_text(invalid, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1

    # 越界是已通過靜態檢查後的執行期錯誤，三代生成物與公開兩種產物都必須失敗。
    missing_item = ("fn main()->int{\nvar xs:list[int] = [1]\n"
                    "with xs[2] as item {\nreturn item\n}\n}")
    source.write_text("import host\n" + missing_item, encoding="utf-8")
    generated_missing = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
    assert generated_missing[0] == generated_missing[1] == generated_missing[2]
    code, generated, error = generated_missing[2]
    assert code == 0 and not error and "清單索引越界" in generated
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native)[0] == 1
    public.write_text(missing_item, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public)[0] == 1
    for mode in ("build", "pack"):
        exe = root / f"list-missing-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe)[0] == 1

    empty_pop = "fn main()->int{\nvar xs:list[int] = []\nreturn xs.pop()\n}"
    source.write_text("import host\n" + empty_pop, encoding="utf-8")
    generated_empty = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
    assert generated_empty[0] == generated_empty[1] == generated_empty[2]
    code, generated, error = generated_empty[2]
    assert code == 0 and not error and "清單為空" in generated
    rust_source.write_text(
        "type R=Result<i64,Fault>; enum Fault{Overflow,Syntax(String)} struct Machine; "
        "impl Machine{fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}\n"
        + generated + "fn main(){std::process::exit(v_main(&mut Machine,0).unwrap_or(1) as i32)}",
        encoding="utf-8")
    subprocess.run(["rustc", "--edition=2021", rust_source, "-o", native], check=True)
    assert invoke(native)[0] == 1
    public.write_text(empty_pop, encoding="utf-8")
    assert invoke(next_stage, "check", public) == (0, "", "")
    assert invoke(next_stage, "run", public)[0] == 1
    for mode in ("build", "pack"):
        exe = root / f"list-empty-{mode}"
        assert invoke(next_stage, mode, public, "-o", exe) == (0, "", "")
        assert invoke(exe)[0] == 1

    for invalid in (
        "fn bad(a:bool)->int{ return 0 }",
        "fn bad(a:int,)->int{ return a }",
        "fn bad(a:int)->int{ return a }\nfn main()->int{ return bad(1,) }",
    ):
        source.write_text("import host\n" + invalid, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not output and diagnostic for code, output, diagnostic in results), results

    # 名稱階段在整份宣告完成後核對，允許前向及遞迴呼叫，同時拒絕名稱與簽章錯誤。
    for invalid in (
        "fn bad(a:int)->int{ return a }\nfn main()->int{ return bad() }",
        "fn bad(a:int)->int{ return a }\nfn main()->int{ return bad(1,2) }",
        "fn main()->int{ return missing(1) }",
        "fn main(a:int,a:int)->int{ return a }",
        "fn main()->int{ return missing }",
        "fn same()->int{ return 1 }\nfn same()->int{ return 2 }",
    ):
        source.write_text("import host\n" + invalid, encoding="utf-8")
        results = [invoke(cli, "bootstrap-compiler", source) for cli in (seed, stage, next_stage)]
        assert all(code == 1 and not output and diagnostic for code, output, diagnostic in results), results
        public.write_text(invalid, encoding="utf-8")
        assert invoke(next_stage, "check", public)[0] == 1

    invoke.finish()
