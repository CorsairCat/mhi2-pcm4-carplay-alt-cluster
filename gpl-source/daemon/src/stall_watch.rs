//! 0.6.17: stall watchdog on every CarPlay iAP2 RFCOMM link (replaces the 0.6.12
//! phone_dial.rs, which watched phone-dialled links only).
//!
//! In every working session the phone sends 0x4300 CarPlayAvailability within
//! about 1 s of 0x4E0D Available, and was already on the car Wi-Fi when its
//! Bluetooth link came up. In the failures it reported Available, joined the
//! car Wi-Fi, and then sent nothing. 0.6.15 reports showed the same on
//! car-dialled links, which 0.6.12 never watched.
//!
//! Per link, until a session starts:
//!  - A phone-dialled link opened while the HMI gate is closed is closed, and
//!    the car dials the phone once the gate opens (0.6.12 rule, no attempt used).
//!  - Stalled = Available, no 0x4300, and either the phone joined the car Wi-Fi
//!    `JOINED_QUIET_MS` ago or Available is `SILENT_MS` old; or no 0x4E0D at
//!    all `NO_STATUS_MS` after the link opened.
//!  - Recovery 1 (Wi-Fi, Apple's documented route): look for the phone's
//!    CarPlay Control service on the car Wi-Fi and connect it, with the
//!    car-made 0x4301 (`Recovery::arm_stall_probe`). Skipped when no 0x4E0D.
//!  - Recovery 2 (Bluetooth): `WIFI_GRACE_MS` later, still nothing: close the
//!    link and the car dials the phone. A phone pairing for the first time
//!    keeps its link at least `NEW_PHONE_HOLD_MS`, so an iOS prompt on screen
//!    is not cut off.
//!  - At most `MAX_ATTEMPTS` per phone per drive, spaced by `ATTEMPT_GAP_MS`;
//!    a session start resets the count. No action while the phone reports
//!    Unavailable or declined, while the car is busy with another recovery or
//!    session, or for a phone that is not eligible (unknown phone outside a new
//!    bond or the pairing window, denied phone, wireless off).

/// A connect within this long of our own dial request for that phone is car-dialled.
pub(crate) const RECENT_REQUEST_MS: u64 = 30_000;
/// The phone is on the car Wi-Fi and Available; 0x4300 is overdue after this.
pub(crate) const JOINED_QUIET_MS: u64 = 2_000;
/// Available but not (seen) on the car Wi-Fi.
pub(crate) const SILENT_MS: u64 = 8_000;
/// Link up, identification done or not, but never any 0x4E0D.
pub(crate) const NO_STATUS_MS: u64 = 20_000;
/// The Wi-Fi CarPlay Control attempt gets this long before the BT link is cycled.
pub(crate) const WIFI_GRACE_MS: u64 = 10_000;
/// A phone pairing for the first time keeps its link at least this long.
pub(crate) const NEW_PHONE_HOLD_MS: u64 = 45_000;
pub(crate) const MAX_ATTEMPTS: u8 = 3;
/// Earliest start of attempt N after attempt N-1 ended (first: 2 s after trigger
/// conditions, which `JOINED_QUIET_MS` already covers).
pub(crate) const ATTEMPT_GAP_MS: [u64; 3] = [0, 10_000, 30_000];
/// A redial not dispatched by then (gates never opened, car kept busy) is dropped.
pub(crate) const REDIAL_EXPIRE_MS: u64 = 120_000;
const MAX_PEERS: usize = 16;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Status {
    /// No 0x4E0D yet.
    Unknown,
    Available,
    /// 0x4E0D Unavailable or 0x4300 available=false.
    Unavailable,
}

/// What the loop knows this turn.
#[derive(Debug, Clone, Copy)]
pub(crate) struct View {
    pub generation: Option<u32>,
    pub hmi_waiting: bool,
    pub status: Status,
    /// A session started or is starting (START queued, receiver, tunnel).
    pub started: bool,
    /// Lost-link, manual or other recovery owns the car right now.
    pub busy: bool,
    /// `uap0` station count, if sampled.
    pub stations: Option<usize>,
    /// 0.7.9: the phone's CarPlay offer is held by the Wi-Fi settle wait
    /// (wifi_settle.rs); the phone is waiting on the car, not stalled.
    pub settle_hold: bool,
    /// 0.7.17: the phone sent 0x4300 (available) on this link. The car owns the
    /// start from here (Wi-Fi settle, SI busy retries, then the recovery media
    /// watchdog), so this watchdog stays out. US MU1476 0.7.15 boot 7: it read
    /// "no 0x4300" right after a START answered SI busy and closed a good link
    /// (4 s lost to the redial).
    pub offered: bool,
}

#[derive(Debug, PartialEq, Eq)]
pub(crate) enum Action {
    None,
    /// Recovery 1: CarPlay Control on the car Wi-Fi with the car-made 0x4301.
    WifiProbe { generation: u32, peer: [u8; 6], attempt: u8 },
    /// Recovery 2, or the HMI-not-ready rule: close; the car dials `peer`.
    Close { generation: u32, peer: [u8; 6], why: &'static str },
}

struct Watched {
    generation: u32,
    peer: [u8; 6],
    phone_dialled: bool,
    new_phone: bool,
    opened: u64,
    stations_at_open: Option<usize>,
    joined_at: Option<u64>,
    available_since: Option<u64>,
    probed_at: Option<u64>,
    wifi_skipped: bool,
    closing: bool,
    gave_up_logged: bool,
    offer_logged: bool,
    /// 0.8.0-rc2: the join line is printed once per watch (counted for the
    /// test). The offer and settle-hold branches clear `joined_at` on every
    /// pass, so before this the line repeated each loop (CN MU0815 0.7.20:
    /// 1,435 of the last 1,500 runtime lines, ~28 a second).
    join_lines: u32,
}

#[derive(Clone, Copy)]
struct Budget {
    peer: [u8; 6],
    used: u8,
    next_allowed: u64,
}

#[derive(Default)]
pub(crate) struct StallWatch {
    last_request: Option<([u8; 6], u64)>,
    watched: Option<Watched>,
    redial: Option<([u8; 6], u64)>,
    budgets: Vec<Budget>,
}

fn key(peer: [u8; 6]) -> String {
    crate::receiver_control::PeerIdentity::from_sdk_address(peer).key
}

impl StallWatch {
    /// The car asked the graft to dial `peer`.
    pub fn requested(&mut self, peer: [u8; 6], now: u64) {
        self.last_request = Some((peer, now));
    }

    /// A new RFCOMM generation is up. `eligible`: wireless on, not denied, and a
    /// known CarPlay phone or one tagged pair (new bond / pairing window).
    /// Returns true when the phone dialled it.
    pub fn connected(
        &mut self,
        generation: u32,
        peer: Option<[u8; 6]>,
        now: u64,
        eligible: bool,
        new_phone: bool,
        stations: Option<usize>,
    ) -> bool {
        self.watched = None;
        let Some(peer) = peer else { return false };
        let ours = matches!(self.last_request,
            Some((p, at)) if p == peer && now.saturating_sub(at) <= RECENT_REQUEST_MS);
        let who = if ours { "car" } else { "phone" };
        if !eligible {
            eprintln!(
                "[wireless-stall] gen={generation} {} dialled by the {who}: not a CarPlay phone here (unknown outside pairing, denied or wireless off); not watched",
                key(peer)
            );
            return !ours;
        }
        eprintln!(
            "[wireless-stall] watching gen={generation} {} dialled by the {who}{} stations={}",
            key(peer),
            if new_phone { " (new phone)" } else { "" },
            stations.map_or("?".into(), |n| n.to_string())
        );
        self.watched = Some(Watched {
            generation,
            peer,
            phone_dialled: !ours,
            new_phone,
            opened: now,
            stations_at_open: stations,
            // Already on the car Wi-Fi when the link opened (the working pattern).
            joined_at: stations.filter(|n| *n > 0).map(|_| now),
            available_since: None,
            probed_at: None,
            wifi_skipped: false,
            closing: false,
            gave_up_logged: false,
            offer_logged: false,
            join_lines: 0,
        });
        !ours
    }

    fn budget(&mut self, peer: [u8; 6]) -> &mut Budget {
        if let Some(i) = self.budgets.iter().position(|b| b.peer == peer) {
            return &mut self.budgets[i];
        }
        if self.budgets.len() >= MAX_PEERS {
            self.budgets.remove(0);
        }
        self.budgets.push(Budget { peer, used: 0, next_allowed: 0 });
        self.budgets.last_mut().unwrap()
    }

    fn close(&mut self, now: u64, why: &'static str, spend: bool) -> Action {
        let (generation, peer) = {
            let w = self.watched.as_mut().unwrap();
            w.closing = true;
            (w.generation, w.peer)
        };
        if spend {
            let budget = self.budget(peer);
            let gap = ATTEMPT_GAP_MS.get(budget.used as usize).copied().unwrap_or(0);
            budget.next_allowed = now.saturating_add(gap);
        }
        self.redial = Some((peer, now.saturating_add(REDIAL_EXPIRE_MS)));
        Action::Close { generation, peer, why }
    }

    /// Once per loop.
    pub fn step(&mut self, now: u64, view: View) -> Action {
        let Some(w) = self.watched.as_mut() else { return Action::None };
        if view.generation != Some(w.generation) {
            self.watched = None;
            return Action::None;
        }
        if view.started {
            let peer = w.peer;
            eprintln!("[wireless-stall] gen={} {}: session started; watch ended", w.generation, key(peer));
            self.watched = None;
            self.budgets.retain(|b| b.peer != peer);
            return Action::None;
        }
        if w.closing {
            return Action::None;
        }
        if view.hmi_waiting {
            if w.phone_dialled {
                eprintln!("[wireless-stall] gen={} {}: opened before the HMI was ready", w.generation, key(w.peer));
                return self.close(now, "opened before the HMI was ready", false);
            }
            return Action::None;
        }
        if let Some(n) = view.stations {
            if w.joined_at.is_none() && n > w.stations_at_open.unwrap_or(0) {
                w.joined_at = Some(now);
                if w.join_lines == 0 {
                    w.join_lines += 1;
                    eprintln!(
                        "[wireless-stall] gen={} {}: a station joined the car Wi-Fi {} ms after the link (stations={n})",
                        w.generation,
                        key(w.peer),
                        now.saturating_sub(w.opened)
                    );
                }
            }
        }
        match view.status {
            Status::Unavailable => {
                eprintln!(
                    "[wireless-stall] gen={} {}: phone reports CarPlay unavailable or declined; left alone",
                    w.generation,
                    key(w.peer)
                );
                self.watched = None;
                return Action::None;
            }
            Status::Available => {
                if w.available_since.is_none() {
                    w.available_since = Some(now);
                }
            }
            Status::Unknown => w.available_since = None,
        }
        if view.busy {
            return Action::None;
        }
        if view.offered {
            if !w.offer_logged {
                w.offer_logged = true;
                eprintln!(
                    "[wireless-stall] gen={} {}: 0x4300 received; the car owns the start, watch idle",
                    w.generation,
                    key(w.peer)
                );
            }
            w.available_since = None;
            w.joined_at = None;
            return Action::None;
        }
        if view.settle_hold {
            // 0.7.9: before, this read "Available, no 0x4300" 2 s after the
            // join and closed BT while the car itself held the offer (US
            // MU1476 0.7.7: 2 needless redials in 2 of 4 boots). The stall
            // clocks restart when the hold ends.
            if w.available_since.is_some() {
                w.available_since = None;
            }
            w.joined_at = None;
            return Action::None;
        }
        // Recovery 2 after an unanswered Wi-Fi attempt.
        if let Some(at) = w.probed_at {
            let hold = !w.new_phone || now.saturating_sub(w.opened) >= NEW_PHONE_HOLD_MS;
            if (w.wifi_skipped || now.saturating_sub(at) >= WIFI_GRACE_MS) && hold {
                eprintln!(
                    "[wireless-stall] gen={} {}: no session {} ms after the Wi-Fi attempt; closing BT, the car dials",
                    w.generation,
                    key(w.peer),
                    now.saturating_sub(at)
                );
                return self.close(now, "no session after the Wi-Fi CarPlay Control attempt", true);
            }
            return Action::None;
        }
        let (stalled, why) = match (view.status, w.available_since) {
            (Status::Available, Some(since)) => match w.joined_at {
                Some(joined) if now.saturating_sub(since.max(joined)) >= JOINED_QUIET_MS => {
                    (true, "on the car Wi-Fi and Available, no 0x4300")
                }
                _ if now.saturating_sub(since) >= SILENT_MS => (true, "Available, no 0x4300"),
                _ => (false, ""),
            },
            (Status::Unknown, _) if now.saturating_sub(w.opened) >= NO_STATUS_MS => {
                (true, "no 0x4E0D WirelessCarPlayUpdate")
            }
            _ => (false, ""),
        };
        if !stalled {
            return Action::None;
        }
        let (generation, peer, status) = (w.generation, w.peer, view.status);
        let budget = *self.budget(peer);
        if budget.used >= MAX_ATTEMPTS {
            let w = self.watched.as_mut().unwrap();
            if !w.gave_up_logged {
                w.gave_up_logged = true;
                eprintln!(
                    "[wireless-stall] gen={generation} {}: stalled ({why}) but {MAX_ATTEMPTS} attempts used this drive; left alone",
                    key(peer)
                );
            }
            return Action::None;
        }
        if now < budget.next_allowed {
            return Action::None;
        }
        let attempt = budget.used + 1;
        self.budget(peer).used = attempt;
        eprintln!("[wireless-stall] gen={generation} {}: stalled ({why}); attempt {attempt}/{MAX_ATTEMPTS}", key(peer));
        if status == Status::Available {
            self.watched.as_mut().unwrap().probed_at = Some(now);
            return Action::WifiProbe { generation, peer, attempt };
        }
        self.close(now, "no 0x4E0D WirelessCarPlayUpdate", true)
    }

    /// The Wi-Fi attempt could not be armed (link offered or deferred already):
    /// go straight to the Bluetooth step on the next turn.
    pub fn wifi_probe_skipped(&mut self, now: u64) {
        if let Some(w) = self.watched.as_mut() {
            w.probed_at = Some(now);
            w.wifi_skipped = true;
        }
    }

    /// The phone to dial now, once the gates are open and the bridge is free.
    pub fn due_redial(&mut self, now: u64, gates_waiting: bool, occupied: bool) -> Option<[u8; 6]> {
        let (peer, expires) = self.redial?;
        if now > expires {
            self.redial = None;
            return None;
        }
        if gates_waiting || occupied {
            return None;
        }
        self.redial = None;
        Some(peer)
    }

    /// 0.7.1: the car closed this phone's link after its session ended; dial
    /// it again once the gates are open and the bridge is free.
    pub fn schedule_redial(&mut self, peer: [u8; 6], now: u64) {
        self.redial = Some((peer, now.saturating_add(REDIAL_EXPIRE_MS)));
    }

    /// 0.8.0: a stall step is under way or its redial is pending.
    pub fn recovering(&self) -> bool {
        self.redial.is_some() || self.watched.as_ref().is_some_and(|w| w.probed_at.is_some() || w.closing)
    }

    /// 0.8.0: the car left Available. Stop watching and drop a pending redial
    /// (the car re-arms its dials with a fresh budget when Available again).
    pub fn car_paused(&mut self) {
        self.watched = None;
        self.redial = None;
    }

    /// 0.8.0: while the car is paused a watched link's clocks do not run: they
    /// start when the car is Available ("no 0x4300 2 s / 8 s after Available").
    pub fn hold_clocks(&mut self, now: u64, stations: Option<usize>) {
        if let Some(w) = self.watched.as_mut() {
            w.opened = now;
            w.stations_at_open = stations;
            w.joined_at = None;
            w.available_since = None;
            w.probed_at = None;
            w.wifi_skipped = false;
        }
    }

    /// 0.8.0: budgets reset when the car becomes Available.
    pub fn reset_budgets(&mut self) {
        self.budgets.clear();
    }

    /// A phone deleted from the PCM device list is never dialled.
    pub fn forget_peer(&mut self, peer: [u8; 6]) {
        if self.redial.is_some_and(|(p, _)| p == peer) {
            self.redial = None;
        }
        self.budgets.retain(|b| b.peer != peer);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    const A: [u8; 6] = [0x10, 1, 2, 3, 4, 5];
    const B: [u8; 6] = [0x20, 1, 2, 3, 4, 5];

    fn view(generation: Option<u32>, status: Status, stations: Option<usize>) -> View {
        View { generation, hmi_waiting: false, status, started: false, busy: false, stations, settle_hold: false, offered: false }
    }

    #[test]
    fn offered_link_waiting_on_si_busy_is_not_a_stall() {
        // US MU1476 0.7.15 boot 7: 0x4300 at 45.4 s, settle hold until 51.5 s,
        // START answered SI busy at 51.6 s; the watch read "no 0x4300" and
        // closed BT. With the 0x4300 seen it stays idle through the busy retries.
        let peer = [1, 2, 3, 4, 5, 6];
        let mut w = StallWatch::default();
        w.requested(peer, 20_000);
        w.connected(1, Some(peer), 42_000, true, false, Some(0));
        let mut v = view(Some(1), Status::Available, Some(0));
        v.offered = true;
        v.settle_hold = true;
        assert_eq!(w.step(45_426, v), Action::None);
        v.stations = Some(1);
        assert_eq!(w.step(46_540, v), Action::None);
        v.settle_hold = false;
        v.started = true;
        assert_eq!(w.step(51_541, v), Action::None, "START queued");
        v.started = false; // SI busy: back to AwaitPeer until the retry
        for t in (51_577..70_000).step_by(250) {
            assert_eq!(w.step(t, v), Action::None, "t={t}");
        }
        v.started = true;
        assert_eq!(w.step(70_100, v), Action::None, "session started");
        // Without 0x4300 the same link still counts as stalled.
        let mut w = StallWatch::default();
        w.requested(peer, 20_000);
        w.connected(1, Some(peer), 42_000, true, false, Some(1));
        let v = view(Some(1), Status::Available, Some(1));
        assert_eq!(w.step(43_000, v), Action::None);
        assert!(matches!(w.step(45_100, v), Action::WifiProbe { .. }));
    }

    #[test]
    fn join_line_printed_once_while_offered_or_held() {
        // CN MU0815 0.7.20: offered (0x4300) with a phone on the car Wi-Fi;
        // the join line repeated on every loop pass for 150 s.
        let peer = [1, 2, 3, 4, 5, 6];
        let mut w = StallWatch::default();
        w.requested(peer, 0);
        w.connected(9, Some(peer), 400, true, false, Some(0));
        let mut v = view(Some(9), Status::Available, Some(1));
        v.offered = true;
        for t in (1_000..60_000).step_by(35) {
            assert_eq!(w.step(t, v), Action::None);
        }
        v.offered = false;
        v.settle_hold = true;
        for t in (60_000..90_000).step_by(35) {
            assert_eq!(w.step(t, v), Action::None);
        }
        assert_eq!(w.watched.as_ref().unwrap().join_lines, 1);
    }

    #[test]
    fn settle_hold_is_not_a_stall() {
        // US MU1476 0.7.7 boot 2: link, Available + 0x4300 held, join, then
        // 2 s later the watch closed BT. Now nothing happens while held.
        let peer = [1, 2, 3, 4, 5, 6];
        let mut w = StallWatch::default();
        w.requested(peer, 0);
        w.connected(1, Some(peer), 400, true, false, Some(0));
        let mut v = view(Some(1), Status::Available, Some(0));
        v.settle_hold = true;
        assert_eq!(w.step(3_300, v), Action::None);
        v.stations = Some(1);
        for t in (4_800..20_000).step_by(500) {
            assert_eq!(w.step(t, v), Action::None, "t={t}");
        }
        // Hold over and the session starts: watch ends quietly.
        v.settle_hold = false;
        v.started = true;
        assert_eq!(w.step(20_500, v), Action::None);
        // Hold over but nothing starts: the clocks run from the end of the hold.
        let mut w = StallWatch::default();
        w.requested(peer, 0);
        w.connected(1, Some(peer), 400, true, false, Some(0));
        let mut v = view(Some(1), Status::Available, Some(1));
        v.settle_hold = true;
        assert_eq!(w.step(10_000, v), Action::None);
        v.settle_hold = false;
        assert_eq!(w.step(30_000, v), Action::None, "clocks restart at the end of the hold");
        assert!(matches!(w.step(32_100, v), Action::WifiProbe { .. }));
    }

    #[test]
    fn phone_dialled_before_hmi_ready_is_closed_and_redialled_after() {
        let mut d = StallWatch::default();
        assert!(d.connected(1, Some(A), 33_400, true, false, Some(0)));
        let mut v = view(Some(1), Status::Unknown, Some(0));
        v.hmi_waiting = true;
        assert_eq!(
            d.step(33_400, v),
            Action::Close { generation: 1, peer: A, why: "opened before the HMI was ready" }
        );
        assert_eq!(d.step(33_500, v), Action::None, "closed once");
        assert_eq!(d.due_redial(40_000, true, false), None, "HMI still starting");
        assert_eq!(d.due_redial(48_800, false, true), None, "link still closing");
        assert_eq!(d.due_redial(48_900, false, false), Some(A));
        assert_eq!(d.due_redial(49_000, false, false), None, "dialled once");
    }

    #[test]
    fn car_dialled_link_before_hmi_ready_is_left_open() {
        let mut d = StallWatch::default();
        d.requested(A, 80_000);
        assert!(!d.connected(1, Some(A), 81_000, true, false, Some(0)));
        let mut v = view(Some(1), Status::Unknown, Some(0));
        v.hmi_waiting = true;
        assert_eq!(d.step(81_000, v), Action::None);
    }

    /// US 0.6.11 failed log: Available at 36.74 s, phone on the car Wi-Fi at
    /// 42.47 s, never a 0x4300. Car-dialled here (the 0.6.15 reports).
    #[test]
    fn replay_failed_log_wifi_join_then_silence() {
        let mut d = StallWatch::default();
        d.requested(A, 48_000);
        assert!(!d.connected(2, Some(A), 48_900, true, false, Some(0)));
        assert_eq!(d.step(49_000, view(Some(2), Status::Unknown, Some(0))), Action::None);
        assert_eq!(d.step(52_240, view(Some(2), Status::Available, Some(0))), Action::None);
        assert_eq!(d.step(57_970, view(Some(2), Status::Available, Some(1))), Action::None, "joined just now");
        assert_eq!(d.step(59_900, view(Some(2), Status::Available, Some(1))), Action::None);
        assert_eq!(
            d.step(59_980, view(Some(2), Status::Available, Some(1))),
            Action::WifiProbe { generation: 2, peer: A, attempt: 1 },
            "2 s after the join, not 8 s after Available"
        );
        assert_eq!(d.step(65_000, view(Some(2), Status::Available, Some(1))), Action::None, "Wi-Fi grace");
        assert!(matches!(
            d.step(69_980, view(Some(2), Status::Available, Some(1))),
            Action::Close { generation: 2, peer: A, .. }
        ));
        assert_eq!(d.due_redial(70_500, false, false), Some(A));
    }

    /// Working sessions: on the car Wi-Fi before the link, 0x4300 within 1.02 s.
    #[test]
    fn replay_working_logs_are_never_touched() {
        for delay in [0u64, 0, 20, 1_020] {
            let mut d = StallWatch::default();
            d.requested(A, 10_000);
            d.connected(1, Some(A), 10_500, true, false, Some(1));
            assert_eq!(d.step(11_000, view(Some(1), Status::Available, Some(1))), Action::None);
            let mut v = view(Some(1), Status::Available, Some(1));
            assert_eq!(d.step(11_000 + delay.min(1_900), v), Action::None);
            v.started = true;
            assert_eq!(d.step(11_000 + delay, v), Action::None);
            assert_eq!(d.step(60_000, view(Some(1), Status::Available, Some(1))), Action::None);
        }
    }

    #[test]
    fn available_without_wifi_join_waits_eight_seconds() {
        let mut d = StallWatch::default();
        d.connected(1, Some(A), 100_000, true, false, Some(0));
        assert_eq!(d.step(101_000, view(Some(1), Status::Available, Some(0))), Action::None);
        assert_eq!(d.step(108_900, view(Some(1), Status::Available, Some(0))), Action::None);
        assert!(matches!(d.step(109_000, view(Some(1), Status::Available, None)), Action::WifiProbe { .. }));
    }

    #[test]
    fn no_status_closes_without_wifi_step() {
        let mut d = StallWatch::default();
        d.connected(1, Some(A), 0, true, false, Some(0));
        assert_eq!(d.step(19_000, view(Some(1), Status::Unknown, Some(0))), Action::None);
        assert_eq!(
            d.step(20_000, view(Some(1), Status::Unknown, Some(0))),
            Action::Close { generation: 1, peer: A, why: "no 0x4E0D WirelessCarPlayUpdate" }
        );
    }

    #[test]
    fn unavailable_declined_busy_and_ineligible_are_left_alone() {
        let mut d = StallWatch::default();
        d.connected(1, Some(A), 0, true, false, Some(1));
        assert_eq!(d.step(1_000, view(Some(1), Status::Unavailable, Some(1))), Action::None);
        assert_eq!(d.step(60_000, view(Some(1), Status::Available, Some(1))), Action::None, "no longer watched");

        d.connected(2, Some(A), 100_000, true, false, Some(1));
        let mut v = view(Some(2), Status::Available, Some(1));
        v.busy = true;
        assert_eq!(d.step(100_000, v), Action::None);
        assert_eq!(d.step(140_000, v), Action::None, "car busy");
        v.busy = false;
        assert!(matches!(d.step(140_100, v), Action::WifiProbe { .. }));

        // Unknown phone that dialled in outside a new bond or the window.
        assert!(d.connected(3, Some(B), 200_000, false, false, Some(1)));
        assert_eq!(d.step(260_000, view(Some(3), Status::Available, Some(1))), Action::None);
        assert_eq!(d.due_redial(260_000, false, false), None);
    }

    #[test]
    fn three_attempts_per_drive_spaced_and_reset_by_a_session() {
        let mut d = StallWatch::default();
        let mut now = 0;
        let mut closes = Vec::new();
        for generation in 1..=5u32 {
            d.requested(A, now);
            d.connected(generation, Some(A), now, true, false, Some(1));
            for _ in 0..200 {
                now += 500;
                match d.step(now, view(Some(generation), Status::Available, Some(1))) {
                    Action::Close { .. } => {
                        closes.push(now);
                        break;
                    }
                    _ => {}
                }
            }
            d.due_redial(now, false, false);
        }
        assert_eq!(closes.len(), 3, "gave up after three");
        assert!(closes[1] - closes[0] >= 10_000 + WIFI_GRACE_MS, "{closes:?}");
        assert!(closes[2] - closes[1] >= 30_000 + WIFI_GRACE_MS, "{closes:?}");

        // A session resets the budget.
        let g = 9;
        d.connected(g, Some(A), now, true, false, Some(1));
        let mut v = view(Some(g), Status::Available, Some(1));
        v.started = true;
        d.step(now + 100, v);
        d.connected(g + 1, Some(A), now + 1_000, true, false, Some(1));
        assert_eq!(d.step(now + 1_500, view(Some(g + 1), Status::Available, Some(1))), Action::None);
        assert!(matches!(
            d.step(now + 4_000, view(Some(g + 1), Status::Available, Some(1))),
            Action::WifiProbe { attempt: 1, .. }
        ));
    }

    #[test]
    fn new_phone_keeps_its_link_for_the_ios_prompt() {
        let mut d = StallWatch::default();
        d.requested(A, 0);
        d.connected(1, Some(A), 0, true, true, Some(1));
        assert_eq!(d.step(500, view(Some(1), Status::Available, Some(1))), Action::None);
        assert!(matches!(d.step(3_000, view(Some(1), Status::Available, Some(1))), Action::WifiProbe { .. }));
        assert_eq!(d.step(20_000, view(Some(1), Status::Available, Some(1))), Action::None, "prompt may be up");
        assert!(matches!(d.step(45_000, view(Some(1), Status::Available, Some(1))), Action::Close { .. }));
    }

    #[test]
    fn skipped_wifi_step_goes_to_bluetooth_and_deleted_phone_is_dropped() {
        let mut d = StallWatch::default();
        d.connected(1, Some(A), 0, true, false, Some(1));
        assert_eq!(d.step(500, view(Some(1), Status::Available, Some(1))), Action::None);
        assert!(matches!(d.step(3_000, view(Some(1), Status::Available, Some(1))), Action::WifiProbe { .. }));
        d.wifi_probe_skipped(3_000);
        assert!(matches!(d.step(3_500, view(Some(1), Status::Available, Some(1))), Action::Close { .. }));
        d.forget_peer(A);
        assert_eq!(d.due_redial(4_000, false, false), None, "deleted from the PCM list");
    }
}
