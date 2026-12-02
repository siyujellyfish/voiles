//! voiles 單檔靜態檢查與模組程式命令。

use std::ffi::OsStr;
use std::path::Path;
use std::process::ExitCode;
use voiles_core::{check_file, CheckStatus};

mod native_build;

fn main() -> ExitCode {
    let args: Vec<_> = std::env::args_os().skip(1).collect();
    const HELP: &str = "用法：voiles <檔案.voil>（單檔靜態檢查）
      voiles check <入口.voil>（模組靜態檢查）
      voiles run <入口.voil> [-- 程式引數…]（執行並顯示 main 回傳值）
      voiles test [專案目錄]（執行 test.voil）
      voiles build <入口.voil> -o <執行檔>
      voiles pack <入口.voil> -o <獨立執行檔>
      voiles --help | --version";
    match args.first().and_then(|arg| arg.to_str()) {
        Some("bootstrap-compiler") if args.len() == 4 && args[2] == "--tokens" => {
            let compiled = std::fs::read_to_string(&args[3]).map_err(|e| e.to_string())
                .and_then(|rows| voiles_core::compile_bootstrap_tokens(Path::new(&args[1]), &rows));
            match compiled {
                Ok(source) => print!("{source}"),
                Err(error) => { eprintln!("{error}"); return ExitCode::FAILURE; }
            }
        }
        Some("bootstrap-compiler") if args.len() == 2 => {
            match voiles_core::compile_bootstrap_source(Path::new(&args[1])) {
                Ok(source) => print!("{source}"),
                Err(error) => { eprintln!("{error}"); return ExitCode::FAILURE; }
            }
        }
        Some("bootstrap-project") if args.len() == 2 => {
            match voiles_core::compile_bootstrap_project(Path::new(&args[1])) {
                Ok(source) => print!("{source}"),
                Err(error) => { eprintln!("{error}"); return ExitCode::FAILURE; }
            }
        }
        Some("bootstrap-digits") if args.len() == 2 => {
            match voiles_core::EntryProgram::prepare(Path::new(&args[1])).and_then(|p| p.bootstrap_digits()) {
                Ok(source) => print!("{source}"),
                Err(error) => { eprintln!("{error}"); return ExitCode::FAILURE; }
            }
        }
        Some("bootstrap-run") if args.len() >= 4 && args[2] == "--" => {
            let result = voiles_core::EntryProgram::prepare(Path::new(&args[1]))
                .and_then(|program| program.execute_bootstrap_with_args(&args[3..]));
            match result {
                Ok(value) => println!("{value}"),
                Err(error) => { eprintln!("{error}"); return ExitCode::FAILURE; }
            }
        }
        Some("--bootstrap-abi") if args.len()==1 => println!("native-scanner-v1"),
        Some("--help") if args.len() == 1 => println!("{HELP}"),
        Some("--version") if args.len() == 1 => println!("voiles {}", include_str!("../VERSION").trim()),
        Some("test") if args.len() <= 2 => {
            let root = args.get(1).map(Path::new).unwrap_or_else(|| Path::new("."));
            let entry = root.join("test.voil");
            match voiles_core::EntryProgram::prepare(&entry)
                .and_then(|program| program.execute_with_args(&[]))
            {
                Ok(0) => (),
                Ok(value) => {
                    eprintln!("{}：測試失敗（回傳 {value}）", entry.display());
                    return ExitCode::FAILURE;
                }
                Err(error) => {
                    eprintln!("{error}");
                    return ExitCode::FAILURE;
                }
            }
        }
        Some(command @ ("check" | "run")) if args.len() == 2 || (command=="run" && args.get(2).is_some_and(|a| a=="--")) => {
            let path = Path::new(&args[1]);
            if path.extension() != Some(OsStr::new("voil")) {
                eprintln!("用法錯誤：入口必須使用 .voil 副檔名");
                return ExitCode::from(2);
            }
            let result = voiles_core::EntryProgram::prepare(path).and_then(|program| {
                if command == "run" {
                    println!("{}", program.execute_with_args(args.get(3..).unwrap_or(&[]))?);
                }
                Ok(())
            });
            if let Err(error) = result {
                eprintln!("{error}");
                return ExitCode::FAILURE;
            }
        }
        Some(command @ ("build" | "pack" | "bootstrap-build")) if args.len() == 4 && args[2] == "-o" => {
            if let Err(error) = native_build::build(Path::new(&args[1]), Path::new(&args[3]), command == "pack", command == "bootstrap-build") {
                eprintln!("{error}");
                return ExitCode::FAILURE;
            }
        }
        Some("check" | "run" | "test" | "build" | "pack") => {
            eprintln!("{HELP}");
            return ExitCode::from(2);
        }
        Some(option) if option.starts_with("--") && !option.ends_with(".voil") => {
            eprintln!("{HELP}");
            return ExitCode::from(2);
        }
        _ if args.len() == 1 => return check_single(Path::new(&args[0])),
        _ => {
            eprintln!("用法錯誤：請提供唯一的 .voil 檔案路徑");
            return ExitCode::FAILURE;
        }
    }
    ExitCode::SUCCESS
}

fn check_single(path: &Path) -> ExitCode {
    if path.extension() != Some(OsStr::new("voil")) {
        eprintln!("用法錯誤：來源檔案必須使用 .voil 副檔名");
        return ExitCode::from(1);
    }

    let result = check_file(path);
    if let Some(error) = result.io_error {
        eprintln!("檔案讀取錯誤（{}）：{error:?}", path.display());
        return ExitCode::from(1);
    }
    for diagnostic in &result.diagnostics {
        if let Some(span) = diagnostic.span {
            eprintln!(
                "{}:{}:{}: {}: {}",
                path.display(), span.start.line, span.start.column,
                diagnostic.kind, diagnostic.message
            );
        } else {
            eprintln!("{}: {}: {}", path.display(), diagnostic.kind, diagnostic.message);
        }
    }
    if result.status == CheckStatus::Passed {
        ExitCode::SUCCESS
    } else {
        // 保護非預期的無診斷失敗，不將其偽裝成任何語法診斷。
        if result.diagnostics.is_empty() {
            eprintln!("檢查失敗：缺少可顯示的詳細診斷");
        }
        ExitCode::from(1)
    }
}
