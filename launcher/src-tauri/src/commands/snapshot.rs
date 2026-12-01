use kiln_manage::Error;
use tauri::AppHandle;

#[tauri::command]
pub fn snapshot_status() -> crate::snapshot::startup::Status { crate::snapshot::startup::status() }

#[tauri::command]
pub fn snapshot_continue(app: AppHandle) -> Result<(), Error> {
    let f = crate::folder::current();
    let root = &f.located()?.dirs.root;
    let version = app.package_info().version.to_string();
    let channel = crate::snapshot_channel(&version);
    crate::snapshot::startup::resume(root, &version, channel, crate::distribution::beta())?;
    crate::after_snapshot(&app);
    Ok(())
}

/// "Kiln Launcher is already running" > Show it (crate::peers::show): true when the other launcher answered.
#[tauri::command]
pub async fn launcher_peer_show(pid: u32) -> Result<bool, Error> {
    tauri::async_runtime::spawn_blocking(move || crate::peers::show(pid)).await
        .map_err(|e| Error::new(kiln_manage::ErrorCode::Internal, e.to_string()))?
}

/// "Kiln Launcher is already running" > Close it and continue (crate::peers::close); `end`: the player confirmed ending it.
#[tauri::command]
pub async fn launcher_peer_close(pid: u32, end: bool) -> Result<crate::peers::Closed, Error> {
    tauri::async_runtime::spawn_blocking(move || crate::peers::close(pid, end)).await
        .map_err(|e| Error::new(kiln_manage::ErrorCode::Internal, e.to_string()))?
}

/// The start again after "Kiln Launcher is already running" (Try again, or once the other launcher closed).
#[tauri::command]
pub fn launcher_peer_retry(app: AppHandle) -> Result<(), Error> {
    let f = crate::folder::current();
    let root = &f.located()?.dirs.root;
    let version = app.package_info().version.to_string();
    let channel = crate::snapshot_channel(&version);
    crate::snapshot::startup::retry(root, &version, channel, crate::distribution::beta())?;
    crate::after_snapshot(&app);
    Ok(())
}
