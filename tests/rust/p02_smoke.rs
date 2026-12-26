//! P12 時延伸 P02 工程冒煙測試：驗證現在真正可用的 MVP-A 靜態檢查。

use std::io::ErrorKind;
use std::path::Path;
use std::process::Command;
use voiles_core::{
    check_file, CheckStatus, Diagnostic, DiagnosticKind, SourcePosition, SourceSpan,
};

#[test]
fn 中文診斷分類與半開位置資料可由獨立測試存取() {
    assert_eq!(DiagnosticKind::Lexical.to_string(), "詞彙錯誤");
    assert_eq!(DiagnosticKind::Syntax.to_string(), "語法錯誤");
    assert_eq!(DiagnosticKind::Static.to_string(), "靜態錯誤");
    let span = SourceSpan {
        start: SourcePosition { line: 1, column: 2 },
        end: SourcePosition { line: 1, column: 5 },
    };
    let diagnostic = Diagnostic {
        kind: DiagnosticKind::Syntax,
        message: Box::<str>::from("測試文字"),
        span: Some(span),
    };
    assert_eq!(diagnostic.span, Some(span));
    assert_eq!(&*diagnostic.message, "測試文字");
}

#[test]
fn 合法首版來源現在由完整前端真正判定為通過() {
    let result = check_file(Path::new("tests/fixtures/voiles/P01-正01.voil"));
    assert_eq!(result.status, CheckStatus::Passed);
    assert!(result.io_error.is_none());
    assert!(result.diagnostics.is_empty());
}

#[test]
fn 無法讀取檔案保留真實_io_錯誤種類() {
    let result = check_file(Path::new("tests/fixtures/voiles/__p02_missing_file__.voil"));
    assert_eq!(result.status, CheckStatus::Failed);
    assert_eq!(result.io_error, Some(ErrorKind::NotFound));
    assert!(result.diagnostics.is_empty());
}

fn 執行命令(args: &[&str]) -> std::process::Output {
    let path = std::env::var_os("VOILES_CLI")
        .expect("P02 測試須指定 VOILES_CLI");
    Command::new(path)
        .args(args)
        .output()
        .expect("voiles 命令須可執行")
}

#[test]
fn 命令缺少多餘引數及非_voil_副檔名皆失敗() {
    for args in [
        Vec::<&str>::new(),
        vec!["a.voil", "b.voil"],
        vec!["not_voiles.txt"],
    ] {
        let output = 執行命令(&args);
        assert_eq!(output.status.code(), Some(1));
        assert!(output.stdout.is_empty());
        assert!(!output.stderr.is_empty());
    }
}

#[test]
fn 命令辨識_io_錯誤且對合法來源退出零() {
    let missing = 執行命令(&["tests/fixtures/voiles/__p02_missing_file__.voil"]);
    assert_eq!(missing.status.code(), Some(1));
    assert!(String::from_utf8(missing.stderr).unwrap().contains("檔案讀取錯誤"));

    let readable = 執行命令(&["tests/fixtures/voiles/P01-正01.voil"]);
    assert_eq!(readable.status.code(), Some(0));
    assert!(readable.stdout.is_empty());
    assert!(readable.stderr.is_empty());

    let invalid = 執行命令(&["tests/fixtures/voiles/P01-反08.voil"]);
    assert_eq!(invalid.status.code(), Some(1));
    assert!(invalid.stdout.is_empty());
    assert!(String::from_utf8(invalid.stderr).unwrap().contains("靜態錯誤"));
}

#[test]
fn 原生產物與直譯共用案例() {
    let status = Command::new("python3")
        .arg("tools/驗證原生工具鏈.py")
        .arg(std::env::var_os("VOILES_CLI").unwrap())
        .status().unwrap();
    assert!(status.success());
}

#[test]
fn 雙模式壓力與穩定性() {
    let status = Command::new("python3").arg("tools/核對P27雙模式.py")
        .arg(std::env::var_os("VOILES_CLI").unwrap()).status().unwrap();
    assert!(status.success());
}

#[test]
fn 自舉數字核心與種子差異驗收() {
    let status = Command::new("python3").arg("tools/核對P28自舉.py")
        .arg(std::env::var_os("VOILES_CLI").unwrap()).status().unwrap();
    assert!(status.success());
}

#[test]
fn 發行包兩代位元組與乾淨安裝驗收() {
    let output = std::env::temp_dir().join(format!("voiles-release-{}", std::process::id()));
    let status = Command::new("python3").arg("tools/release.py").arg("--reference").arg(&output)
        .arg("--seed").arg(std::env::var_os("VOILES_CLI").unwrap()).status().unwrap();
    assert!(status.success());
    std::fs::remove_dir_all(output).unwrap();
}

#[test]
fn 跨檔純量參數與具名引數() {
    let status = Command::new("python3").arg("tools/核對M7純量呼叫.py")
        .arg(std::env::var_os("VOILES_CLI").unwrap()).status().unwrap();
    assert!(status.success());
}

#[test]
fn 公開模組容器移動與唯讀元素() {
    let status = Command::new("python3").arg("tools/核對M7容器.py")
        .arg(std::env::var_os("VOILES_CLI").unwrap()).status().unwrap();
    assert!(status.success());
}
