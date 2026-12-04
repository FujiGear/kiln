//! Kiln's FTP client against a small FTP server in this test (127.0.0.1, std sockets, a folder on disk), set up the
//! way hosts that broke the launcher's Kiln install are (32.18, a G-Portal server): one passive port for every data
//! connection, a filter that refuses some names (550 permission denied) and a limit on how many data connections may
//! open in a second (the ones over it dropped, the transfer answered 425). No Docker: it runs on the Windows runner
//! too. The client side is the launcher's own: `ops::open`, `kiln::plan_at` and `kiln::apply_at`.
use kiln_manage::rented::mirror::Layout;
use kiln_manage::rented::quirks::Quirks;
use kiln_manage::rented::transport::Session;
use kiln_manage::rented::{kiln, ops, Auth, Protocol, RentedSpec, Secret};
use kiln_manage::task::NoProgress;
use kiln_manage::ErrorCode;
use std::collections::VecDeque;
use std::io::{BufRead, BufReader, Read, Write};
use std::net::{TcpListener, TcpStream};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

struct Tmp(PathBuf);
impl Drop for Tmp {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}

fn tmp(tag: &str) -> Tmp {
    let p = std::env::temp_dir().join(format!("km-rented-ftp-{tag}-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&p);
    std::fs::create_dir_all(&p).unwrap();
    Tmp(p)
}

/// What the server refuses or limits.
#[derive(Default, Clone)]
struct Rules {
    /// STOR of a path for which this says yes: 550 permission denied (G-Portal's answer).
    refuse_stor: Option<fn(&str) -> bool>,
    /// At most this many data connections in any `window`; the ones over it are dropped and answered 425.
    limit: Option<(usize, Duration)>,
}

#[derive(Default)]
struct Seen {
    stor: Vec<String>,
    refused: Vec<String>,
    dropped: u32,
}

struct Server {
    port: u16,
    seen: Arc<Mutex<Seen>>,
}

fn start(root: &Path, rules: Rules) -> Server {
    let ctrl = TcpListener::bind("127.0.0.1:0").unwrap();
    // one passive port for every data connection, as G-Portal's (58000)
    let data = Arc::new(TcpListener::bind("127.0.0.1:0").unwrap());
    let port = ctrl.local_addr().unwrap().port();
    let seen = Arc::new(Mutex::new(Seen::default()));
    let opened = Arc::new(Mutex::new(VecDeque::<Instant>::new()));
    let (root, s2) = (root.to_path_buf(), seen.clone());
    std::thread::spawn(move || {
        for c in ctrl.incoming() {
            let Ok(c) = c else { continue };
            let (root, data, rules, seen, opened) = (root.clone(), data.clone(), rules.clone(), s2.clone(), opened.clone());
            std::thread::spawn(move || {
                let _ = Conn::run(c, &root, &data, &rules, &seen, &opened);
            });
        }
    });
    Server { port, seen }
}

/// One control connection.
struct Conn<'a> {
    w: TcpStream,
    root: &'a Path,
    data: &'a TcpListener,
    rules: &'a Rules,
    seen: &'a Mutex<Seen>,
    opened: &'a Mutex<VecDeque<Instant>>,
    rest: u64,
    rnfr: Option<PathBuf>,
}

fn mlsd_line(p: &Path, name: &str) -> String {
    let md = std::fs::metadata(p).unwrap();
    if md.is_dir() { format!("type=dir; {name}") } else { format!("type=file;size={}; {name}", md.len()) }
}

impl<'a> Conn<'a> {
    fn run(c: TcpStream, root: &Path, data: &TcpListener, rules: &Rules, seen: &Mutex<Seen>, opened: &Mutex<VecDeque<Instant>>) -> std::io::Result<()> {
        let mut r = BufReader::new(c.try_clone()?);
        let mut s = Conn { w: c, root, data, rules, seen, opened, rest: 0, rnfr: None };
        s.say("220 test server")?;
        let mut line = String::new();
        loop {
            line.clear();
            if r.read_line(&mut line)? == 0 {
                return Ok(());
            }
            let l = line.trim_end_matches(['\r', '\n']);
            let (cmd, arg) = l.split_once(' ').unwrap_or((l, ""));
            if !s.handle(&cmd.to_ascii_uppercase(), arg)? {
                return Ok(());
            }
        }
    }

    fn say(&mut self, s: &str) -> std::io::Result<()> {
        self.w.write_all(format!("{s}\r\n").as_bytes())
    }

    fn path(&self, arg: &str) -> PathBuf {
        let rel = arg.trim_start_matches('/');
        assert!(!rel.split('/').any(|s| s == ".."), "{arg}");
        if rel.is_empty() { self.root.to_path_buf() } else { self.root.join(rel) }
    }

    /// The data connection the client opened after EPSV (taken whatever the answer to the command will be: one left
    /// waiting would be the next command's).
    fn take(&mut self) -> std::io::Result<TcpStream> {
        self.data.set_nonblocking(true)?;
        let deadline = Instant::now() + Duration::from_secs(10);
        let sock = loop {
            match self.data.accept() {
                Ok((s, _)) => break s,
                Err(e) if e.kind() == std::io::ErrorKind::WouldBlock && Instant::now() < deadline => std::thread::sleep(Duration::from_millis(2)),
                Err(e) => return Err(e),
            }
        };
        sock.set_nonblocking(false)?;
        Ok(sock)
    }

    /// The data connection for a transfer, or None (refused: dropped, 425 said) when the host's limit is reached.
    fn accept(&mut self) -> std::io::Result<Option<TcpStream>> {
        let sock = self.take()?;
        if let Some((max, window)) = self.rules.limit {
            let mut o = self.opened.lock().unwrap();
            let now = Instant::now();
            while o.front().is_some_and(|t| now.duration_since(*t) > window) {
                o.pop_front();
            }
            if o.len() >= max {
                drop(sock);
                self.seen.lock().unwrap().dropped += 1;
                drop(o);
                self.say("425 Can't open data connection")?;
                return Ok(None);
            }
            o.push_back(now);
        }
        self.say("150 ok")?;
        Ok(Some(sock))
    }

    fn handle(&mut self, cmd: &str, arg: &str) -> std::io::Result<bool> {
        let p = self.path(arg);
        match cmd {
            "USER" => self.say("331 password")?,
            "PASS" => self.say("230 in")?,
            "FEAT" => self.say("211-Features:\r\n MLST type*;size*;\r\n EPSV\r\n SIZE\r\n UTF8\r\n REST STREAM\r\n211 End")?,
            "OPTS" | "TYPE" | "NOOP" => self.say("200 ok")?,
            "PWD" => self.say("257 \"/\" is the current directory")?,
            "EPSV" => {
                let port = self.data.local_addr()?.port();
                self.say(&format!("229 Entering Extended Passive Mode (|||{port}|)"))?
            }
            "CWD" => self.say(if p.is_dir() { "250 ok" } else { "550 no such folder" })?,
            "MLST" => {
                if p.exists() {
                    let l = mlsd_line(&p, arg);
                    self.say(&format!("250-Listing\r\n {l}\r\n250 End"))?
                } else {
                    self.say("550 not found")?
                }
            }
            "SIZE" => match std::fs::metadata(&p) {
                Ok(m) if m.is_file() => self.say(&format!("213 {}", m.len()))?,
                _ => self.say("550 not found")?,
            },
            "MLSD" | "LIST" => {
                let p = self.path(arg.trim_start_matches("-a").trim_start());
                if !p.is_dir() {
                    drop(self.take()?);
                    return self.say("550 not found").map(|_| true);
                }
                let Some(mut d) = self.accept()? else { return Ok(true) };
                for e in std::fs::read_dir(&p)? {
                    let e = e?;
                    let name = e.file_name().into_string().unwrap();
                    let l = if cmd == "MLSD" { mlsd_line(&e.path(), &name) } else {
                        let md = e.metadata()?;
                        format!("{} 1 u g {} Jan 01 2026 {name}", if md.is_dir() { "drwxr-xr-x" } else { "-rw-r--r--" }, md.len())
                    };
                    d.write_all(format!("{l}\r\n").as_bytes())?;
                }
                drop(d);
                self.say("226 done")?
            }
            "MKD" => match std::fs::create_dir(&p) {
                Ok(()) => self.say("257 created")?,
                Err(_) => self.say("550 can't")?,
            },
            "REST" => {
                self.rest = arg.parse().unwrap_or(0);
                self.say("350 ok")?
            }
            "STOR" | "APPE" => {
                if self.rules.refuse_stor.is_some_and(|f| f(arg)) {
                    // the data connection the client opened first is taken and dropped, as a server does
                    drop(self.take()?);
                    self.seen.lock().unwrap().refused.push(arg.to_string());
                    return self.say("550 permission denied").map(|_| true);
                }
                let Some(mut d) = self.accept()? else { return Ok(true) };
                let mut buf = Vec::new();
                d.read_to_end(&mut buf)?;
                let mut f = std::fs::OpenOptions::new().create(true).write(true).truncate(cmd == "STOR" && self.rest == 0).open(&p)?;
                if cmd == "APPE" || self.rest > 0 {
                    use std::io::Seek;
                    f.seek(std::io::SeekFrom::Start(if cmd == "APPE" { f.metadata()?.len() } else { self.rest }))?;
                }
                f.write_all(&buf)?;
                self.rest = 0;
                self.seen.lock().unwrap().stor.push(arg.to_string());
                self.say("226 stored")?
            }
            "RETR" => {
                if !p.is_file() {
                    drop(self.take()?);
                    return self.say("550 not found").map(|_| true);
                }
                let Some(mut d) = self.accept()? else { return Ok(true) };
                d.write_all(&std::fs::read(&p)?)?;
                drop(d);
                self.say("226 sent")?
            }
            "RNFR" => {
                self.rnfr = Some(p.clone());
                self.say(if p.exists() { "350 ready" } else { "550 not found" })?
            }
            "RNTO" => {
                let from = self.rnfr.take().unwrap();
                if p.exists() {
                    self.say("550 exists")?
                } else {
                    std::fs::rename(from, &p)?;
                    self.say("250 moved")?
                }
            }
            "DELE" => self.say(if std::fs::remove_file(&p).is_ok() { "250 deleted" } else { "550 can't" })?,
            "RMD" => self.say(if std::fs::remove_dir(&p).is_ok() { "250 deleted" } else { "550 can't" })?,
            "QUIT" => {
                self.say("221 bye")?;
                return Ok(false);
            }
            _ => self.say("502 not here")?,
        }
        Ok(true)
    }
}

fn spec(port: u16) -> RentedSpec {
    RentedSpec { host: "127.0.0.1".into(), port, protocol: Protocol::Ftp, user: "kiln".into(), auth: Auth::Password, dir: "/".into(),
        pin: None, plain_ok: true, limit_kib: 0, panel_url: None }
}

fn session(port: u16) -> Session {
    ops::open(&spec(port), &Secret::new("pw")).unwrap().with_pauses(vec![Duration::from_millis(20)], vec![Duration::from_millis(300)])
}

fn put(root: &Path, rel: &str, data: &[u8]) {
    let p = root.join(rel);
    std::fs::create_dir_all(p.parent().unwrap()).unwrap();
    std::fs::write(p, data).unwrap();
}

const EW: &str = "kiln/plugins/enshwick/enshwick-version.txt";

/// A runtime bundle shaped like the server's: the loader, the core, some of .NET's many small files, Enshwick (its
/// version file is the one G-Portal refused) and the sigdb after it.
fn bundle(dirs: &kiln_manage::paths::DataDirs, root: &Path, tag: &str, dotnet: usize) -> String {
    let st = root.join(format!("stage-{tag}"));
    put(&st, "kiln-runtime.json", br#"{
  "format": 1, "kiln": "0.2.0-dev", "abi": 2, "api": "0.2.28", "dotnet": "10.0.14",
  "components": { "core": { "sides": ["server", "client"], "default": true } },
  "config": ["kiln/kiln.json"]
}"#);
    put(&st, "core/dinput8.dll", &kiln_manage::pe::build_test_dll(&["DirectInput8Create", "GetdfDIJoystick", "KilnProxyInfo"], format!("KilnProxy/2 0.2.0-dev+{tag}\0").as_bytes()));
    put(&st, "core/kiln/kiln-core.dll", format!("core {tag}").as_bytes());
    put(&st, "core/kiln/kiln.json", b"{}\n");
    for i in 0..dotnet {
        put(&st, &format!("core/kiln/dotnet/shared/Microsoft.NETCore.App/10.0.14/System.Part{i:02}.dll"), format!("{tag} {i}").repeat(50).as_bytes());
    }
    put(&st, "core/kiln/plugins/enshwick/LICENSE.txt", b"MIT");
    put(&st, &format!("core/{EW}"), format!("v1.0.0-alpha.14\n{tag}\n").as_bytes());
    put(&st, "core/kiln/sigdb/server.json", b"{}");
    let zip = kiln_manage::bundle::create(&st, &root.join(format!("out-{tag}")), &kiln_manage::bundle::CreateOptions { source_date_epoch: 1_793_793_600, git: "f01d3a5".into() }).unwrap();
    kiln_manage::bundle::import(dirs, &zip).unwrap().version
}

struct Host {
    t: Tmp,
    srv: Server,
    dirs: kiln_manage::paths::DataDirs,
    layout: Layout,
}

impl Host {
    fn new(tag: &str, rules: Rules) -> Host {
        let t = tmp(tag);
        let game = t.0.join("game");
        put(&game, "enshrouded_server.json", b"{}");
        let srv = start(&game, rules);
        let dirs = kiln_manage::paths::DataDirs::at(t.0.join("data"));
        let layout = Layout::new(t.0.join("srv"));
        Host { t, srv, dirs, layout }
    }
    fn game(&self) -> PathBuf {
        self.t.0.join("game")
    }
    fn install(&self, v: &str) -> kiln_manage::Result<ops::RentedStatus> {
        let p = kiln::plan_at(&self.dirs, "gp", self.layout.clone(), &mut session(self.srv.port), v, &mut NoProgress).unwrap();
        kiln::apply_at(&self.dirs, "gp", &spec(self.srv.port), self.layout.clone(), &mut session(self.srv.port), &p.id, &mut NoProgress)
    }
    /// Every file in the game folder, sorted (no temporary names may be among them after a change).
    fn files(&self) -> Vec<String> {
        fn walk(root: &Path, d: &Path, out: &mut Vec<String>) {
            for e in std::fs::read_dir(d).unwrap() {
                let e = e.unwrap();
                if e.path().is_dir() { walk(root, &e.path(), out) } else { out.push(e.path().strip_prefix(root).unwrap().to_string_lossy().replace('\\', "/")) }
            }
        }
        let mut v = Vec::new();
        walk(&self.game(), &self.game(), &mut v);
        v.sort();
        v
    }
}

fn no_temp_names(h: &Host) {
    let f = h.files();
    assert!(f.iter().all(|p| ![".kiln-up-", ".kiln-old-", ".kiln-rm-"].iter().any(|t| p.contains(t))), "{f:?}");
}

#[test]
fn a_host_that_refuses_a_temporary_name_gets_the_file_and_the_rest_under_their_own_names_and_later_installs_too() {
    // the filter refuses the staged copy of Enshwick's version file only (STOR kiln/.kiln-up-<r>/kiln/plugins/...)
    let h = Host::new("tempname", Rules { refuse_stor: Some(|p| p.contains("/.kiln-up-") && p.ends_with("-version.txt")), ..Default::default() });
    let v1 = bundle(&h.dirs, &h.t.0, "a", 4);
    let st = h.install(&v1).unwrap_or_else(|e| panic!("{e:?}"));
    assert_eq!(st.kiln.map(|k| k.version), Some(v1));
    assert_eq!(std::fs::read(h.game().join(EW)).unwrap(), b"v1.0.0-alpha.14\na\n");
    assert!(h.game().join("kiln/sigdb/server.json").is_file() && h.game().join("dinput8.dll").is_file() && h.game().join("kiln/.install.json").is_file());
    no_temp_names(&h);
    let seen = h.srv.seen.lock().unwrap();
    assert_eq!(seen.refused.len(), 1, "{:?}", seen.refused);
    assert!(seen.stor.contains(&format!("/{EW}")) && seen.stor.contains(&"/kiln/sigdb/server.json".to_string()), "{:?}", seen.stor);
    drop(seen);
    let q = Quirks::load(&h.layout);
    assert!(q.direct_upload);
    assert_eq!(q.refused.as_deref(), Some(EW));
    // the update goes direct from the start: no temporary name is offered to the host again
    let v2 = bundle(&h.dirs, &h.t.0, "b", 4);
    h.srv.seen.lock().unwrap().stor.clear();
    h.install(&v2).unwrap_or_else(|e| panic!("{e:?}"));
    let seen = h.srv.seen.lock().unwrap();
    assert!(seen.stor.iter().all(|p| !p.contains(".kiln-up-")), "{:?}", seen.stor);
    assert_eq!(seen.refused.len(), 1);
    drop(seen);
    assert_eq!(std::fs::read(h.game().join("kiln/kiln-core.dll")).unwrap(), b"core b");
    assert_eq!(std::fs::read(h.game().join(EW)).unwrap(), b"v1.0.0-alpha.14\nb\n");
    no_temp_names(&h);
}

#[test]
fn a_name_the_host_refuses_everywhere_is_named_in_plain_words_and_the_server_is_left_as_it_was() {
    let h = Host::new("refused", Rules { refuse_stor: Some(|p| p.ends_with("-version.txt")), ..Default::default() });
    let v1 = bundle(&h.dirs, &h.t.0, "a", 2);
    let before = h.files();
    let e = h.install(&v1).unwrap_err();
    assert_eq!(e.code, ErrorCode::Permission);
    assert_eq!(e.message, format!("The server refused {EW} (STOR: the server answered 550 permission denied). Upload the server pack by hand (its \
        KILN-SERVER-README.txt says how), or ask your host why it refuses this file. Nothing on the server changed: every step was put back."));
    assert_eq!(h.files(), before, "every file that went up was taken back");
}

#[test]
fn a_host_that_limits_data_connections_gets_every_file_with_a_gap_that_the_next_session_starts_from() {
    // at most 6 data connections in any 400 ms (G-Portal let them time out on its one passive port; this one says 425)
    let h = Host::new("limit", Rules { limit: Some((6, Duration::from_millis(400))), ..Default::default() });
    let v1 = bundle(&h.dirs, &h.t.0, "a", 12);
    h.install(&v1).unwrap_or_else(|e| panic!("{e:?}"));
    assert!(h.srv.seen.lock().unwrap().dropped >= 1, "the limit was reached");
    for i in 0..12 {
        assert!(h.game().join(format!("kiln/dotnet/shared/Microsoft.NETCore.App/10.0.14/System.Part{i:02}.dll")).is_file(), "{i}");
    }
    no_temp_names(&h);
    let q = Quirks::load(&h.layout);
    assert!(q.pace_ms >= 500, "{q:?}");
    assert!(!q.direct_upload);
    // the next session starts at half that gap
    let mut s = session(h.srv.port);
    q.apply(&mut s);
    assert_eq!(s.pace(), q.start_pace());
}
