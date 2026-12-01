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

/// Show it and Close it are for the "Kiln Launcher is already running" screen only: no page can ask another launcher
/// to close, or end it, at any other time.
fn waiting_for_another_launcher() -> Result<(), Error> {
    if crate::snapshot::startup::status().phase != "elsewhere" {
        return Err(Error::new(kiln_manage::ErrorCode::Conflict, "This start does not wait for another launcher."));
    }
    Ok(())
}

/// A request of the "Kiln Launcher is already running" screen that failed: the screen shows its own words for the error
/// code (src/shell/AlreadyRunning.tsx peerErrorKey), the message (it may name a process or a file) goes to launcher.log.
fn logged<T>(what: &str, r: Result<T, Error>) -> Result<T, Error> {
    if let Err(e) = &r {
        crate::commands::app::launcher_log("start", &format!("{what} failed ({:?}): {}", e.code, e.message));
    }
    r
}

/// "Kiln Launcher is already running" > Show it (crate::peers::show): true when the other launcher answered.
#[tauri::command]
pub async fn launcher_peer_show(pid: u32) -> Result<bool, Error> {
    logged("Show it", async {
        waiting_for_another_launcher()?;
        tauri::async_runtime::spawn_blocking(move || crate::peers::show(pid)).await
            .map_err(|e| Error::new(kiln_manage::ErrorCode::Internal, e.to_string()))?
    }.await)
}

/// "Kiln Launcher is already running" > Close it and continue (crate::peers::close); `end`: the player confirmed ending it.
#[tauri::command]
pub async fn launcher_peer_close(pid: u32, end: bool) -> Result<crate::peers::Closed, Error> {
    logged(if end { "End it and continue" } else { "Close it and continue" }, async {
        waiting_for_another_launcher()?;
        tauri::async_runtime::spawn_blocking(move || crate::peers::close(pid, end)).await
            .map_err(|e| Error::new(kiln_manage::ErrorCode::Internal, e.to_string()))?
    }.await)
}

/// The start again after "Kiln Launcher is already running" (Try again, or once the other launcher closed). The usual
/// answer while the other launcher still holds the folder is not logged again (crate::snapshot::startup logs the wait
/// once per change of holders); anything else is.
#[tauri::command]
pub fn launcher_peer_retry(app: AppHandle) -> Result<(), Error> {
    let r = (|| {
        let f = crate::folder::current();
        let root = &f.located()?.dirs.root;
        let version = app.package_info().version.to_string();
        let channel = crate::snapshot_channel(&version);
        crate::snapshot::startup::retry(root, &version, channel, crate::distribution::beta())
    })();
    match r {
        Err(e) if e.code == kiln_manage::ErrorCode::Busy && crate::snapshot::startup::status().phase == "elsewhere" => return Err(e),
        r => logged("Trying the start again", r)?,
    }
    crate::after_snapshot(&app);
    Ok(())
}
