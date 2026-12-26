// Prevents an extra console window on Windows in release builds.
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

fn main() {
    // Headless helper: `lumen.exe --dump-bookmarks` prints the index as JSON
    // so the parser can be inspected or used as a fixture without the UI.
    if std::env::args().any(|arg| arg == "--dump-bookmarks") {
        match serde_json::to_string(&lumen_lib::dump_bookmarks()) {
            Ok(json) => println!("{json}"),
            Err(err) => {
                eprintln!("failed to serialise bookmarks: {err}");
                std::process::exit(1);
            }
        }
        return;
    }

    // `--dump-vscode-git` also runs git per repo (slow), for CLI inspection.
    if std::env::args().any(|arg| arg == "--dump-vscode-git") {
        let snapshot = lumen_lib::dump_vscode();
        match serde_json::to_string(&lumen_lib::with_git(snapshot)) {
            Ok(json) => println!("{json}"),
            Err(err) => {
                eprintln!("failed to serialise vscode entries: {err}");
                std::process::exit(1);
            }
        }
        return;
    }

    // Headless helper: `lumen.exe --dump-vscode` prints the VS Code index.
    if std::env::args().any(|arg| arg == "--dump-vscode") {
        match serde_json::to_string(&lumen_lib::dump_vscode()) {
            Ok(json) => println!("{json}"),
            Err(err) => {
                eprintln!("failed to serialise vscode entries: {err}");
                std::process::exit(1);
            }
        }
        return;
    }

    // `--dump-winc-git` also runs git per repo (slow), for CLI inspection.
    if std::env::args().any(|arg| arg == "--dump-winc-git") {
        let snapshot = lumen_lib::dump_winc();
        match serde_json::to_string(&lumen_lib::with_winc_git(snapshot)) {
            Ok(json) => println!("{json}"),
            Err(err) => {
                eprintln!("failed to serialise winc entries: {err}");
                std::process::exit(1);
            }
        }
        return;
    }

    // Headless helper: `lumen.exe --dump-winc` prints the Winc project index.
    if std::env::args().any(|arg| arg == "--dump-winc") {
        match serde_json::to_string(&lumen_lib::dump_winc()) {
            Ok(json) => println!("{json}"),
            Err(err) => {
                eprintln!("failed to serialise winc entries: {err}");
                std::process::exit(1);
            }
        }
        return;
    }

    // Headless helper: `lumen.exe --open-winc <path>` opens one Winc project,
    // mirroring what the UI does, so the spawn path can be tested from scripts.
    if let Some(index) = std::env::args().position(|arg| arg == "--open-winc") {
        let path = std::env::args().nth(index + 1).unwrap_or_default();
        if path.is_empty() {
            eprintln!("usage: lumen.exe --open-winc <path>");
            std::process::exit(2);
        }
        match lumen_lib::open_winc(&path) {
            Ok(()) => println!("opened {path}"),
            Err(err) => {
                eprintln!("{err}");
                std::process::exit(1);
            }
        }
        return;
    }

    // Headless helper: `lumen.exe --open-vscode <uri> <kind>` opens one entry,
    // mirroring what the UI does, so the spawn path can be tested from scripts.
    let args: Vec<String> = std::env::args().collect();
    if let Some(index) = args.iter().position(|arg| arg == "--open-vscode") {
        let uri = args.get(index + 1).cloned().unwrap_or_default();
        let kind = args.get(index + 2).cloned().unwrap_or_else(|| "folder".to_string());
        if uri.is_empty() {
            eprintln!("usage: lumen.exe --open-vscode <uri> [kind]");
            std::process::exit(2);
        }
        match lumen_lib::open_vscode(&uri, &kind) {
            Ok(()) => println!("opened {uri}"),
            Err(err) => {
                eprintln!("{err}");
                std::process::exit(1);
            }
        }
        return;
    }

    // Headless helper: `lumen.exe --dump-notes` prints the note store as JSON
    // so the storage layer can be inspected or used as a fixture without the UI.
    if std::env::args().any(|arg| arg == "--dump-notes") {
        match serde_json::to_string(&lumen_lib::dump_notes()) {
            Ok(json) => println!("{json}"),
            Err(err) => {
                eprintln!("failed to serialise notes: {err}");
                std::process::exit(1);
            }
        }
        return;
    }

    lumen_lib::run()
}
