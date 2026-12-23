"""只用上代 compiler 和 lexer，隔離重建三代原生工具鏈。文字一律 UTF-8。"""
import argparse
from pathlib import Path
import shutil
import sys
from subprocess import run
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ('native_os.c', 'native_collection.c', 'native_scalar.c', 'native_decimal.c', 'native_text.c')
TOOLS = ('cc', 'as', 'ld', 'sh', 'mkdir', 'dirname', 'mktemp', 'cmp', 'rm', 'rmdir', 'cp', 'mv')
FILES = {'compiler', 'lexer', 'voiles', 'seed_machine.h', 'seed_runtime.h', 'seed_tables.h',
         'Unicode-License.txt', *RUNTIME}


def prepare(directory):
    source = directory / '乾淨 來源'
    (source / 'src/struct_stage').mkdir(parents=True)
    (source / 'tools').mkdir()
    for path in ('VERSION', 'tools/bootstrap-stage0.sh', 'tools/bootstrap-cli.sh', 'tools/bootstrap.py',
                 'src/grapheme_data.rs', 'src/Unicode-License.txt',
                 *('src/struct_stage/' + name for name in RUNTIME)):
        shutil.copyfile(ROOT / path, source / path)
    # 僅交付當代編譯器、詞法器、表產生器、命令入口和它們的宿主。
    for path in sorted((ROOT / 'bootstrap').rglob('*')):
        if path.suffix not in ('.c', '.h', '.def', '.voil'):
            continue
        if path.name in {'seed.c', 'primer.c', 'stage.c', 'parser.voil'}:
            continue
        target = source / path.relative_to(ROOT)
        target.parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(path, target)
    tools = directory / 'bin'
    tools.mkdir()
    for name in TOOLS:
        (tools / name).symlink_to(Path(shutil.which(name)).absolute())
    return source, {'PATH': str(tools)}


def execute(source, env, *args, status=0, timeout=60):
    result = run(args, cwd=source, env=env, capture_output=True, timeout=timeout)
    if result.returncode != status or (status == 0 and result.stderr):
        raise AssertionError((args, result.returncode, result.stderr.decode('utf-8', errors='replace')))
    return result.stdout


def outputs(source, env, stage):
    # 使用相同相對路徑，連同多檔詞法器的來源診斷位置逐位元組核對。
    result = {}
    for path in sorted((source / 'bootstrap').rglob('*.voil')):
        name = path.relative_to(source).as_posix()
        mode = 'emit-digits-c' if name == 'bootstrap/digits.voil' else 'emit-c'
        code = execute(source, env, stage / 'compiler', mode, name)
        if not code:
            raise AssertionError(f'未產生 C 原始碼 {name}')
        result[name] = code
        if name != 'bootstrap/lexer/main.voil':
            rows = execute(source, env, stage / 'lexer', name, '--compact')
            tokens = source / 'input.tokens'
            tokens.write_text(rows.decode('utf-8'), encoding='utf-8')
            if execute(source, env, stage / 'compiler', mode, name, '--tokens', tokens) != code:
                raise AssertionError(f'精簡記號與直接讀取結果不同 {name}')
            result[name + '.tokens'] = rows
            tokens.unlink()
    return result


def compare(expected, actual):
    changed = sorted(key for key in expected.keys() | actual.keys() if expected.get(key) != actual.get(key))
    if changed:
        raise AssertionError(f'重建結果不一致 {changed}')


def delivery(stage):
    if {path.name for path in stage.iterdir()} != FILES:
        raise AssertionError(f'交付目錄缺檔或多出檔案 {stage}')
    result = {}
    for name in FILES:
        path = stage / name
        if path.is_symlink() or not path.is_file() or not path.stat().st_size:
            raise AssertionError(f'交付項目必須是獨立非空檔案 {path}')
        result[name] = path.read_bytes(), path.stat().st_mode
    return result


def exercise(source, env, stage):
    cli = stage / 'voiles'
    version = (source / 'VERSION').read_text(encoding='utf-8').strip()
    if execute(source, env, cli, '--version') != f'voiles {version}\n'.encode('utf-8'):
        raise AssertionError('公開命令版本不符')
    execute(source, env, cli, 'check', 'main.voil')
    execute(source, env, cli, 'test')
    if execute(source, env, cli, 'run', 'main.voil') != b'42\n':
        raise AssertionError('run 未執行新產物')
    for mode in ('build', 'pack'):
        dest = source / mode
        execute(source, env, cli, mode, 'main.voil', '-o', dest)
        execute(source, {'PATH': '/missing'}, dest, status=42)
        dest.unlink()


def exercise_projects(directory, env, stage):
    # 搬移第三代整套工具鏈，從專案外呼叫，避免倚賴建置目錄或工作目錄。
    installed = stage.rename(directory / '搬移後 工具鏈')
    cli = installed / 'voiles'
    work = directory / '專案外'
    work.mkdir()
    examples = directory / '測試 專案'
    shutil.copytree(ROOT / 'examples', examples)
    words = examples / '詞數統計'
    sample = work / '輸入 資料.txt'
    shutil.copyfile(words / 'sample.txt', sample)
    products = []
    for index, (entry, args, report, status) in enumerate((
            (examples / '入門/基本加法.voil', (), b'', 5),
            (examples / '入門/多檔/main.voil', (), b'', 42),
            (words / 'main.voil', (sample,), b'3\n', 0),
            (words / 'test.voil', (), b'', 0))):
        if execute(work, env, cli, 'check', entry):
            raise AssertionError(f'靜態檢查不應輸出內容 {entry}')
        result = execute(work, env, cli, 'run', entry, *(('--', *args) if args else ()))
        if result != report + f'{status}\n'.encode('utf-8'):
            raise AssertionError((entry, result))
        for mode in ('build', 'pack'):
            dest = work / f'{mode} {index}'
            if execute(work, env, cli, mode, entry, '-o', dest):
                raise AssertionError(f'建置不應輸出內容 {entry}')
            products.append((dest, args, report, status))
    if execute(work, env, cli, 'test', words) or execute(words, env, cli, 'test'):
        raise AssertionError('詞數統計專案測試不應輸出內容')

    # 此處只移除暫存複本。從另一目錄執行，PATH 不含 cc 或任何編譯工具。
    shutil.rmtree(examples)
    shutil.rmtree(installed)
    for dest, args, report, status in products:
        result = run([dest, *args], cwd=directory, env={'PATH': '/missing'},
                     capture_output=True, timeout=60)
        if (result.returncode, result.stdout, result.stderr) != (status, report, b''):
            raise AssertionError((dest, result))
    print(f'搬移第三代工具鏈通過，四個入口、兩種 test 及 {len(products)} 個獨立產物', flush=True)


def verify_default(seed, directory, source, env):
    # 從儲存庫外呼叫預設建置。PATH 只有 C 和 shell 工具，不能使用 rustc。
    expected = delivery(seed)
    cold = directory / '預設 冷建置'
    command = (sys.executable, ROOT / 'tools/bootstrap.py')
    execute(directory, env, *command, cold, timeout=300)
    compare(expected, delivery(cold))
    exercise(source, env, cold)
    execute(directory, env, *command, cold, status=1)
    compare(expected, delivery(cold))
    bad = directory / '衝突選項'
    execute(directory, env, *command, '--native', '--reference', bad, status=2)
    if bad.exists():
        raise AssertionError('衝突選項不應建立輸出')
    shutil.rmtree(cold)
    print(f'預設冷建置與純 shell 建置一致，內容及權限 {len(expected)} 檔', flush=True)
    return expected


def verify(seed, directory, *, check_default=False):
    source, env = prepare(directory)
    (source / 'main.voil').write_text('fn main()->int{return 40+2}\n', encoding='utf-8')
    (source / 'test.voil').write_text('fn main()->int{return 0}\n', encoding='utf-8')
    command = ('sh', 'tools/bootstrap-cli.sh', '--from')
    native = (sys.executable, 'tools/bootstrap.py', '--native', '--previous')
    default = (sys.executable, 'tools/bootstrap.py', '--previous')
    parent = directory / '啟動'
    parent.mkdir()
    for name in ('compiler', 'lexer'):
        shutil.copy(seed / name, parent / name)
    original = {name: (parent / name).read_bytes() for name in ('compiler', 'lexer')}
    expected = outputs(source, env, parent)
    first = verify_default(seed, directory, source, env) if check_default else None
    for number in range(1, 4):
        stage = directory / f'第 {number} 代'
        # 分別驗證純 shell 路徑、工具鏈目錄與建置函式回傳的命令路徑。
        invocation = {1: (*command, parent), 2: (*native, parent), 3: (*default, parent / 'voiles')}
        execute(source, env, *invocation[number], stage, timeout=300)
        # 移走上代，拒絕以隱含路徑或鏈結代替重新產生的工具。
        shutil.rmtree(parent)
        files = delivery(stage)
        if first is None:
            compare(original, {name: files[name][0] for name in original})
            first = files
        else:
            compare(first, files)
        compare(expected, outputs(source, env, stage))
        exercise(source, env, stage)
        print(f'第 {number} 代通過，交付 {len(files)} 檔、產碼及記號 {len(expected)} 項、五個公開命令', flush=True)
        parent = stage

    # 已存在的輸出目錄不可破壞。缺少任一工具或讀到壞來源時不得回退重造種子。
    execute(source, env, *command, parent, parent, status=1)
    compare(first, delivery(parent))
    bad = directory / '失敗'
    for name in ('lexer', 'compiler'):
        path = parent / name
        path.rename(parent / 'hidden')
        execute(source, env, *command, parent, bad, status=1)
        execute(source, env, *native, parent, bad, status=1)
        execute(source, env, *default, parent, bad, status=1)
        if bad.exists():
            raise AssertionError('缺少上代工具卻留下輸出')
        (parent / 'hidden').rename(path)
    # 懸空的目的連結不能被當成新目錄，也不能將輸出導到連結另一端。
    dest = directory / '不可建立'
    bad.symlink_to(dest)
    execute(source, env, *native, parent, bad, status=1)
    execute(source, env, *default, parent, bad, status=1)
    if not bad.is_symlink() or dest.exists():
        raise AssertionError('建置改寫既有連結或跟隨連結建立目錄')
    bad.unlink()
    (source / 'bootstrap/compiler.voil').write_text('fn main()->int{return }\n', encoding='utf-8')
    execute(source, env, *command, parent, bad, status=1)
    if bad.exists():
        raise AssertionError('錯誤來源留下半成品')
    compare(first, delivery(parent))
    shutil.rmtree(source)
    exercise_projects(directory, env, parent)


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('seed', type=Path, help='含 compiler 與 lexer 的目錄')
    cli.add_argument('--check-default', action='store_true', help='以完整的純 shell 冷建置目錄比對預設版及三代產物')
    args = cli.parse_args()
    with TemporaryDirectory() as temp:
        verify(args.seed.resolve(strict=True), Path(temp), check_default=args.check_default)
