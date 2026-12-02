//! Tauri commands: the tray icon and desktop notifications (0.2.0-dev.32.9; crate::tray, crate::notify). Names and
//! arguments: docs/kiln/launcher/contracts.md section 9.

use kiln_manage::Error;
use tauri::AppHandle;

/// Settings > General > Tray and notifications: whether this system has a tray (and why not), notifications, the icon
/// and the window now. With the setting on, a tray that came up since the start brings the icon now.
#[tauri::command]
pub async fn tray_status(app: AppHandle) -> Result<crate::tray::TrayStatus, Error> {
    crate::state::blocking(move || Ok(crate::tray::status(&app))).await
}

/// The tray menu's words in the launcher's language, and whether Play can start now (the page, at its start and at each
/// change).
#[tauri::command]
pub async fn tray_menu(texts: crate::tray::TrayTexts, can_play: bool) -> Result<(), Error> {
    crate::state::blocking(move || {
        crate::tray::set_menu(texts, can_play);
        Ok(())
    })
    .await
}

/// The window is hidden in the tray: the page's close guard leaves it alone (a close request it hears then was turned
/// into hiding the window). Open behind every gate of the data folder (crate::webproc::CLOSE_COMMANDS).
#[tauri::command]
pub async fn tray_hidden(app: AppHandle) -> Result<bool, Error> {
    // not state::blocking: the close path never counts as work a data folder move waits for
    tauri::async_runtime::spawn_blocking(move || crate::tray::hidden(&app)).await
        .map_err(|e| Error::new(kiln_manage::ErrorCode::Internal, format!("worker failed: {e}")))
}

/// One event that needs the player (crate::notify): shown as a desktop notification while the launcher is out of sight,
/// once.
#[tauri::command]
pub async fn tray_notify(app: AppHandle, note: crate::notify::Note) -> Result<crate::notify::Verdict, Error> {
    crate::state::blocking(move || Ok(crate::notify::notify(&app, note))).await
}
