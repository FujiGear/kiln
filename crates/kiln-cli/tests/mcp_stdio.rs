// SPDX-License-Identifier: MIT
//! `kiln mcp` over stdio with a scripted client: the handshake, tools/list (every tool), knowledge and project tool
//! calls, an unknown tool, the prompt and the skill resource, and a clean exit when the client closes stdin.

mod mcp_common;

use mcp_common::{Scratch, fixture, kiln};
use serde_json::{Value, json};
use std::io::{BufRead, BufReader, Write};
use std::process::{Child, ChildStdin, Command, Stdio};
use std::sync::mpsc::{Receiver, channel};
use std::time::Duration;

struct Client {
    child: Child,
    stdin: Option<ChildStdin>,
    lines: Receiver<String>,
    next: u64,
}

impl Client {
    fn start(data: &Scratch) -> Client {
        let mut child = Command::new(kiln())
            .args(["mcp", "--offline", "--data"])
            .arg(fixture())
            .env("KILN_DATA_DIR", data.0.join("data"))
            .env_remove("KILN_MCP_DATA")
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::null())
            .spawn()
            .expect("kiln mcp starts");
        let stdout = child.stdout.take().unwrap();
        let (tx, rx) = channel();
        std::thread::spawn(move || {
            for line in BufReader::new(stdout).lines().map_while(Result::ok) {
                if tx.send(line).is_err() {
                    break;
                }
            }
        });
        let stdin = child.stdin.take();
        Client { child, stdin, lines: rx, next: 1 }
    }

    fn send(&mut self, v: &Value) {
        let s = self.stdin.as_mut().unwrap();
        writeln!(s, "{v}").unwrap();
        s.flush().unwrap();
    }

    fn request(&mut self, method: &str, params: Value) -> Value {
        let id = self.next;
        self.next += 1;
        self.send(&json!({"jsonrpc": "2.0", "id": id, "method": method, "params": params}));
        loop {
            let line = self.lines.recv_timeout(Duration::from_secs(60)).unwrap_or_else(|_| panic!("no answer to {method}"));
            let v: Value = serde_json::from_str(&line).unwrap_or_else(|e| panic!("stdout must be JSON-RPC only: {line:?}: {e}"));
            if v["id"] == json!(id) {
                return v;
            }
        }
    }

    fn call(&mut self, tool: &str, args: Value) -> (String, bool) {
        let r = self.request("tools/call", json!({"name": tool, "arguments": args}));
        let res = &r["result"];
        assert!(res.is_object(), "{tool}: {r}");
        (res["content"][0]["text"].as_str().unwrap_or("").to_string(), res["isError"].as_bool().unwrap_or(false))
    }
}

#[test]
fn stdio_round_trip() {
    let scratch = Scratch::new("stdio");
    let mut c = Client::start(&scratch);
    let init = c.request("initialize", json!({"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "kiln-test", "version": "1"}}));
    let r = &init["result"];
    assert_eq!(r["protocolVersion"], "2025-06-18", "{init}");
    assert_eq!(r["serverInfo"]["name"], "kiln");
    assert!(r["serverInfo"]["title"].as_str().unwrap().contains("0.2.0-dev.31.30"), "{init}");
    assert!(r["capabilities"]["tools"].is_object() && r["capabilities"]["prompts"].is_object() && r["capabilities"]["resources"].is_object(), "{init}");
    assert!(r["instructions"].as_str().unwrap().contains("kiln_build"), "local instructions name the project tools");
    c.send(&json!({"jsonrpc": "2.0", "method": "notifications/initialized"}));

    let list = c.request("tools/list", json!({}));
    let names: Vec<&str> = list["result"]["tools"].as_array().unwrap().iter().map(|t| t["name"].as_str().unwrap()).collect();
    assert_eq!(names.len(), 22, "{names:?}");
    for t in ["kiln_search", "kiln_api", "kiln_validate", "kiln_request_api", "kiln_build", "kiln_deploy", "kiln_status"] {
        assert!(names.contains(&t), "{t}");
    }
    let api = list["result"]["tools"].as_array().unwrap().iter().find(|t| t["name"] == "kiln_api").unwrap();
    assert_eq!(api["inputSchema"]["required"], json!(["name"]));
    assert_eq!(api["annotations"]["readOnlyHint"], true);

    let (t, e) = c.call("kiln_api", json!({"name": "ActionSpeed.SetDefault"}));
    assert!(!e && t.contains("Mod API: 0.2.28"), "{t}");
    let (t, e) = c.call("kiln_versions", json!({}));
    assert!(!e && t.contains("0.2.0-dev.31.30"), "{t}");
    let (t, e) = c.call("kiln_validate", json!({"text": "{\"id\": \"x\"}"}));
    assert!(e || t.contains("error(s)"), "{t}");

    // a project tool: kiln logs over a folder that looks like a server
    let srv = scratch.0.join("srv");
    std::fs::create_dir_all(srv.join("kiln/logs")).unwrap();
    std::fs::write(srv.join("kiln/logs/kiln.log"), "[I 10:00:00.000] [kiln] Kiln 0.2.0-dev.31.30 starting (pid 1)\n[I 10:00:01.000] [mod:hello] hello world\n[E 10:00:02.000] [mod:other] broken\n").unwrap();
    let (t, e) = c.call("kiln_logs", json!({"server": srv.to_string_lossy(), "mod": "hello"}));
    assert!(!e, "{t}");
    assert!(t.contains("hello world") && !t.contains("broken"), "{t}");
    let (t, e) = c.call("kiln_logs", json!({"server": srv.to_string_lossy(), "grep": "broken"}));
    assert!(!e && t.contains("broken") && !t.contains("hello world"), "{t}");
    // a value that would be an option is refused before anything runs
    let (t, e) = c.call("kiln_build", json!({"project": "--help"}));
    assert!(e && t.contains("may not start with '-'"), "{t}");

    // an unknown tool is a protocol error
    let r = c.request("tools/call", json!({"name": "kiln_rm_rf", "arguments": {}}));
    assert!(r["error"]["message"].as_str().unwrap_or("").contains("unknown tool"), "{r}");

    let p = c.request("prompts/list", json!({}));
    assert_eq!(p["result"]["prompts"][0]["name"], "new_kiln_mod", "{p}");
    let g = c.request("prompts/get", json!({"name": "new_kiln_mod", "arguments": {"idea": "a frost bow", "side": "both"}}));
    let text = g["result"]["messages"][0]["content"]["text"].as_str().unwrap();
    assert!(text.contains("a frost bow") && text.contains("`side` (both)"), "{g}");
    let res = c.request("resources/read", json!({"uri": "kiln://skill/SKILL.md"}));
    assert!(res["result"]["contents"][0]["text"].as_str().unwrap().contains("kiln-modding"), "{res}");

    // closing stdin ends the server
    drop(c.stdin.take());
    let start = std::time::Instant::now();
    loop {
        if let Some(st) = c.child.try_wait().unwrap() {
            assert!(st.success(), "{st:?}");
            break;
        }
        assert!(start.elapsed() < Duration::from_secs(20), "kiln mcp did not exit after stdin closed");
        std::thread::sleep(Duration::from_millis(50));
    }
}

#[test]
fn offline_without_a_bundle_says_what_to_do() {
    let scratch = Scratch::new("offline");
    let out = Command::new(kiln())
        .args(["mcp", "--offline"])
        .env("KILN_DATA_DIR", scratch.0.join("data"))
        .env("KILN_REPO", scratch.0.join("no-checkout"))
        .env_remove("KILN_MCP_DATA")
        .stdin(Stdio::null())
        .output()
        .unwrap();
    // a development kiln falls back to its checkout when there is one; with none it must not download
    let err = String::from_utf8_lossy(&out.stderr);
    if !out.status.success() {
        assert!(err.contains("--offline") || err.contains("checkout"), "{err}");
        assert!(!err.contains("downloading"), "{err}");
    }
}
