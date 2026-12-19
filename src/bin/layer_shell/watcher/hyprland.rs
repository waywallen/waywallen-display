use std::collections::HashMap;
use std::io::{BufRead, BufReader};
use std::os::unix::net::UnixStream;
use std::path::PathBuf;
use std::process::Command;
use std::thread;
use std::time::Duration;

use crate::watcher::{BindingRegistry, Command as WatcherCommand, CommandSender, Window};
use waywallen_display::{
    WAYWALLEN_WIN_HAS_ACTIVE, WAYWALLEN_WIN_HAS_FULLSCREEN, WAYWALLEN_WIN_HAS_MAXIMIZED,
    WAYWALLEN_WIN_HAS_NON_MINIMIZED,
};

pub fn detect_socket() -> Option<PathBuf> {
    let his = std::env::var_os("HYPRLAND_INSTANCE_SIGNATURE")?;
    let xdg = std::env::var_os("XDG_RUNTIME_DIR")?;
    let mut path = PathBuf::from(xdg);
    path.push("hypr");
    path.push(his);
    path.push(".socket2.sock");
    if path.exists() {
        Some(path)
    } else {
        None
    }
}

pub fn spawn(registry: BindingRegistry, commands: CommandSender) -> bool {
    let Some(sock) = detect_socket() else {
        return false;
    };
    log::info!("hyprland_watcher: enabled (socket={})", sock.display());
    let stream = match UnixStream::connect(&sock) {
        Ok(stream) => stream,
        Err(error) => {
            log::warn!("hyprland_watcher: connect: {error}");
            return false;
        }
    };
    thread::spawn(move || run_loop(sock, stream, registry, commands));
    true
}

fn run_loop(
    socket_path: PathBuf,
    initial_stream: UnixStream,
    registry: BindingRegistry,
    commands: CommandSender,
) {
    let mut initial_stream = Some(initial_stream);
    loop {
        match initial_stream
            .take()
            .map(Ok)
            .unwrap_or_else(|| UnixStream::connect(&socket_path))
        {
            Ok(stream) => {
                push_state(&registry, &commands);
                let reader = BufReader::new(stream);
                for line in reader.lines() {
                    match line {
                        Ok(_) => push_state(&registry, &commands),
                        Err(e) => {
                            log::warn!("hyprland_watcher: read error: {e}");
                            break;
                        }
                    }
                }
            }
            Err(e) => log::warn!("hyprland_watcher: connect {}: {e}", socket_path.display()),
        }
        thread::sleep(Duration::from_secs(2));
    }
}

fn push_state(_registry: &BindingRegistry, commands: &CommandSender) {
    let snapshot = match hyprctl_snapshot() {
        Ok(v) => v,
        Err(e) => {
            log::warn!("hyprland_watcher: hyprctl: {e}");
            return;
        }
    };
    let by_output = windows_by_output(&snapshot);
    for monitor in &snapshot.monitors {
        commands.send(WatcherCommand::WindowState {
            display_name: monitor.name.clone(),
            windows: by_output.get(&monitor.name).cloned().unwrap_or_default(),
        });
    }
}

#[derive(serde::Deserialize)]
struct Client {
    #[serde(default)]
    class: String,
    #[serde(default)]
    title: String,
    address: String,
    monitor: i64,
    workspace: WorkspaceRef,
    fullscreen: i64,
    mapped: bool,
}

#[derive(serde::Deserialize)]
struct Monitor {
    id: i64,
    name: String,
    #[serde(rename = "activeWorkspace")]
    active_workspace: WorkspaceRef,
    #[serde(rename = "specialWorkspace", default)]
    special_workspace: Option<WorkspaceRef>,
}

#[derive(serde::Deserialize, Default, Debug, Clone)]
struct WorkspaceRef {
    #[serde(default)]
    id: Option<i64>,
    #[serde(default)]
    address: Option<String>,
    #[serde(default)]
    name: String,
}

impl WorkspaceRef {
    fn non_empty_address(&self) -> Option<&str> {
        self.address.as_deref().filter(|s| !s.is_empty())
    }

    fn is_present(&self) -> bool {
        self.non_empty_address().is_some()
            || !self.name.is_empty()
            || matches!(self.id, Some(id) if id != 0)
    }

    fn matches(&self, other: &Self) -> bool {
        if !self.is_present() || !other.is_present() {
            return false;
        }
        if let (Some(a), Some(b)) = (self.non_empty_address(), other.non_empty_address()) {
            return a == b;
        }
        if let (Some(a), Some(b)) = (self.id, other.id) {
            return a == b;
        }
        !self.name.is_empty() && self.name == other.name
    }
}

#[derive(serde::Deserialize)]
struct ActiveWindow {
    address: String,
}

struct Snapshot {
    clients: Vec<Client>,
    monitors: Vec<Monitor>,
    active_addr: Option<String>,
}

fn hyprctl_snapshot() -> anyhow::Result<Snapshot> {
    let clients = run_hyprctl_json::<Vec<Client>>(&["clients", "-j"])?;
    let monitors = run_hyprctl_json::<Vec<Monitor>>(&["monitors", "-j"])?;
    let active_addr = run_hyprctl_json::<ActiveWindow>(&["activewindow", "-j"])
        .ok()
        .map(|a| a.address)
        .filter(|s| !s.is_empty());
    Ok(Snapshot {
        clients,
        monitors,
        active_addr,
    })
}

fn run_hyprctl_json<T: serde::de::DeserializeOwned>(args: &[&str]) -> anyhow::Result<T> {
    let out = Command::new("hyprctl").args(args).output()?;
    if !out.status.success() {
        anyhow::bail!("hyprctl {args:?} exit {}", out.status);
    }
    Ok(serde_json::from_slice(&out.stdout)?)
}

fn windows_by_output(snap: &Snapshot) -> HashMap<String, Vec<Window>> {
    let monitors: HashMap<i64, &Monitor> = snap.monitors.iter().map(|m| (m.id, m)).collect();
    let active = snap.active_addr.as_deref();
    let mut out: HashMap<String, Vec<Window>> = HashMap::new();
    for c in &snap.clients {
        if !c.mapped {
            continue;
        }
        let Some(mon) = monitors.get(&c.monitor) else {
            continue;
        };
        let on_active = mon.active_workspace.matches(&c.workspace);
        let on_special = mon
            .special_workspace
            .as_ref()
            .is_some_and(|ws| ws.matches(&c.workspace));
        if !on_active && !on_special {
            continue;
        }
        let mut flags = WAYWALLEN_WIN_HAS_NON_MINIMIZED;
        if Some(c.address.as_str()) == active {
            flags |= WAYWALLEN_WIN_HAS_ACTIVE;
        }
        match c.fullscreen {
            1 => flags |= WAYWALLEN_WIN_HAS_MAXIMIZED,
            2 => flags |= WAYWALLEN_WIN_HAS_FULLSCREEN,
            _ => {}
        }
        out.entry(mon.name.clone()).or_default().push(Window {
            application_id: c.class.clone(),
            title: c.title.clone(),
            flags,
        });
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    fn snapshot_from_json(
        clients_json: &str,
        monitors_json: &str,
        active_addr: Option<&str>,
    ) -> Snapshot {
        Snapshot {
            clients: serde_json::from_str(clients_json).expect("clients JSON should parse"),
            monitors: serde_json::from_str(monitors_json).expect("monitors JSON should parse"),
            active_addr: active_addr.map(str::to_string),
        }
    }

    #[test]
    fn hyprland_057_hidden_special_workspace_without_id() {
        let monitors = r#"[
            {
                "id": 0,
                "name": "DP-1",
                "activeWorkspace": { "address": "7", "id": 7, "type": "normal", "name": "7" },
                "specialWorkspace": { "address": "", "type": "", "name": "" }
            },
            {
                "id": 1,
                "name": "DP-2",
                "activeWorkspace": { "address": "1", "id": 1, "type": "normal", "name": "1" },
                "specialWorkspace": { "address": "", "type": "", "name": "" }
            }
        ]"#;
        let clients = r#"[
            {
                "address": "0x1",
                "mapped": true,
                "monitor": 1,
                "workspace": { "address": "1", "id": 1, "type": "normal", "name": "1" },
                "class": "foot",
                "title": "shell",
                "fullscreen": 0
            },
            {
                "address": "0x2",
                "mapped": true,
                "monitor": 1,
                "workspace": { "address": "special:sysmon", "type": "special", "name": "special:sysmon" },
                "class": "btop",
                "title": "btop",
                "fullscreen": 0
            }
        ]"#;

        let out = windows_by_output(&snapshot_from_json(clients, monitors, Some("0x1")));
        assert!(!out.contains_key("DP-1"));
        let dp2 = out.get("DP-2").expect("DP-2 should have visible windows");
        assert_eq!(dp2.len(), 1);
        assert_eq!(dp2[0].application_id, "foot");
        assert_ne!(dp2[0].flags & WAYWALLEN_WIN_HAS_ACTIVE, 0);
    }

    #[test]
    fn hyprland_057_visible_special_workspace_counts_window() {
        let monitors = r#"[
            {
                "id": 1,
                "name": "DP-2",
                "activeWorkspace": { "address": "5", "id": 5, "type": "normal", "name": "5" },
                "specialWorkspace": { "address": "special:sysmon", "type": "special", "name": "special:sysmon" }
            }
        ]"#;
        let clients = r#"[
            {
                "address": "0x2",
                "mapped": true,
                "monitor": 1,
                "workspace": { "address": "special:sysmon", "type": "special", "name": "special:sysmon" },
                "class": "btop",
                "title": "btop",
                "fullscreen": 0
            }
        ]"#;

        let out = windows_by_output(&snapshot_from_json(clients, monitors, Some("0x2")));
        let dp2 = out
            .get("DP-2")
            .expect("visible special workspace should count");
        assert_eq!(dp2.len(), 1);
        assert_eq!(dp2[0].application_id, "btop");
    }

    #[test]
    fn hyprland_057_named_workspace_without_id() {
        let monitors = r#"[
            {
                "id": 0,
                "name": "DP-1",
                "activeWorkspace": { "address": "name:work", "type": "named", "name": "work" },
                "specialWorkspace": { "address": "", "type": "", "name": "" }
            }
        ]"#;
        let clients = r#"[
            {
                "address": "0x3",
                "mapped": true,
                "monitor": 0,
                "workspace": { "address": "name:work", "type": "named", "name": "work" },
                "class": "code",
                "title": "editor",
                "fullscreen": 0
            }
        ]"#;

        let out = windows_by_output(&snapshot_from_json(clients, monitors, None));
        let dp1 = out
            .get("DP-1")
            .expect("active named workspace should count");
        assert_eq!(dp1.len(), 1);
        assert_eq!(dp1[0].application_id, "code");
    }

    #[test]
    fn hyprland_pre_057_numeric_ids_and_special_workspace() {
        let monitors = r#"[
            {
                "id": 0,
                "name": "DP-1",
                "activeWorkspace": { "id": 1, "name": "1" },
                "specialWorkspace": { "id": 0, "name": "" }
            },
            {
                "id": 1,
                "name": "DP-2",
                "activeWorkspace": { "id": 2, "name": "2" },
                "specialWorkspace": { "id": -98, "name": "special:scratch" }
            }
        ]"#;
        let clients = r#"[
            {
                "address": "0x1",
                "mapped": true,
                "monitor": 0,
                "workspace": { "id": 1, "name": "1" },
                "class": "firefox",
                "title": "browser",
                "fullscreen": 0
            },
            {
                "address": "0x2",
                "mapped": true,
                "monitor": 0,
                "workspace": { "id": -99, "name": "special:hidden" },
                "class": "btop",
                "title": "btop",
                "fullscreen": 0
            },
            {
                "address": "0x3",
                "mapped": true,
                "monitor": 1,
                "workspace": { "id": -98, "name": "special:scratch" },
                "class": "foot",
                "title": "scratch",
                "fullscreen": 0
            }
        ]"#;

        let out = windows_by_output(&snapshot_from_json(clients, monitors, None));
        let dp1 = out
            .get("DP-1")
            .expect("DP-1 active normal window should count");
        assert_eq!(dp1.len(), 1);
        assert_eq!(dp1[0].application_id, "firefox");

        let dp2 = out
            .get("DP-2")
            .expect("DP-2 visible special window should count");
        assert_eq!(dp2.len(), 1);
        assert_eq!(dp2[0].application_id, "foot");
    }
}
