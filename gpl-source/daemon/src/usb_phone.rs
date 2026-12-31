//! 0.8.2: the phone that was plugged in.
//!
//! The wired add-on (libpcm4-iap2-rgd.so in stock mm-ipod) asks the iPhone for
//! 0x4E0E DeviceTransportIdentifierNotification and writes its Bluetooth
//! address here as `bt:AA:BB:CC:DD:EE:FF`. It removes the file at each new
//! identification (a new plug-in), so the file only ever names the phone of
//! the current or last wired session. The daemon reads and removes it once, at
//! the wired release, and dials that phone first: also a phone that is not a
//! CarPlay phone yet (the user just used it over the cable), never one that
//! is rejected, said CarPlay is unavailable this drive, or is denied, and
//! never while wireless or automatic connection is off. No record: 0.8.0
//! behaviour.
//!
//! The add-on's own log never holds the address; the daemon log names the
//! phone by its key, as it does for every phone.

use std::path::{Path, PathBuf};

pub(crate) const USB_PHONE_PATH: &str = "/ramdisk/var/run/pcm4-wireless/usb-phone";

pub(crate) struct UsbPhone {
    path: PathBuf,
}

impl UsbPhone {
    pub(crate) fn new(path: impl Into<PathBuf>) -> Self {
        Self { path: path.into() }
    }

    /// Reads and removes the record. None when absent or not one address line.
    pub(crate) fn take(&self) -> Option<[u8; 6]> {
        let text = std::fs::read_to_string(&self.path).ok();
        let _ = std::fs::remove_file(&self.path);
        parse(text.as_deref()?)
    }

    /// Drops a record left from before this daemon started.
    pub(crate) fn discard(&self) -> bool {
        std::fs::remove_file(&self.path).is_ok()
    }

    #[cfg(test)]
    pub(crate) fn path(&self) -> &Path {
        &self.path
    }
}

fn parse(text: &str) -> Option<[u8; 6]> {
    let line = text.strip_suffix('\n').unwrap_or(text);
    if line.len() > 32 || line.contains('\n') {
        return None;
    }
    let addr = crate::bt_reconnect::sdk_address(line)?;
    (addr != [0; 6]).then_some(addr)
}

/// Why the USB phone is not dialled, or None when it may be.
pub(crate) fn refusal(
    policy: &Path,
    peer: [u8; 6],
    rejected: bool,
    unavailable: bool,
    deleted: bool,
) -> Option<&'static str> {
    if rejected {
        Some("rejected (declined or refused)")
    } else if unavailable {
        Some("it said CarPlay is unavailable this drive")
    } else if deleted {
        Some("deleted from the PCM this drive")
    } else if !crate::recovery::is_wireless_enabled_and_not_denied(policy, peer)
        || !crate::recovery::is_auto_connect_on(policy)
    {
        Some("wireless or automatic connection off, or phone denied")
    } else {
        None
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tmp(name: &str) -> PathBuf {
        std::env::temp_dir().join(format!("pcm4-usb-phone-{name}-{}", std::process::id()))
    }

    #[test]
    fn take_reads_once_and_removes() {
        let p = UsbPhone::new(tmp("take"));
        std::fs::write(p.path(), "bt:AA:BB:CC:DD:EE:0F\n").unwrap();
        assert_eq!(p.take(), Some([0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x0F]));
        assert!(!p.path().exists());
        assert_eq!(p.take(), None, "consumed once");
    }

    #[test]
    fn malformed_or_missing_is_none_and_removed() {
        let p = UsbPhone::new(tmp("bad"));
        assert_eq!(p.take(), None);
        for bad in [
            "",
            "bt:AA:BB:CC:DD:EE\n",
            "AA:BB:CC:DD:EE:0F\n",
            "bt:00:00:00:00:00:00\n",
            "bt:AA:BB:CC:DD:EE:0F\nbt:11:22:33:44:55:66\n",
            "bt:GG:BB:CC:DD:EE:0F\n",
        ] {
            std::fs::write(p.path(), bad).unwrap();
            assert_eq!(p.take(), None, "{bad:?}");
            assert!(!p.path().exists());
        }
        std::fs::write(p.path(), "bt:aa:bb:cc:dd:ee:0f").unwrap();
        assert_eq!(p.take(), Some([0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x0F]), "lower case, no newline");
    }

    #[test]
    fn stale_record_from_before_the_daemon_is_discarded() {
        let p = UsbPhone::new(tmp("stale"));
        std::fs::write(p.path(), "bt:AA:BB:CC:DD:EE:0F\n").unwrap();
        assert!(p.discard());
        assert_eq!(p.take(), None);
        assert!(!p.discard());
    }

    #[test]
    fn refusal_rules() {
        let path = tmp("policy");
        let phone = [0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x0F];
        let other = [0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01];
        // A phone the policy has never seen (not a CarPlay phone yet) may be dialled.
        std::fs::write(&path, "version=1\nwireless=1\nauto=1\nknown=bt:AA:BB:CC:DD:EE:01\n").unwrap();
        assert_eq!(refusal(&path, phone, false, false, false), None);
        assert_eq!(refusal(&path, other, false, false, false), None);
        // No policy file yet (first boot): wireless defaults on.
        let none = tmp("policy-none");
        assert_eq!(refusal(&none, phone, false, false, false), None);
        assert!(refusal(&path, phone, true, false, false).is_some());
        assert!(refusal(&path, phone, false, true, false).is_some());
        assert!(refusal(&path, phone, false, false, true).is_some());
        std::fs::write(&path, "version=1\nwireless=1\nauto=1\ndenied=bt:AA:BB:CC:DD:EE:0F\n").unwrap();
        assert!(refusal(&path, phone, false, false, false).is_some(), "denied");
        assert_eq!(refusal(&path, other, false, false, false), None);
        std::fs::write(&path, "version=1\nwireless=0\nauto=1\n").unwrap();
        assert!(refusal(&path, phone, false, false, false).is_some(), "wireless off");
        std::fs::write(&path, "version=1\nwireless=1\nauto=0\n").unwrap();
        assert!(refusal(&path, phone, false, false, false).is_some(), "automatic connection off");
        std::fs::remove_file(&path).unwrap();
    }
}
