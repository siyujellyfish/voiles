use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;
use voiles_core::EntryProgram;

struct Staging(PathBuf);
impl Staging {
    fn create(parent: &Path) -> std::io::Result<Self> {
        let name = format!(".voiles-build-{}", std::process::id());
        let mut path = parent.join(&name);
        let mut attempt = 0u64;
        loop {
            match fs::create_dir(&path) {
                Ok(()) => return Ok(Self(path)),
                Err(error) if error.kind() == std::io::ErrorKind::AlreadyExists => {
                    attempt += 1;
                    path = parent.join(format!("{name}-{attempt}"));
                }
                Err(error) => return Err(error),
            }
        }
    }
}

impl Drop for Staging {
    fn drop(&mut self) { let _ = fs::remove_dir_all(&self.0); }
}

pub(super) fn build(input: &Path, output: &Path, standalone: bool, bootstrap_budget: bool) -> Result<(), String> {
    if !cfg!(all(target_os = "linux", target_arch = "x86_64", target_env = "gnu")) {
        return Err("原生建置目前支援 Linux x86-64 GNU".into());
    }
    if input.extension().and_then(|s| s.to_str()) != Some("voil") {
        return Err("入口必須使用 .voil 副檔名".into());
    }
    let program = EntryProgram::prepare(input)?;
    let parent = output.parent().unwrap_or(Path::new("."));
    let stage = Staging::create(parent).map_err(|e| format!("無法建立建置目錄：{e}"))?;
    let binary = stage.0.join("program");
    let (driver, mut compiler, source, code) = if let Some(code) = program.native_c_source(bootstrap_budget)? {
        let mut cc = Command::new("cc");
        cc.args(["-std=gnu11", "-fno-strict-aliasing"]);
        if standalone { cc.args(["-static", "-s"]); }
        ("cc", cc, stage.0.join("program.c"), code)
    } else {
        if bootstrap_budget { return Err("自舉元件使用尚未移植的原生操作".into()); }
        let mut rust = Command::new("rustc");
        rust.args(["--edition=2021", "--target", "x86_64-unknown-linux-gnu"]);
        if standalone { rust.args(["-C", "target-feature=+crt-static", "-C", "strip=symbols"]); }
        ("rustc", rust, stage.0.join("program.rs"), program.native_source()?)
    };
    fs::write(&source, code.as_bytes()).map_err(|e| e.to_string())?;
    let status = compiler.arg(&source).arg("-o").arg(&binary).status()
        .map_err(|e| format!("無法啟動 {driver}：{e}"))?;
    if !status.success() { return Err(format!("原生建置失敗（{status}）")); }
    fs::hard_link(&binary, output).map_err(|e| format!("無法建立輸出 {}：{e}", output.display()))
}
