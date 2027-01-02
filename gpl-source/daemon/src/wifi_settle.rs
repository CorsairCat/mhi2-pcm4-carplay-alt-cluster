//! 0.7.2: Wi-Fi settle hold before a CarPlay session starts.
//!
//! On the CN car (0.7.0/0.7.1 logs, 6 cold boots) the phone joined the car's
//! Wi-Fi about 0.7 s after the 0x5703 Wi-Fi details and the first session
//! started about 6 s after that join: 5 of those 6 first sessions stopped
//! within seconds. Every session that started 22 s or more after the join
//! worked. Now an RFCOMM CarPlay offer waits until a station has been on the
//! car's Wi-Fi for `SETTLE_MS` (seen by the 2 s `uap0 sta_list` sampler, so the
//! real age is up to 2 s more), at most `HOLD_EXTRA_MS` past the wait from the
//! first check.
//! The offer goes through the existing deferral path (defer_offer /
//! resume_deferred), so the receiver is not started while it waits.
//!
//! A redial (the phone already on the Wi-Fi) or a car without station data
//! (`CP_STA_MONITOR=0`) is not held. The hold is per RFCOMM generation.
//!
//! 0.7.9: the wait is set on the CarPlay settings page (15, 10, 5 or 1 s; the
//! root keeper writes `wifi-settle.conf`, `seconds=N`, next to the policy
//! store). Read when a hold begins, so a change applies to the next start.
//! The cap stays `HOLD_EXTRA_MS` past the wait.
//!
//! 0.8.5-rc2: the default (no file, or a value not offered) is 1 s, was 15 s.
//! The 15 s came from the 0.7.0/0.7.1 CN first-session drops, whose logs also
//! had the Bluetooth close 0.1 s after streaming that 0.7.1 fixed (handover.rs). While a hold runs the stall
//! watchdog stands aside (`holding`): the phone's 0x4300 is waiting on us.
//!
//! Logged (no identifiers): when a station joins and leaves the car Wi-Fi with
//! how long it stayed, and for every CarPlay start how long the phone had
//! been on the Wi-Fi.

use std::sync::Mutex;

pub(crate) const SETTLE_MS: u64 = 1_000;
// JP requires a real station. Keep the existing, separate join deadline
// for slow association. Only the wait after association is shortened.
const MAX_HOLD_MS: u64 = 25_000;
/// How long past the wait a hold may last when the phone never settles
/// (10 s, as 0.7.2-0.8.5-rc1: 25 s cap for the 15 s wait).
pub(crate) const HOLD_EXTRA_MS: u64 = 10_000;
/// The settings page offers these waits (seconds).
pub(crate) const CHOICES: [u64; 4] = [1, 5, 10, 15];

/// `seconds=N` with N one of `CHOICES`; anything else is the default.
pub(crate) fn parse_settle_ms(text: Option<&str>) -> u64 {
    text.and_then(|t| {
        t.lines().rev().find_map(|l| {
            l.trim().strip_prefix("seconds=").and_then(|v| v.trim().parse::<u64>().ok())
        })
    })
    .filter(|s| CHOICES.contains(s))
    .map_or(SETTLE_MS, |s| s * 1000)
}

static SETTLE_FILE: Mutex<Option<std::path::PathBuf>> = Mutex::new(None);

/// The policy store's path; the wait file sits next to it.
pub(crate) fn set_policy_path(policy_path: &std::path::Path) {
    if let Ok(mut f) = SETTLE_FILE.lock() {
        *f = Some(policy_path.with_file_name("wifi-settle.conf"));
    }
}

fn configured_settle_ms() -> u64 {
    let path = SETTLE_FILE.lock().ok().and_then(|f| f.clone());
    let text = path.and_then(|p| {
        use std::io::Read;
        let mut s = String::new();
        std::fs::File::open(p).ok()?.take(256).read_to_string(&mut s).ok()?;
        Some(s)
    });
    parse_settle_ms(text.as_deref())
}

#[derive(Debug, Default, Clone, PartialEq, Eq)]
pub(crate) struct WifiSettle {
    /// When the sampler first reported a station after reporting none.
    joined_at: Option<u64>,
    /// Generation being held, when the hold began and whether it was logged.
    held: Option<(u32, u64)>,
    /// Generation already released (no further holds or logs for it).
    released: Option<u32>,
    /// The wait for the current hold (0 = SETTLE_MS).
    settle_ms: u64,
}

#[derive(Debug, PartialEq, Eq)]
pub(crate) enum Change {
    None,
    Joined,
    /// Left after this many ms on the Wi-Fi.
    Left(u64),
}

#[derive(Debug, PartialEq, Eq)]
pub(crate) enum Verdict {
    /// Start now without a hold (phone Wi-Fi age, if known).
    Go(Option<u64>),
    /// Already started for this generation: go, log nothing.
    Done,
    /// Hold; log once when the hold begins (age_ms of the join, if any).
    HoldBegan(Option<u64>),
    Holding,
    /// Released after holding: phone Wi-Fi age, or None when the cap ended it.
    Released { held_ms: u64, age_ms: Option<u64> },
}

impl WifiSettle {
    /// `stations`: last sampler count (None = no data).
    pub fn observe(&mut self, stations: Option<usize>, now: u64) -> Change {
        match (stations, self.joined_at) {
            (Some(0) | None, Some(at)) => {
                self.joined_at = None;
                self.released = None;
                Change::Left(now.saturating_sub(at))
            }
            (Some(n), None) if n > 0 => {
                self.joined_at = Some(now);
                Change::Joined
            }
            _ => Change::None,
        }
    }

    fn wait_ms(&self) -> u64 {
        if self.settle_ms == 0 { SETTLE_MS } else { self.settle_ms }
    }

    /// True while `generation`'s offer is held.
    pub fn is_holding(&self, generation: u32) -> bool {
        matches!(self.held, Some((g, _)) if g == generation)
    }

    pub fn check(&mut self, generation: u32, stations: Option<usize>, now: u64) -> Verdict {
        self.check_with(generation, stations, now, None)
    }

    // A time limit ends the attempt. It never proves an association.
    fn check_jp(&mut self, g: u32, stations: Option<usize>, now: u64, configured: Option<u64>) -> Verdict {
        self.observe(stations, now);
        let age = self.joined_at.map(|at| now.saturating_sub(at));
        if self.released == Some(g) && age.is_some() { return Verdict::Done; }
        if !self.is_holding(g) {
            self.settle_ms = configured.unwrap_or(SETTLE_MS);
            if age.is_some_and(|a| a >= self.wait_ms()) {
                self.held = None;
                self.released = Some(g);
                return Verdict::Go(age);
            }
            self.held = Some((g, now));
            return Verdict::HoldBegan(age);
        }
        if self.expired(g, now) || !age.is_some_and(|a| a >= self.wait_ms()) {
            return Verdict::Holding;
        }
        let (_, begin) = self.held.take().unwrap();
        self.released = Some(g);
        Verdict::Released { held_ms: now.saturating_sub(begin), age_ms: age }
    }

    // Only move the join deadline for the pending offer. Keep the actual
    // station age, including a phone that joined during a long stock dialog.
    fn restart_join(&mut self, g: u32, now: u64) {
        if self.is_holding(g) { self.held = Some((g, now)); }
    }

    fn expired(&self, g: u32, now: u64) -> bool {
        self.held.is_some_and(|(gen_id, begin)| gen_id == g &&
            now.saturating_sub(begin) >= MAX_HOLD_MS &&
            self.joined_at.is_none_or(|j| j.saturating_sub(begin) >= MAX_HOLD_MS))
    }

    /// `settle_ms`: the configured wait, taken when a hold begins.
    pub fn check_with(
        &mut self,
        generation: u32,
        stations: Option<usize>,
        now: u64,
        settle_ms: Option<u64>,
    ) -> Verdict {
        self.observe(stations, now);
        let age = self.joined_at.map(|at| now.saturating_sub(at));
        if self.released == Some(generation) {
            return Verdict::Done;
        }
        if stations.is_none() {
            self.released = Some(generation);
            return Verdict::Go(age);
        }
        let (began, fresh) = match self.held {
            Some((g, at)) if g == generation => (at, false),
            _ => (now, true),
        };
        if fresh {
            self.settle_ms = settle_ms.unwrap_or(SETTLE_MS);
        }
        let wait = self.wait_ms();
        let cap = wait + HOLD_EXTRA_MS;
        if age.is_some_and(|a| a >= wait) || now.saturating_sub(began) >= cap {
            self.released = Some(generation);
            self.held = None;
            if fresh {
                return Verdict::Go(age);
            }
            return Verdict::Released {
                held_ms: now.saturating_sub(began),
                age_ms: age.filter(|a| *a >= wait),
            };
        }
        self.held = Some((generation, began));
        if fresh { Verdict::HoldBegan(age) } else { Verdict::Holding }
    }
}

static SETTLE: Mutex<WifiSettle> = Mutex::new(WifiSettle {
    joined_at: None,
    held: None,
    released: None,
    settle_ms: 0,
});

pub(crate) fn jp_restart_join(g: u32, now: u64, reason: &str) {
    if crate::wifi_ie::jp_monitor() && let Ok(mut s) = SETTLE.lock() && s.is_holding(g) {
        s.restart_join(g, now);
        eprintln!("[JP9] join clock reset gen={g} reason={reason} limit_ms={MAX_HOLD_MS}");
    }
}

pub(crate) fn jp_expired(g: u32, now: u64) -> bool {
    crate::wifi_ie::jp_monitor() && SETTLE.lock().is_ok_and(|s| s.expired(g, now))
}

pub(crate) fn new_link() {
    if crate::wifi_ie::jp_monitor() && let Ok(mut s) = SETTLE.lock() {
        s.held = None;
        s.released = None;
    }
}

/// True while the offer of `generation` is held for the Wi-Fi settle wait
/// (no side effects; the stall watchdog asks this every loop).
pub(crate) fn holding(generation: u32) -> bool {
    SETTLE.lock().is_ok_and(|s| s.is_holding(generation))
}

/// Called once per loop pass so the join time is taken when the sampler
/// first reports the phone, not when an offer arrives.
pub(crate) fn observe(now: u64) {
    let stations = crate::wifi_ie::ap_station_count();
    let change = match SETTLE.lock() {
        Ok(mut s) => s.observe(stations, now),
        Err(_) => return,
    };
    match change {
        Change::Joined => eprintln!(
            "[wifi-settle] phone on the car Wi-Fi (stations={}); CarPlay may start {} s after this",
            stations.unwrap_or(0),
            configured_settle_ms() / 1000
        ),
        Change::Left(ms) => eprintln!("[wifi-settle] car Wi-Fi now empty; the phone was connected {ms} ms"),
        Change::None => {}
    }
}

/// True while the offer of `generation` must wait. Logs the hold and release.
pub(crate) fn hold(generation: u32, now: u64) -> bool {
    let fresh = !holding(generation);
    let configured = fresh.then(configured_settle_ms);
    let Ok(mut s) = SETTLE.lock() else {
        return crate::wifi_ie::jp_monitor();
    };
    let wait_s = configured.unwrap_or(s.wait_ms()) / 1000;
    let stations = crate::wifi_ie::ap_station_count();
    let verdict = if crate::wifi_ie::jp_monitor() {
        let verdict = s.check_jp(generation, stations, now, configured);
        if verdict == Verdict::HoldBegan(None) {
            eprintln!("[JP8] association wait gen={generation} sta={stations:?} join_limit_ms={MAX_HOLD_MS} settle_s={wait_s}");
            return true;
        }
        verdict
    } else {
        s.check_with(generation, stations, now, configured)
    };
    match verdict {
        Verdict::Go(age) => {
            match age {
                Some(a) => eprintln!(
                    "[wifi-settle] generation {generation}: CarPlay start, phone on the car Wi-Fi {a} ms"
                ),
                None => eprintln!(
                    "[wifi-settle] generation {generation}: CarPlay start, phone Wi-Fi time unknown"
                ),
            }
            false
        }
        Verdict::Done => false,
        Verdict::Holding => true,
        Verdict::HoldBegan(age) => {
            match age {
                Some(a) => eprintln!(
                    "[wifi-settle] generation {generation}: holding the CarPlay start until the phone has been on the car Wi-Fi {wait_s} s (now {a} ms)"
                ),
                None => eprintln!(
                    "[wifi-settle] generation {generation}: holding the CarPlay start; phone not on the car Wi-Fi yet (need {wait_s} s, at most {} s)",
                    HOLD_EXTRA_MS / 1000 + wait_s
                ),
            }
            true
        }
        Verdict::Released { held_ms, age_ms } if crate::wifi_ie::jp_monitor() => {
            eprintln!("[JP9] station stable gen={generation} hold_ms={held_ms} age_ms={age_ms:?}; admission pending");
            false
        }
        Verdict::Released { held_ms, age_ms } => {
            match age_ms {
                Some(a) => eprintln!(
                    "[wifi-settle] generation {generation}: CarPlay start after holding {held_ms} ms, phone on the car Wi-Fi {a} ms"
                ),
                None => eprintln!(
                    "[wifi-settle] generation {generation}: CarPlay start after holding {held_ms} ms (limit reached; phone Wi-Fi not settled)"
                ),
            }
            false
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn jp9_r8_join_after_original_deadline_and_late_decision() {
        let mut s = WifiSettle::default();
        assert_eq!(s.check_jp(1,Some(0),77637,None),Verdict::HoldBegan(None));
        s.restart_join(1,92806);
        assert!(!s.expired(1,102650));
        assert_eq!(s.check_jp(1,Some(1),108166,None),Verdict::Holding);
        assert!(!s.expired(1,123199));
        assert!(matches!(s.check_jp(1,Some(1),123199,None),Verdict::Released{..}));
        s.check_jp(3,Some(0),150000,None);
        s.restart_join(1,171000);
        assert!(s.expired(3,175000));
        s.restart_join(3,192000);
        assert!(!s.expired(3,216999));
        assert!(s.expired(3,217000));
    }

    #[test]
    fn jp181_settle_only_after_association_and_never_after_expiry() {
        for ms in [None, Some(1_000), Some(5_000), Some(10_000), Some(15_000)] {
            let mut s = WifiSettle::default();
            let delay = ms.unwrap_or(1_000);
            assert_eq!(s.check_jp(1,Some(0),0,ms),Verdict::HoldBegan(None));
            assert_eq!(s.check_jp(1,Some(1),24_999,None),Verdict::Holding);
            assert_eq!(s.check_jp(1,Some(1),24_998+delay,None),Verdict::Holding);
            assert_eq!(s.check_jp(1,Some(1),24_999+delay,None),
                       Verdict::Released { held_ms:24_999+delay, age_ms:Some(delay) });
            assert_eq!(s.check_jp(1,Some(0),41_000,ms),Verdict::HoldBegan(None));
            assert_eq!(s.check_jp(1,Some(1),66_000,None),Verdict::Holding);
            assert!(s.expired(1,66_000));
        }
    }

    // Reproduce the original field timelines with the selectable 15 s policy.
    #[test]
    fn jp8_black_screen_trace_requires_settle_before_start() {
        let mut s = WifiSettle::default();
        s.observe(Some(1), 93967);
        assert!(matches!(s.check_jp(1,Some(1),99158,Some(15_000)),Verdict::HoldBegan(Some(_))));
        assert_eq!(s.check_jp(1,Some(1),108966,None),Verdict::Holding);
        assert!(matches!(s.check_jp(1,Some(1),108978,None),Verdict::Released{..}));
        assert_eq!(s.check_jp(1,Some(1),110734,None),Verdict::Done);
        assert_eq!(s.check_jp(1,Some(0),110735,None),Verdict::HoldBegan(None));
    }

    #[test]
    fn jp8_manual_tap_zero_stations_then_reconnect() {
        let mut s = WifiSettle::default();
        let mut r = crate::recovery::Recovery::default();
        r.reset(Some(1));
        assert!(!r.jp_can_wait(1,true));
        r.defer_offer(1,vec![43]);
        assert!(!r.jp_can_wait(1,false));
        assert!(r.jp_can_wait(1,true));
        assert_eq!(s.check_jp(1,Some(0),83865,None),Verdict::HoldBegan(None));
        assert_eq!(s.check_jp(1,Some(0),100561,None),Verdict::Holding);
        assert!(r.jp_wait_for_station(1,true));
        assert!(!r.jp_wait_for_station(2,true));
        assert!(r.jp_tapped(1) && !r.is_starting(1));
        assert_eq!(s.check_jp(1,Some(0),108865,None),Verdict::Holding);
        assert!(s.expired(1,108865));
        r.denied(1);
        assert!(!r.jp_tapped(1) && r.resume_deferred(1,true).is_none());
        r.reset(Some(2));
        r.defer_offer(2,vec![44]);
        assert_eq!(s.check_jp(2,None,111000,Some(15_000)),Verdict::HoldBegan(None));
        assert!(r.jp_wait_for_station(2,true));
        assert_eq!(s.check_jp(2,Some(1),135000,None),Verdict::Holding);
        assert!(!s.expired(2,139000));
        assert_eq!(s.check_jp(2,Some(1),149999,None),Verdict::Holding);
        assert!(matches!(s.check_jp(2,Some(1),150000,None),Verdict::Released{..}));
        assert_eq!(r.resume_deferred(2,true),Some(vec![44]));
        assert!(!r.jp_tapped(2) && r.resume_deferred(2,true).is_none());
    }
    #[test]
    fn fresh_join_is_held_until_settled() {
        let mut s = WifiSettle::default();
        s.observe(Some(0), 0);
        s.observe(Some(1), 44_000); // phone joins
        assert_eq!(s.check_with(1, Some(1), 50_000, Some(15_000)), Verdict::HoldBegan(Some(6_000)));
        assert_eq!(s.check(1, Some(1), 58_999), Verdict::Holding);
        assert_eq!(
            s.check(1, Some(1), 59_000),
            Verdict::Released { held_ms: 9_000, age_ms: Some(15_000) }
        );
        assert_eq!(s.check(1, Some(1), 59_100), Verdict::Done, "released once per generation");
    }

    #[test]
    fn settled_phone_and_unknown_station_data_go_at_once() {
        let mut s = WifiSettle::default();
        s.observe(Some(1), 10_000);
        assert_eq!(s.check(1, Some(1), 30_000), Verdict::Go(Some(20_000)), "redial: already 20 s on Wi-Fi");
        let mut s = WifiSettle::default();
        assert_eq!(s.check(1, None, 30_000), Verdict::Go(None), "no sampler data");
        assert_eq!(s.check(1, None, 30_050), Verdict::Done, "logged once");
    }

    #[test]
    fn configured_wait_parses_and_applies() {
        assert_eq!(parse_settle_ms(None), 1_000);
        assert_eq!(parse_settle_ms(Some("seconds=5\n")), 5_000);
        assert_eq!(parse_settle_ms(Some("seconds=10")), 10_000);
        assert_eq!(parse_settle_ms(Some("seconds=1")), 1_000);
        assert_eq!(parse_settle_ms(Some("seconds=15")), 15_000);
        assert_eq!(parse_settle_ms(Some("seconds=2")), 1_000);
        assert_eq!(parse_settle_ms(Some("seconds=7")), 1_000, "only the page's choices");
        assert_eq!(parse_settle_ms(Some("seconds=0")), 1_000);
        assert_eq!(parse_settle_ms(Some("junk")), 1_000);
        let mut s = WifiSettle::default();
        s.observe(Some(0), 0);
        s.observe(Some(1), 10_000);
        assert_eq!(s.check_with(1, Some(1), 11_000, Some(5_000)), Verdict::HoldBegan(Some(1_000)));
        assert!(s.is_holding(1) && !s.is_holding(2));
        // A later file change does not move a running hold.
        assert_eq!(s.check_with(1, Some(1), 14_999, None), Verdict::Holding);
        assert_eq!(s.check_with(1, Some(1), 15_000, None), Verdict::Released { held_ms: 4_000, age_ms: Some(5_000) });
        assert!(!s.is_holding(1));
        // 5 s wait: the cap is 15 s when the phone never joins.
        let mut s = WifiSettle::default();
        assert_eq!(s.check_with(2, Some(0), 0, Some(5_000)), Verdict::HoldBegan(None));
        assert_eq!(s.check_with(2, Some(0), 14_999, None), Verdict::Holding);
        assert_eq!(s.check_with(2, Some(0), 15_000, None), Verdict::Released { held_ms: 15_000, age_ms: None });
        // 1 s wait: released 1 s after the join.
        let mut s = WifiSettle::default();
        s.observe(Some(1), 20_000);
        assert_eq!(s.check_with(3, Some(1), 20_200, Some(1_000)), Verdict::HoldBegan(Some(200)));
        assert_eq!(s.check_with(3, Some(1), 20_999, None), Verdict::Holding);
        assert_eq!(s.check_with(3, Some(1), 21_000, None), Verdict::Released { held_ms: 800, age_ms: Some(1_000) });
        // Already on the Wi-Fi longer than the wait: no hold.
        let mut s = WifiSettle::default();
        s.observe(Some(1), 0);
        assert_eq!(s.check_with(4, Some(1), 2_000, Some(1_000)), Verdict::Go(Some(2_000)));
    }

    #[test]
    fn default_wait_is_one_second() {
        // 0.8.5-rc2: no file -> 1 s after the join; 11 s cap when the phone never joins.
        let mut s = WifiSettle::default();
        s.observe(Some(0), 0);
        s.observe(Some(1), 10_000);
        assert_eq!(s.check(1, Some(1), 10_300), Verdict::HoldBegan(Some(300)));
        assert_eq!(s.check(1, Some(1), 10_999), Verdict::Holding);
        assert_eq!(s.check(1, Some(1), 11_000), Verdict::Released { held_ms: 700, age_ms: Some(1_000) });
        let mut s = WifiSettle::default();
        assert_eq!(s.check(2, Some(0), 0), Verdict::HoldBegan(None));
        assert_eq!(s.check(2, Some(0), 10_999), Verdict::Holding);
        assert_eq!(s.check(2, Some(0), 11_000), Verdict::Released { held_ms: 11_000, age_ms: None });
    }

    #[test]
    fn hold_is_capped_when_the_phone_never_joins() {
        let mut s = WifiSettle::default();
        assert_eq!(s.check_with(2, Some(0), 40_000, Some(15_000)), Verdict::HoldBegan(None));
        assert_eq!(s.check(2, Some(0), 64_999), Verdict::Holding);
        assert_eq!(s.check(2, Some(0), 65_000), Verdict::Released { held_ms: 25_000, age_ms: None });
    }

    #[test]
    fn rejoin_restarts_the_age_and_new_generation_is_held_again() {
        let mut s = WifiSettle::default();
        s.observe(Some(1), 0);
        assert_eq!(s.check(1, Some(1), 20_000), Verdict::Go(Some(20_000)));
        assert_eq!(s.observe(Some(0), 30_000), Change::Left(30_000)); // phone left
        assert_eq!(s.observe(Some(1), 40_000), Change::Joined); // and came back
        assert_eq!(s.observe(Some(1), 41_000), Change::None);
        assert_eq!(s.check_with(2, Some(1), 42_000, Some(15_000)), Verdict::HoldBegan(Some(2_000)));
        assert_eq!(s.check(2, Some(1), 55_000), Verdict::Released { held_ms: 13_000, age_ms: Some(15_000) });
    }
}
