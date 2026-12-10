// Prevents an extra console window on Windows in release builds.
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

fn main() {
    // Headless helper: `beacon.exe --dump-bookmarks` prints the index as JSON
    // so the parser can be inspected or used as a fixture without the UI.
    if std::env::args().any(|arg| arg == "--dump-bookmarks") {
        match serde_json::to_string(&beacon_lib::dump_bookmarks()) {
            Ok(json) => println!("{json}"),
            Err(err) => {
                eprintln!("failed to serialise bookmarks: {err}");
                std::process::exit(1);
            }
        }
        return;
    }

    // Headless helper: `beacon.exe --dump-vscode` prints the VS Code index.
    if std::env::args().any(|arg| arg == "--dump-vscode") {
        match serde_json::to_string(&beacon_lib::dump_vscode()) {
            Ok(json) => println!("{json}"),
            Err(err) => {
                eprintln!("failed to serialise vscode entries: {err}");
                std::process::exit(1);
            }
        }
        return;
    }

    // Headless helper: `beacon.exe --open-vscode <uri> <kind>` opens one entry,
    // mirroring what the UI does, so the spawn path can be tested from scripts.
    let args: Vec<String> = std::env::args().collect();
    if let Some(index) = args.iter().position(|arg| arg == "--open-vscode") {
        let uri = args.get(index + 1).cloned().unwrap_or_default();
        let kind = args.get(index + 2).cloned().unwrap_or_else(|| "folder".to_string());
        if uri.is_empty() {
            eprintln!("usage: beacon.exe --open-vscode <uri> [kind]");
            std::process::exit(2);
        }
        match beacon_lib::open_vscode(&uri, &kind) {
            Ok(()) => println!("opened {uri}"),
            Err(err) => {
                eprintln!("{err}");
                std::process::exit(1);
            }
        }
        return;
    }

    beacon_lib::run()
}
