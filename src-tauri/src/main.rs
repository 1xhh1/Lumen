// Prevents an extra console window on Windows in release builds.
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

fn main() {
    // Headless helper: `mangobook.exe --dump-bookmarks` prints the index as JSON
    // so the parser can be inspected or used as a fixture without the UI.
    if std::env::args().any(|arg| arg == "--dump-bookmarks") {
        match serde_json::to_string(&mangobook_lib::dump_bookmarks()) {
            Ok(json) => println!("{json}"),
            Err(err) => {
                eprintln!("failed to serialise bookmarks: {err}");
                std::process::exit(1);
            }
        }
        return;
    }

    mangobook_lib::run()
}
