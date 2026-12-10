use std::path::{Path, PathBuf};
use std::process::Command;

use crate::bookmarks::edge_exe_path;

#[cfg(windows)]
use std::os::windows::process::CommandExt;

#[cfg(windows)]
const CREATE_NO_WINDOW: u32 = 0x0800_0000;

const ALLOWED_SCHEMES: [&str; 6] = ["http://", "https://", "file://", "edge://", "about:", "ftp://"];

fn is_allowed_url(url: &str) -> bool {
    let lower = url.trim().to_ascii_lowercase();
    ALLOWED_SCHEMES.iter().any(|s| lower.starts_with(s))
}

fn spawn(mut cmd: Command) -> Result<(), String> {
    #[cfg(windows)]
    cmd.creation_flags(CREATE_NO_WINDOW);
    cmd.spawn()
        .map(|_| ())
        .map_err(|e| format!("启动浏览器失败：{e}"))
}

/// Opens `url` with either the Edge profile the bookmark came from, or with
/// whatever the OS has registered as the default browser.
pub fn open_url(url: &str, profile: &str, mode: &str) -> Result<(), String> {
    let url = url.trim();
    if !is_allowed_url(url) {
        return Err(format!("不支持的链接类型：{url}"));
    }

    match mode {
        "edge" => {
            let exe = edge_exe_path().ok_or_else(|| "未找到 msedge.exe".to_string())?;
            let mut cmd = Command::new(exe);
            if !profile.is_empty() {
                cmd.arg(format!("--profile-directory={profile}"));
            }
            cmd.arg(url);
            spawn(cmd)
        }
        _ => {
            // url.dll resolves the registered protocol handler without a shell.
            let mut cmd = Command::new("rundll32.exe");
            cmd.arg("url.dll,FileProtocolHandler").arg(url);
            spawn(cmd)
        }
    }
}

pub fn open_folder(path: &Path) -> Result<(), String> {
    let target: PathBuf = path.to_path_buf();
    let mut cmd = Command::new("explorer.exe");
    cmd.arg(target);
    spawn(cmd)
}
