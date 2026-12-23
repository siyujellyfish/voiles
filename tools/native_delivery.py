"""三代重建與原生開發包共用的交付清單。"""

RUNTIME = ('native_os.c', 'native_collection.c', 'native_scalar.c', 'native_decimal.c', 'native_text.c')
EXECUTABLES = {'compiler', 'lexer', 'voiles'}
FILES = EXECUTABLES | {'seed_machine.h', 'seed_runtime.h', 'seed_tables.h', 'Unicode-License.txt', *RUNTIME}


def delivery(stage):
    if stage.is_symlink() or not stage.is_dir():
        raise AssertionError(f'交付目錄必須是實體目錄 {stage}')
    if {path.name for path in stage.iterdir()} != FILES:
        raise AssertionError(f'交付目錄缺檔或多出檔案 {stage}')
    result = {}
    for name in FILES:
        path = stage / name
        if path.is_symlink() or not path.is_file() or not path.stat().st_size:
            raise AssertionError(f'交付項目必須是獨立非空檔案 {path}')
        mode = path.stat().st_mode
        if bool(mode & 0o111) != (name in EXECUTABLES):
            raise AssertionError(f'交付檔案的執行權限不符 {path}')
        result[name] = path.read_bytes(), mode
    return result
