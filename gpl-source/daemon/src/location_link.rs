//! 0.7.8: which iAP2 link offers location to a phone.
//!
//! iOS subscribes to location on one link only. Current iPhones identify on
//! Bluetooth first, open the Wi-Fi iAPChannel during CarPlay and then drop the
//! Bluetooth iAP2 link; the receiver serves location on the Wi-Fi iAPChannel
//! only. So by default only the tunnel offers location (as the Audi donor
//! daemon does). r6 offered it on Bluetooth as well: iOS then subscribed on
//! Bluetooth, the request never reached the receiver, and no GPS was sent.
//!
//! A phone whose CarPlay session streams for `STEADY_MS` without ever
//! authenticating the Wi-Fi iAPChannel keeps its Bluetooth iAP2 link for the
//! whole session (the handover close needs the tunnel). Such a phone is
//! remembered, and its later Bluetooth identifications offer location too. A
//! remembered phone seen authenticating the iAPChannel is forgotten again.
//!
//! Store: `wireless_location_bt.conf` next to `wireless_policy.conf`, one peer
//! key per line, at most 16. Log lines carry no phone identifiers.

use std::path::{Path, PathBuf};

/// Streaming time without the Wi-Fi iAPChannel before a phone is remembered.
pub const STEADY_MS: u64 = 30_000;
const MAX_PEERS: usize = 16;

fn store_path(policy_path: &Path) -> PathBuf {
    policy_path.with_file_name("wireless_location_bt.conf")
}

fn valid_key(key: &str) -> bool {
    key.len() == 20
        && key.starts_with("bt:")
        && key[3..].split(':').count() == 6
        && key[3..].split(':').all(|b| b.len() == 2 && b.bytes().all(|c| c.is_ascii_hexdigit()))
}

pub fn load(policy_path: &Path) -> Vec<String> {
    let Ok(text) = std::fs::read_to_string(store_path(policy_path)) else {
        return Vec::new();
    };
    let mut out: Vec<String> = Vec::new();
    for line in text.lines() {
        let key = line.trim().to_ascii_uppercase().replacen("BT:", "bt:", 1);
        if valid_key(&key) && !out.contains(&key) && out.len() < MAX_PEERS {
            out.push(key);
        }
    }
    out
}

pub fn remembers(policy_path: &Path, key: &str) -> bool {
    let key = key.to_ascii_uppercase().replacen("BT:", "bt:", 1);
    valid_key(&key) && load(policy_path).contains(&key)
}

fn write(policy_path: &Path, keys: &[String]) {
    let path = store_path(policy_path);
    if keys.is_empty() {
        let _ = std::fs::remove_file(&path);
        return;
    }
    let mut body = String::new();
    for key in keys {
        body.push_str(key);
        body.push('\n');
    }
    let tmp = path.with_extension("tmp");
    if std::fs::write(&tmp, &body).is_ok() && std::fs::rename(&tmp, &path).is_ok() {
        return;
    }
    let _ = std::fs::remove_file(&tmp);
    let _ = std::fs::write(&path, &body);
}

/// Returns true when the store changed.
pub fn remember(policy_path: &Path, key: &str) -> bool {
    let key = key.to_ascii_uppercase().replacen("BT:", "bt:", 1);
    if !valid_key(&key) {
        return false;
    }
    let mut keys = load(policy_path);
    if keys.contains(&key) {
        return false;
    }
    keys.insert(0, key);
    keys.truncate(MAX_PEERS);
    write(policy_path, &keys);
    true
}

/// Returns true when the store changed.
pub fn forget(policy_path: &Path, key: &str) -> bool {
    let key = key.to_ascii_uppercase().replacen("BT:", "bt:", 1);
    let mut keys = load(policy_path);
    let before = keys.len();
    keys.retain(|k| k != &key);
    if keys.len() == before {
        return false;
    }
    write(policy_path, &keys);
    true
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Verdict {
    /// CarPlay streamed STEADY_MS without the Wi-Fi iAPChannel.
    NoChannel,
    /// The Wi-Fi iAPChannel authenticated during this phone's session.
    Channel,
}

/// Watches one streaming session per media owner.
#[derive(Default)]
pub struct Watch {
    owner: Option<String>,
    since: u64,
    verdict: Option<Verdict>,
}

impl Watch {
    /// `owner`: the receiver's active media peer key; `streaming`: AirPlay
    /// streaming; `tunnel`: Wi-Fi iAPChannel authenticated. Returns each new
    /// verdict once with the owner key (never logged).
    pub fn step(
        &mut self,
        owner: Option<&str>,
        streaming: bool,
        tunnel: bool,
        now_ms: u64,
    ) -> Option<(Verdict, String)> {
        let owner = if streaming { owner } else { None };
        if self.owner.as_deref() != owner {
            self.owner = owner.map(str::to_string);
            self.since = now_ms;
            self.verdict = None;
        }
        let key = self.owner.clone()?;
        let next = if tunnel {
            Verdict::Channel
        } else if self.verdict.is_none() && now_ms.saturating_sub(self.since) >= STEADY_MS {
            Verdict::NoChannel
        } else {
            return None;
        };
        if self.verdict == Some(next) {
            return None;
        }
        self.verdict = Some(next);
        Some((next, key))
    }
}

/// Persist a verdict; logs only when the stored choice changes.
pub fn apply(policy_path: &Path, verdict: Verdict, key: &str) {
    match verdict {
        Verdict::NoChannel => {
            if remember(policy_path, key) {
                eprintln!(
                    "[location] CarPlay ran {} s without the Wi-Fi iAP2 channel: this phone gets location on Bluetooth from its next connection",
                    STEADY_MS / 1000
                );
            }
        }
        Verdict::Channel => {
            if forget(policy_path, key) {
                eprintln!("[location] Wi-Fi iAP2 channel opened: this phone's location is back to Wi-Fi only");
            }
        }
    }
}

/// The RFCOMM machine's config for this peer: location on Bluetooth when
/// forced (CP_LOCATION_RFCOMM=1) or when the phone is remembered.
pub fn rfcomm_config(
    config: &crate::control::Config,
    peer_key: Option<&str>,
    policy_path: &Path,
) -> crate::control::Config {
    let mut config = config.clone();
    if !config.location_rfcomm && peer_key.is_some_and(|key| remembers(policy_path, key)) {
        eprintln!("[location] Bluetooth identification offers location (phone without the Wi-Fi iAP2 channel last time)");
        config.location_rfcomm = true;
    }
    config
}

#[cfg(test)]
mod tests {
    use super::*;

    const A: &str = "bt:00:11:22:33:44:55";
    const B: &str = "bt:66:77:88:99:AA:BB";

    fn policy() -> (tempfile_dir::Dir, PathBuf) {
        let dir = tempfile_dir::Dir::new();
        let path = dir.path().join("wireless_policy.conf");
        (dir, path)
    }

    mod tempfile_dir {
        pub struct Dir(std::path::PathBuf);
        impl Dir {
            pub fn new() -> Self {
                static N: std::sync::atomic::AtomicU32 = std::sync::atomic::AtomicU32::new(0);
                let n = N.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
                let p = std::env::temp_dir().join(format!("loclink-{}-{n}", std::process::id()));
                let _ = std::fs::remove_dir_all(&p);
                std::fs::create_dir_all(&p).unwrap();
                Self(p)
            }
            pub fn path(&self) -> &std::path::Path {
                &self.0
            }
        }
        impl Drop for Dir {
            fn drop(&mut self) {
                let _ = std::fs::remove_dir_all(&self.0);
            }
        }
    }

    #[test]
    fn store_remembers_and_forgets() {
        let (_d, p) = policy();
        assert!(!remembers(&p, A));
        assert!(remember(&p, A));
        assert!(!remember(&p, A));
        assert!(remember(&p, B));
        assert!(remembers(&p, A) && remembers(&p, B));
        assert!(remembers(&p, &A.to_ascii_lowercase()));
        assert!(forget(&p, A));
        assert!(!forget(&p, A));
        assert!(!remembers(&p, A) && remembers(&p, B));
        assert!(forget(&p, B));
        assert!(!store_path(&p).exists());
        assert!(!remember(&p, "bt:zz"));
    }

    #[test]
    fn store_caps_and_ignores_junk() {
        let (_d, p) = policy();
        std::fs::write(store_path(&p), "junk\nbt:00:11\n\nbt:00:11:22:33:44:55\nbt:00:11:22:33:44:55\n").unwrap();
        assert_eq!(load(&p), vec![A.to_string()]);
        for i in 0..20u8 {
            remember(&p, &format!("bt:00:00:00:00:00:{i:02X}"));
        }
        assert_eq!(load(&p).len(), MAX_PEERS);
    }

    #[test]
    fn watch_no_channel_after_steady_streaming() {
        let mut w = Watch::default();
        assert_eq!(w.step(Some(A), true, false, 1_000), None);
        assert_eq!(w.step(Some(A), true, false, 1_000 + STEADY_MS - 1), None);
        assert_eq!(w.step(Some(A), true, false, 1_000 + STEADY_MS), Some((Verdict::NoChannel, A.into())));
        assert_eq!(w.step(Some(A), true, false, 90_000), None);
        // The channel opening later still counts.
        assert_eq!(w.step(Some(A), true, true, 95_000), Some((Verdict::Channel, A.into())));
        assert_eq!(w.step(Some(A), true, true, 96_000), None);
    }

    #[test]
    fn watch_channel_before_steady_and_resets() {
        let mut w = Watch::default();
        assert_eq!(w.step(Some(A), true, false, 0), None);
        assert_eq!(w.step(Some(A), true, true, 2_000), Some((Verdict::Channel, A.into())));
        assert_eq!(w.step(Some(A), true, false, 2_000 + STEADY_MS * 2), None);
        // Streaming stops: no verdict, and the clock restarts.
        assert_eq!(w.step(Some(A), false, false, 100_000), None);
        assert_eq!(w.step(None, false, false, 200_000), None);
        assert_eq!(w.step(Some(B), true, false, 300_000), None);
        assert_eq!(w.step(Some(B), true, false, 300_000 + STEADY_MS), Some((Verdict::NoChannel, B.into())));
        // No owner while streaming: nothing.
        let mut w = Watch::default();
        assert_eq!(w.step(None, true, false, 0), None);
        assert_eq!(w.step(None, true, false, STEADY_MS * 3), None);
    }

    #[test]
    fn rfcomm_config_follows_store() {
        let (_d, p) = policy();
        let mut cfg = crate::control::tests_config();
        cfg.location_rfcomm = false;
        assert!(!rfcomm_config(&cfg, Some(A), &p).location_rfcomm);
        assert!(!rfcomm_config(&cfg, None, &p).location_rfcomm);
        remember(&p, A);
        assert!(rfcomm_config(&cfg, Some(A), &p).location_rfcomm);
        assert!(!rfcomm_config(&cfg, Some(B), &p).location_rfcomm);
        cfg.location_rfcomm = true;
        assert!(rfcomm_config(&cfg, Some(B), &p).location_rfcomm);
    }
}
