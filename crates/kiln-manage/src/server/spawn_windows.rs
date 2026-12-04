// SPDX-License-Identifier: MIT
//! (0.2.0-dev.32.17) Windows: a server start that loads the dinput8.dll next to enshrouded_server.exe, whoever started
//! the launcher.
//!
//! Windows' image-load rule "prefer system images" (PreferSystem32Images) makes the loader take a DLL from System32
//! before the one in the exe's folder. A process that has the rule passes it on to every process it starts, and those
//! to theirs, and a process cannot turn it off for its child (a creation attribute "prefer system32: always off" is
//! ignored then; win1, lane win-deploy). A launcher that inherited it (from an installer, which had it from the program
//! that started that) passes it to every server it starts: the server loads System32's dinput8.dll instead of Kiln's
//! proxy, runs without Kiln and writes no kiln\logs\proxy.log. A player's Windows server did exactly that while the
//! launcher his installer and self-update had started ran it (dev.32.15, dev.32.16).
//!
//! [`spawn`] with a `parent` starts the server as a child of that process (PROC_THREAD_ATTRIBUTE_PARENT_PROCESS: the
//! rule, the token and the job come from it): run.rs passes the desktop's shell (Explorer, [`shell_process`]) when this
//! process has the rule and the shell has not, so the server starts as one started from Explorer would. Every other
//! start stays std's `Command`.

use std::ffi::{OsStr, OsString};
use std::io;
use std::os::windows::ffi::OsStrExt;
use std::os::windows::io::{AsRawHandle, FromRawHandle, OwnedHandle};
use std::os::windows::process::ExitStatusExt;
use std::path::Path;
use std::process::ExitStatus;
use windows_sys::Win32::Foundation::{
    CloseHandle, DuplicateHandle, GetLastError, DUPLICATE_CLOSE_SOURCE, DUPLICATE_SAME_ACCESS, HANDLE, INVALID_HANDLE_VALUE,
    WAIT_OBJECT_0,
};
use windows_sys::Win32::Security::SECURITY_ATTRIBUTES;
use windows_sys::Win32::Storage::FileSystem::{
    CreateFileW, FILE_GENERIC_READ, FILE_SHARE_READ, FILE_SHARE_WRITE, OPEN_EXISTING,
};
use windows_sys::Win32::System::Threading::{
    CreateProcessW, DeleteProcThreadAttributeList, GetCurrentProcess, GetExitCodeProcess, GetProcessMitigationPolicy,
    InitializeProcThreadAttributeList, OpenProcess, ProcessImageLoadPolicy, UpdateProcThreadAttribute, WaitForSingleObject,
    CREATE_UNICODE_ENVIRONMENT, EXTENDED_STARTUPINFO_PRESENT, PROCESS_CREATE_PROCESS, PROCESS_DUP_HANDLE, PROCESS_INFORMATION,
    PROCESS_QUERY_INFORMATION, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, PROC_THREAD_ATTRIBUTE_PARENT_PROCESS, STARTF_USESTDHANDLES,
    STARTUPINFOEXW,
};
use windows_sys::Win32::UI::WindowsAndMessaging::{GetShellWindow, GetWindowThreadProcessId};

/// PROCESS_MITIGATION_IMAGE_LOAD_POLICY: PreferSystem32Images (bit 2).
const PREFER_SYSTEM32_IMAGES: u32 = 0x4;

/// Whether the process `handle` has "prefer system images" (None: Windows did not say).
pub fn process_prefers_system32(handle: HANDLE) -> Option<bool> {
    let mut flags: u32 = 0;
    // SAFETY: a 4-byte PROCESS_MITIGATION_IMAGE_LOAD_POLICY into a u32 of this frame.
    let ok = unsafe { GetProcessMitigationPolicy(handle, ProcessImageLoadPolicy, (&mut flags as *mut u32).cast(), 4) };
    (ok != 0).then_some(flags & PREFER_SYSTEM32_IMAGES != 0)
}

/// Whether this process has "prefer system images": what a process it starts inherits.
pub fn prefers_system32() -> Option<bool> {
    // SAFETY: the pseudo handle of this process.
    process_prefers_system32(unsafe { GetCurrentProcess() })
}

/// Whether the process `pid` has "prefer system images" (None: it cannot be opened or Windows did not say).
pub fn pid_prefers_system32(pid: u32) -> Option<bool> {
    // SAFETY: OpenProcess returns a new handle or null.
    let h = unsafe { OpenProcess(PROCESS_QUERY_INFORMATION, 0, pid) };
    if h.is_null() {
        return None;
    }
    // SAFETY: a handle OpenProcess just returned, owned (closed) here.
    let h = unsafe { OwnedHandle::from_raw_handle(h as _) };
    process_prefers_system32(h.as_raw_handle() as HANDLE)
}

/// The process `pid`, opened to be a parent of a new process ([`spawn`]) and asked about its image-load rule.
pub fn open_parent(pid: u32) -> io::Result<OwnedHandle> {
    // SAFETY: OpenProcess returns a new handle or null.
    let h = unsafe { OpenProcess(PROCESS_CREATE_PROCESS | PROCESS_DUP_HANDLE | PROCESS_QUERY_INFORMATION, 0, pid) };
    if h.is_null() {
        return Err(io::Error::last_os_error());
    }
    // SAFETY: a handle OpenProcess just returned.
    Ok(unsafe { OwnedHandle::from_raw_handle(h as _) })
}

/// The desktop's shell (Explorer, the owner of the shell window) when it can be a parent and has no "prefer system
/// images" rule: None without a desktop (a service, an SSH session), when it cannot be opened, or when it has the rule.
pub fn shell_process() -> Option<OwnedHandle> {
    // SAFETY: plain queries; the pid is checked below.
    let pid = unsafe {
        let w = GetShellWindow();
        if w.is_null() {
            return None;
        }
        let mut pid = 0u32;
        GetWindowThreadProcessId(w, &mut pid);
        pid
    };
    if pid == 0 {
        return None;
    }
    let h = open_parent(pid).ok()?;
    (process_prefers_system32(h.as_raw_handle() as HANDLE) == Some(false)).then_some(h)
}

/// A process [`spawn`] started: its pid and its handle (closed on drop; the process runs on).
pub struct Spawned {
    pid: u32,
    process: OwnedHandle,
}

impl Spawned {
    pub fn id(&self) -> u32 {
        self.pid
    }

    pub fn handle(&self) -> HANDLE {
        self.process.as_raw_handle() as HANDLE
    }

    /// Its exit status once it ended, without waiting.
    pub fn try_wait(&mut self) -> io::Result<Option<ExitStatus>> {
        // SAFETY: the process handle this value owns.
        unsafe {
            if WaitForSingleObject(self.handle(), 0) != WAIT_OBJECT_0 {
                return Ok(None);
            }
            let mut code = 0u32;
            if GetExitCodeProcess(self.handle(), &mut code) == 0 {
                return Err(io::Error::last_os_error());
            }
            Ok(Some(ExitStatus::from_raw(code)))
        }
    }
}

fn wide(s: &OsStr) -> Vec<u16> {
    s.encode_wide().chain(std::iter::once(0)).collect()
}

/// One argument quoted as CommandLineToArgvW and the C runtime read it back (std's rules).
pub fn quote_arg(arg: &OsStr, out: &mut Vec<u16>) {
    let a: Vec<u16> = arg.encode_wide().collect();
    let needs = a.is_empty() || a.iter().any(|&c| c == b' ' as u16 || c == b'\t' as u16 || c == b'"' as u16);
    if !needs {
        out.extend_from_slice(&a);
        return;
    }
    out.push(b'"' as u16);
    let mut backslashes = 0usize;
    for &c in &a {
        if c == b'\\' as u16 {
            backslashes += 1;
        } else {
            if c == b'"' as u16 {
                // the backslashes before a quote are doubled, and the quote escaped
                out.extend(std::iter::repeat_n(b'\\' as u16, backslashes + 1));
            }
            backslashes = 0;
        }
        out.push(c);
    }
    // backslashes before the closing quote are doubled
    out.extend(std::iter::repeat_n(b'\\' as u16, backslashes));
    out.push(b'"' as u16);
}

/// The command line: the program, then each argument (all quoted as needed), NUL-terminated.
pub fn command_line(program: &OsStr, args: &[String]) -> Vec<u16> {
    let mut line = Vec::new();
    quote_arg(program, &mut line);
    for a in args {
        line.push(b' ' as u16);
        quote_arg(OsStr::new(a), &mut line);
    }
    line.push(0);
    line
}

/// This process's environment with `changes` (Some: set, None: removed; names compared as Windows does, without
/// case), sorted by name as Windows keeps it, as a CREATE_UNICODE_ENVIRONMENT block.
pub fn environment_block<I>(vars: I, changes: &[(OsString, Option<OsString>)]) -> Vec<u16>
where
    I: IntoIterator<Item = (OsString, OsString)>,
{
    let upper = |s: &OsStr| s.to_string_lossy().to_uppercase();
    let mut all: Vec<(OsString, OsString)> = vars.into_iter().collect();
    for (name, value) in changes {
        all.retain(|(k, _)| upper(k) != upper(name));
        if let Some(v) = value {
            all.push((name.clone(), v.clone()));
        }
    }
    all.sort_by_key(|(k, _)| upper(k));
    let mut block = Vec::new();
    for (k, v) in &all {
        block.extend(k.encode_wide());
        block.push(b'=' as u16);
        block.extend(v.encode_wide());
        block.push(0);
    }
    if all.is_empty() {
        block.push(0);
    }
    block.push(0);
    block
}

/// An inheritable copy of `h` (closed on drop).
fn inheritable(h: HANDLE) -> io::Result<OwnedHandle> {
    let mut out: HANDLE = std::ptr::null_mut();
    // SAFETY: duplicates a handle of this process into this process; `out` is owned from here on.
    unsafe {
        let me = GetCurrentProcess();
        if DuplicateHandle(me, h, me, &mut out, 0, 1, DUPLICATE_SAME_ACCESS) == 0 {
            return Err(io::Error::last_os_error());
        }
        Ok(OwnedHandle::from_raw_handle(out as _))
    }
}

/// An inheritable read handle of NUL (the server's stdin, as std's `Stdio::null`).
fn null_input() -> io::Result<OwnedHandle> {
    let name = wide(OsStr::new("NUL"));
    let sa = SECURITY_ATTRIBUTES { nLength: std::mem::size_of::<SECURITY_ATTRIBUTES>() as u32, lpSecurityDescriptor: std::ptr::null_mut(), bInheritHandle: 1 };
    // SAFETY: a NUL-terminated name and attributes of this frame.
    let h = unsafe { CreateFileW(name.as_ptr(), FILE_GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, std::ptr::null_mut()) };
    if h == INVALID_HANDLE_VALUE {
        return Err(io::Error::last_os_error());
    }
    // SAFETY: a handle CreateFileW just opened.
    Ok(unsafe { OwnedHandle::from_raw_handle(h as _) })
}

/// The attribute list (a buffer that InitializeProcThreadAttributeList set up; deleted on drop).
struct AttributeList {
    buf: Vec<usize>,
}

impl AttributeList {
    fn new(count: u32) -> io::Result<AttributeList> {
        let mut size = 0usize;
        // SAFETY: the first call only asks for the size (it fails with ERROR_INSUFFICIENT_BUFFER).
        unsafe { InitializeProcThreadAttributeList(std::ptr::null_mut(), count, 0, &mut size) };
        if size == 0 {
            return Err(io::Error::last_os_error());
        }
        let mut buf = vec![0usize; size.div_ceil(std::mem::size_of::<usize>())];
        // SAFETY: a buffer of at least `size` bytes, pointer-aligned.
        if unsafe { InitializeProcThreadAttributeList(buf.as_mut_ptr().cast(), count, 0, &mut size) } == 0 {
            return Err(io::Error::last_os_error());
        }
        Ok(AttributeList { buf })
    }

    fn ptr(&mut self) -> *mut core::ffi::c_void {
        self.buf.as_mut_ptr().cast()
    }

    /// SAFETY: `value` stays valid and unmoved until the process is created.
    unsafe fn set(&mut self, attribute: u32, value: *const core::ffi::c_void, size: usize) -> io::Result<()> {
        // SAFETY: an initialized list; the caller keeps `value` alive.
        if unsafe { UpdateProcThreadAttribute(self.ptr(), 0, attribute as usize, value, size, std::ptr::null_mut(), std::ptr::null()) } == 0 {
            return Err(io::Error::last_os_error());
        }
        Ok(())
    }
}

impl Drop for AttributeList {
    fn drop(&mut self) {
        // SAFETY: an initialized list, deleted once.
        unsafe { DeleteProcThreadAttributeList(self.ptr()) };
    }
}

/// A handle of this process copied into `into` as an inheritable handle there (closed there by [`Remote`]'s drop).
struct Remote {
    process: HANDLE,
    handle: HANDLE,
}

impl Drop for Remote {
    fn drop(&mut self) {
        // SAFETY: closes the copy in the other process (DUPLICATE_CLOSE_SOURCE, no target).
        unsafe { DuplicateHandle(self.process, self.handle, std::ptr::null_mut(), std::ptr::null_mut(), 0, 0, DUPLICATE_CLOSE_SOURCE) };
    }
}

fn copy_into(into: HANDLE, h: HANDLE) -> io::Result<Remote> {
    let mut out: HANDLE = std::ptr::null_mut();
    // SAFETY: duplicates a handle of this process into `into`, inheritable there.
    if unsafe { DuplicateHandle(GetCurrentProcess(), h, into, &mut out, 0, 1, DUPLICATE_SAME_ACCESS) } == 0 {
        return Err(io::Error::last_os_error());
    }
    Ok(Remote { process: into, handle: out })
}

/// Starts `exe` in `dir` with `args`, this process's environment with `env` (set or removed), stdin NUL, stdout and
/// stderr into `output`, and the creation `flags`. Only the two std handles are inherited
/// (PROC_THREAD_ATTRIBUTE_HANDLE_LIST): no other handle of the launcher reaches the server. With `parent`, the new
/// process is that process's child (PROC_THREAD_ATTRIBUTE_PARENT_PROCESS): its image-load rule, token and job come from
/// there, and the std handles are copied into it for the start (and closed there after).
pub fn spawn(exe: &Path, dir: &Path, args: &[String], env: &[(OsString, Option<OsString>)], output: &std::fs::File, flags: u32,
             parent: Option<&OwnedHandle>) -> io::Result<Spawned> {
    let stdin = null_input()?;
    let out = inheritable(output.as_raw_handle() as HANDLE)?;
    let parent_handle: HANDLE = parent.map(|p| p.as_raw_handle() as HANDLE).unwrap_or(std::ptr::null_mut());
    // the handles the child inherits are the parent's: copies there when another process is the parent
    let remote = match parent {
        Some(_) => Some((copy_into(parent_handle, stdin.as_raw_handle() as HANDLE)?, copy_into(parent_handle, out.as_raw_handle() as HANDLE)?)),
        None => None,
    };
    let handles: [HANDLE; 2] = match &remote {
        Some((i, o)) => [i.handle, o.handle],
        None => [stdin.as_raw_handle() as HANDLE, out.as_raw_handle() as HANDLE],
    };
    let mut list = AttributeList::new(if parent.is_some() { 2 } else { 1 })?;
    // SAFETY: `handles` and `parent_handle` live on this frame until CreateProcessW returned.
    unsafe {
        list.set(PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.as_ptr().cast(), std::mem::size_of_val(&handles))?;
        if parent.is_some() {
            list.set(PROC_THREAD_ATTRIBUTE_PARENT_PROCESS, (&parent_handle as *const HANDLE).cast(), std::mem::size_of::<HANDLE>())?;
        }
    }
    // SAFETY: zeroed plain-data structs, filled below.
    let mut si: STARTUPINFOEXW = unsafe { std::mem::zeroed() };
    si.StartupInfo.cb = std::mem::size_of::<STARTUPINFOEXW>() as u32;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = handles[0];
    si.StartupInfo.hStdOutput = handles[1];
    si.StartupInfo.hStdError = handles[1];
    si.lpAttributeList = list.ptr();
    let app = wide(exe.as_os_str());
    let mut line = command_line(exe.as_os_str(), args);
    let mut block = environment_block(std::env::vars_os(), env);
    let cwd = wide(dir.as_os_str());
    // SAFETY: zeroed plain data the call fills.
    let mut pi: PROCESS_INFORMATION = unsafe { std::mem::zeroed() };
    // SAFETY: every pointer is a NUL-terminated buffer or struct of this frame; bInheritHandles with a handle list
    // passes only the listed (inheritable) handles.
    let ok = unsafe {
        CreateProcessW(app.as_ptr(), line.as_mut_ptr(), std::ptr::null(), std::ptr::null(), 1,
                       flags | EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT, block.as_mut_ptr().cast(),
                       cwd.as_ptr(), &si.StartupInfo, &mut pi)
    };
    if ok == 0 {
        // SAFETY: reads this thread's last error.
        let e = unsafe { GetLastError() };
        return Err(io::Error::from_raw_os_error(e as i32));
    }
    drop(remote);
    // SAFETY: the handles CreateProcessW returned: the thread's is not needed, the process's is owned from here on.
    unsafe {
        CloseHandle(pi.hThread);
        Ok(Spawned { pid: pi.dwProcessId, process: OwnedHandle::from_raw_handle(pi.hProcess as _) })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn line(program: &str, args: &[&str]) -> String {
        let args: Vec<String> = args.iter().map(|s| s.to_string()).collect();
        let w = command_line(OsStr::new(program), &args);
        String::from_utf16(&w[..w.len() - 1]).unwrap()
    }

    #[test]
    fn command_line_quotes_as_argv_reads_it() {
        assert_eq!(line(r"C:\Program Files (x86)\Steam\steamapps\common\EnshroudedServer\enshrouded_server.exe", &[]),
                   r#""C:\Program Files (x86)\Steam\steamapps\common\EnshroudedServer\enshrouded_server.exe""#);
        assert_eq!(line(r"C:\s\a.exe", &["plain", "two words", "", r#"say "hi""#, r"ends\", r"ends space\ "]),
                   r#"C:\s\a.exe plain "two words" "" "say \"hi\"" ends\ "ends space\ ""#);
        assert_eq!(line(r"C:\s\a.exe", &[r#"back\"quote"#, r"a b\\"]), r#"C:\s\a.exe "back\\\"quote" "a b\\\\""#);
    }

    #[test]
    fn environment_block_applies_changes_without_case() {
        let vars = vec![("Path".into(), r"C:\w".into()), ("KILN_RUN_ID".into(), "old".into()), ("b".into(), "1".into())];
        let changes = vec![("kiln_run_id".into(), Some("new".into())), ("B".into(), None), ("A".into(), Some("x".into()))];
        let block = environment_block(vars, &changes);
        let text = String::from_utf16(&block).unwrap();
        assert_eq!(text, "A=x\0kiln_run_id=new\0Path=C:\\w\0\0");
        assert_eq!(environment_block(Vec::<(OsString, OsString)>::new(), &[]), vec![0, 0]);
    }

    #[test]
    fn this_process_answers_the_question() {
        // a test process started by cargo: Windows answers (the value itself depends on what started it)
        assert!(prefers_system32().is_some());
    }

    /// The helper below, in a process of its own (the rule it sets stays with its process and its children).
    #[test]
    fn a_launcher_with_prefer_system32_starts_its_server_without_it() {
        let exe = std::env::current_exe().unwrap();
        let o = std::process::Command::new(exe)
            .args(["--exact", "server::run::spawn_windows::tests::prefer_system32_helper", "--ignored", "--nocapture", "--test-threads=1"])
            .env("KILN_SPAWN_HELPER", "1")
            .output()
            .unwrap();
        let out = String::from_utf8_lossy(&o.stdout);
        assert!(o.status.success(), "{out}\n{}", String::from_utf8_lossy(&o.stderr));
        // before 0.2.0-dev.32.17 (std's Command): the server inherits the rule and loads System32's dinput8.dll
        assert!(out.contains("std start: child prefers System32 Some(true)"), "{out}");
        // now: started from a process without the rule, the server has none
        assert!(out.contains("launcher start (Own): child prefers System32 Some(false)"), "{out}");
        assert!(out.contains("notes: [\"this launcher has Windows' \\\"prefer system images\\\" rule"), "{out}");
        // no clean parent: the usual start, and the note says Kiln may not load
        assert!(out.contains("no parent start (Std): child prefers System32 Some(true)"), "{out}");
        assert!(out.contains("start it again from the Start menu"), "{out}");
    }

    /// Run only by the test above (KILN_SPAWN_HELPER): a process with "prefer system images" (as a launcher an installer
    /// started) starts a child each way and says whether the child has the rule.
    #[test]
    #[ignore]
    fn prefer_system32_helper() {
        if std::env::var_os("KILN_SPAWN_HELPER").is_none() {
            return;
        }
        let ping = std::path::PathBuf::from(std::env::var("SystemRoot").unwrap_or_else(|_| r"C:\Windows".into())).join(r"System32\PING.EXE");
        let dir = std::env::temp_dir();
        // the desktop shell's stand-in: started before this process takes the rule
        let mut holder = std::process::Command::new(&ping).args(["-n", "30", "127.0.0.1"]).stdout(std::process::Stdio::null()).spawn().unwrap();
        let flags: u32 = PREFER_SYSTEM32_IMAGES;
        // SAFETY: a 4-byte PROCESS_MITIGATION_IMAGE_LOAD_POLICY of this frame.
        let set = unsafe { windows_sys::Win32::System::Threading::SetProcessMitigationPolicy(ProcessImageLoadPolicy, (&flags as *const u32).cast(), 4) };
        assert!(set != 0 && prefers_system32() == Some(true));
        let args: Vec<String> = ["-n", "3", "127.0.0.1"].iter().map(|s| s.to_string()).collect();
        let out = || std::fs::File::create(dir.join(format!("kiln-spawn-helper-{}.txt", std::process::id()))).unwrap();
        let std_child = std::process::Command::new(&ping).args(&args).stdout(std::process::Stdio::null()).spawn().unwrap();
        println!("std start: child prefers System32 {:?}", process_prefers_system32(std_child.as_raw_handle() as HANDLE));
        let hpid = holder.id();
        let parent = move || open_parent(hpid).ok();
        for (label, with_parent) in [("launcher start", true), ("no parent start", false)] {
            let mut notes = Vec::new();
            let none = || None;
            let finder: &dyn Fn() -> Option<OwnedHandle> = if with_parent { &parent } else { &none };
            let c = crate::server::run::spawn_windowless_with(&ping, &dir, &args, out(), &mut notes, true, finder).unwrap();
            let (kind, prefers) = match &c {
                crate::server::run::WindowsChild::Own(s) => ("Own", process_prefers_system32(s.handle())),
                crate::server::run::WindowsChild::Std(s) => ("Std", process_prefers_system32(s.as_raw_handle() as HANDLE)),
            };
            println!("{label} ({kind}): child prefers System32 {prefers:?}");
            println!("notes: {notes:?}");
        }
        let _ = holder.kill();
    }
}
