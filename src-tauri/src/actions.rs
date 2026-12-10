use serde::Serialize;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

#[cfg(windows)]
use std::os::windows::process::CommandExt;

#[cfg(windows)]
const CREATE_NO_WINDOW: u32 = 0x0800_0000;

fn hidden(cmd: &mut Command) -> &mut Command {
    #[cfg(windows)]
    cmd.creation_flags(CREATE_NO_WINDOW);
    cmd
}

fn spawn(mut cmd: Command) -> Result<(), String> {
    hidden(&mut cmd)
        .spawn()
        .map(|_| ())
        .map_err(|err| format!("启动失败：{err}"))
}

#[derive(Serialize, Clone, Default)]
#[serde(rename_all = "camelCase")]
pub struct SshHost {
    pub alias: String,
    pub hostname: String,
    pub user: String,
}

fn ssh_config_path() -> Option<PathBuf> {
    let home = std::env::var("USERPROFILE").ok().map(PathBuf::from)?;
    let path = home.join(".ssh").join("config");
    path.is_file().then_some(path)
}

/// Reads `~/.ssh/config`, expanding `HostName`/`User` but ignoring wildcard and
/// negated entries (they cannot be connected to directly from a launcher).
pub fn ssh_hosts() -> Vec<SshHost> {
    let Some(path) = ssh_config_path() else {
        return Vec::new();
    };
    let Ok(text) = fs::read_to_string(path) else {
        return Vec::new();
    };
    parse_ssh_config(&text)
}

fn parse_ssh_config(text: &str) -> Vec<SshHost> {
    let mut out: Vec<SshHost> = Vec::new();
    let mut pending: Vec<SshHost> = Vec::new();

    let flush = |pending: &mut Vec<SshHost>, out: &mut Vec<SshHost>| {
        for entry in pending.drain(..) {
            if entry.hostname.is_empty() {
                // Without HostName ssh resolves the alias itself.
                out.push(SshHost {
                    hostname: entry.alias.clone(),
                    ..entry
                });
            } else {
                out.push(entry);
            }
        }
    };

    for raw in text.lines() {
        let line = raw.trim();
        if line.is_empty() || line.starts_with('#') {
            continue;
        }
        let (key, value) = match line.split_once(char::is_whitespace) {
            Some(pair) => (pair.0.to_ascii_lowercase(), pair.1.trim()),
            None => continue,
        };
        match key.as_str() {
            "host" => {
                flush(&mut pending, &mut out);
                for alias in value.split_whitespace() {
                    if alias.contains('*') || alias.contains('?') || alias.starts_with('!') {
                        continue;
                    }
                    pending.push(SshHost {
                        alias: alias.to_string(),
                        hostname: String::new(),
                        user: String::new(),
                    });
                }
            }
            "hostname" => {
                for entry in pending.iter_mut().filter(|e| e.hostname.is_empty()) {
                    entry.hostname = value.to_string();
                }
            }
            "user" => {
                for entry in pending.iter_mut().filter(|e| e.user.is_empty()) {
                    entry.user = value.to_string();
                }
            }
            _ => {}
        }
    }
    flush(&mut pending, &mut out);

    out.sort_by(|a, b| a.alias.cmp(&b.alias));
    out.dedup_by(|a, b| a.alias.eq_ignore_ascii_case(&b.alias));
    out
}

fn is_local_path(path: &str) -> bool {
    let trimmed = path.trim().trim_matches('"');
    if trimmed.len() < 2 {
        return false;
    }
    // Drive letter ("D:\x"), UNC ("\\server\share") or forward-slash variant.
    let bytes = trimmed.as_bytes();
    (bytes[0].is_ascii_alphabetic() && bytes[1] == b':')
        || trimmed.starts_with("\\\\")
        || trimmed.starts_with("//")
}

/// Opens a folder (or reveals a file) with Explorer, VS Code or Windows Terminal.
pub fn open_path(path: &str, mode: &str) -> Result<(), String> {
    let trimmed = path.trim().trim_matches('"');
    if !is_local_path(trimmed) {
        return Err(format!("不是本机路径：{trimmed}"));
    }
    let target = Path::new(trimmed);
    if !target.exists() {
        return Err(format!("路径不存在：{trimmed}"));
    }

    match mode {
        "vscode" => {
            let Some(exe) = crate::vscode::code_exe() else {
                return Err("未找到 VS Code 安装（Code.exe）".into());
            };
            let mut cmd = Command::new(exe);
            if target.is_dir() {
                cmd.arg("--new-window").arg(trimmed);
            } else {
                cmd.arg("-g").arg(trimmed);
            }
            spawn(cmd)
        }
        "terminal" => {
            // Windows Terminal if present, otherwise a plain cmd window.
            let directory = if target.is_dir() {
                trimmed.to_string()
            } else {
                target
                    .parent()
                    .map(|p| p.to_string_lossy().to_string())
                    .unwrap_or_else(|| trimmed.to_string())
            };
            if which("wt.exe") {
                let mut cmd = Command::new("wt.exe");
                cmd.arg("-d").arg(&directory);
                return spawn(cmd);
            }
            let mut cmd = Command::new("cmd.exe");
            cmd.arg("/c").arg("start").arg("").arg("/D").arg(&directory);
            spawn(cmd)
        }
        "reveal" => {
            let mut cmd = Command::new("explorer.exe");
            if target.is_dir() {
                cmd.arg(trimmed);
            } else {
                cmd.arg("/select,").arg(trimmed);
            }
            spawn(cmd)
        }
        _ => {
            let mut cmd = Command::new("explorer.exe");
            cmd.arg(trimmed);
            spawn(cmd)
        }
    }
}

fn which(exe: &str) -> bool {
    let mut cmd = Command::new("where.exe");
    cmd.arg(exe);
    hidden(&mut cmd)
        .output()
        .map(|out| out.status.success())
        .unwrap_or(false)
}

/// Opens an SSH session in a terminal, or as a VS Code remote window.
pub fn ssh_open(host: &str, mode: &str) -> Result<(), String> {
    let trimmed = host.trim();
    if trimmed.is_empty()
        || !trimmed
            .chars()
            .all(|ch| ch.is_ascii_alphanumeric() || matches!(ch, '.' | '-' | '_' | '@' | ':'))
    {
        return Err(format!("不支持的 SSH 目标：{trimmed}"));
    }

    if mode == "vscode" {
        let Some(exe) = crate::vscode::code_exe() else {
            return Err("未找到 VS Code 安装（Code.exe）".into());
        };
        // VS Code expects the authority to be percent-encoded inside the URI.
        let authority = trimmed.replace('@', "%40").replace(':', "%3A");
        let uri = format!("vscode-remote://ssh-remote+{authority}/");
        let mut cmd = Command::new(exe);
        cmd.arg("--new-window").arg("--folder-uri").arg(uri);
        return spawn(cmd);
    }

    if which("wt.exe") {
        let mut cmd = Command::new("wt.exe");
        cmd.arg("ssh").arg(trimmed);
        return spawn(cmd);
    }
    let mut cmd = Command::new("cmd.exe");
    cmd.arg("/c").arg("start").arg("ssh").arg(trimmed);
    spawn(cmd)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_ssh_config_hosts() {
        let config = "\
# comment
Host luhui
    HostName 192.170.41.146
    User luhui

Host board
    HostName 192.170.41.126

Host *
    User nobody
";
        let hosts = parse_ssh_config(config);
        assert_eq!(hosts.len(), 2, "wildcard entries must be skipped");
        assert_eq!(hosts[0].alias, "board");
        assert_eq!(hosts[0].hostname, "192.170.41.126");
        assert_eq!(hosts[1].alias, "luhui");
        assert_eq!(hosts[1].user, "luhui");
        assert_eq!(hosts[1].hostname, "192.170.41.146");
    }

    #[test]
    fn alias_without_hostname_resolves_to_itself() {
        let hosts = parse_ssh_config("Host myserver\n  User dev\n");
        assert_eq!(hosts[0].hostname, "myserver");
        assert_eq!(hosts[0].user, "dev");
    }

    #[test]
    fn identifies_local_paths_only() {
        // Written with char codes so the escapes survive every editor/tooling path.
        let drive = format!("{}:{}Temp", 'C', std::path::MAIN_SEPARATOR);
        assert!(is_local_path("C:/Temp"), "forward slashes must work too");
        assert!(is_local_path(&drive));
        assert!(is_local_path(&format!("\"{drive}\"")), "quoted paths are unwrapped");
        assert!(is_local_path("//server/share"), "UNC with forward slashes");
        assert!(!is_local_path("https://example.com"));
        assert!(!is_local_path("luhui"));
        assert!(!is_local_path(""));
    }

    #[test]
    fn rejects_paths_outside_windows() {
        assert!(open_path("https://example.com", "explorer").is_err());
        assert!(open_path("D:\\definitely-not-here-xyz", "explorer").is_err());
    }

    #[test]
    fn rejects_unsafe_ssh_targets() {
        assert!(ssh_open("host; rm -rf /", "terminal").is_err());
        assert!(ssh_open("", "terminal").is_err());
    }
}
