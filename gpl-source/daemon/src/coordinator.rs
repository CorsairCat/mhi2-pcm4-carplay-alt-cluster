//! 0.8.0: one owner for the car and phone state of wireless CarPlay.
//!
//! Each pass of the bridge loop collects inputs, steps these machines (pure
//! functions of the inputs) and then asks the action gate before any site dials
//! a phone, starts or resets the receiver, connects over Wi-Fi or closes a link.
//! The modules that keep the timing (bt_reconnect, recovery, stall_watch,
//! handover) stay as they are; they never read each other's state for these
//! decisions, the gate does.
//!
//! Car (the car side only; it says nothing about a phone):
//!   Wireless Paused --HMI ready, hotspot up--> Available
//!   Wireless Paused --wired--> In-Use (wired)
//!   Available --hotspot down or standby--> Wireless Paused
//!   Available --wired--> In-Use (wired)
//!   Available --SI START sent--> In-Use (wireless)
//!   In-Use (wireless) --hotspot down or standby--> Wireless Paused (session left alone)
//!   In-Use (wireless) --session over, cable in--> In-Use (wired)
//!   In-Use (either) --session over--> exit check: Available or Wireless Paused
//!   In-Use (wired) ignores the hotspot input (recorded, used at the exit check).
//! Nothing enters Available by default: every move into it needs HMI start-up
//! done and the hotspot up (Apple IE installed: the Wi-Fi monitor's ready flag).
//!
//! The hotspot input is pushed, not polled: the patched uaputl writes
//! "started"/"stopped" to /ramdisk/var/run/pcm4-wireless/hotspot on every
//! successful bss_start/bss_stop and the Wi-Fi monitor thread clears its ready
//! flag on a new write (wifi_ie.rs). The driver is asked about the hotspot only
//! while paused, to confirm it is back (the boot path).
//!
//! 0.8.0-rc2, phone side:
//!   any --popup declined, SI refused (policy off)--> Rejected(reason)
//!   Rejected --PCM tap on that phone, delete and re-pair, PCM restart--> (normal)
//!   Starting/Offered --stock popup or disclaimer open--> Awaiting user
//!   Awaiting user --Accept--> Starting/Waiting for video
//!   Awaiting user --Decline--> Rejected (popup)
//!   Awaiting user --no answer in 300 s (the HMI lets go)--> normal flow
//! A phone that reports CarPlay unavailable (0x4E0D Unavailable, 0x4300 not
//! available) is not rejected: it stays BT linked with the link open and starts
//! when it offers CarPlay; only the stall watchdog leaves it alone this drive
//! (as 0.7.23).
//! The gate refuses dial, SI START, start retry, Wi-Fi connect and close for
//! redial for a rejected phone. In Awaiting user nothing times out, redials or
//! resets (the loop holds the stall and connect clocks).

/// Why wireless is paused.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum PauseReason {
    /// Daemon start: HMI start-up not finished yet.
    Boot,
    /// The car's hotspot is down (ignition off) or its Apple IE is not back yet.
    Hotspot,
    /// The PCM is in power standby.
    Standby,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Mode {
    Wired,
    Wireless,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Car {
    Paused(PauseReason),
    Available,
    InUse(Mode),
}

impl Car {
    pub(crate) fn name(self) -> &'static str {
        match self {
            Car::Paused(PauseReason::Boot) => "Wireless Paused (boot)",
            Car::Paused(PauseReason::Hotspot) => "Wireless Paused (hotspot down)",
            Car::Paused(PauseReason::Standby) => "Wireless Paused (standby)",
            Car::Available => "Available",
            Car::InUse(Mode::Wired) => "In-Use (wired)",
            Car::InUse(Mode::Wireless) => "In-Use (wireless)",
        }
    }
}

/// What the loop knows this pass.
#[derive(Debug, Clone, Copy, Default)]
pub(crate) struct CarInputs {
    /// HMI start-up finished (or the user tapped, which proves it).
    pub hmi_ready: bool,
    /// Hotspot started and the Apple IE installed (Wi-Fi monitor ready flag).
    pub hotspot_up: bool,
    /// PCM power standby.
    pub standby: bool,
    /// A wired CarPlay session owns SI.
    pub wired: bool,
    /// A wireless session is starting or running: SI START queued or in
    /// flight, receiver media active, RFCOMM or synthetic session stage active,
    /// or the Wi-Fi iAP2 tunnel up.
    pub wireless_session: bool,
}

impl CarInputs {
    fn hold_reason(&self) -> Option<PauseReason> {
        if self.standby {
            Some(PauseReason::Standby)
        } else if !self.hotspot_up {
            Some(PauseReason::Hotspot)
        } else if !self.hmi_ready {
            Some(PauseReason::Boot)
        } else {
            None
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) struct Transition {
    pub from: Car,
    pub to: Car,
}

impl Transition {
    /// Wireless was usable (Available or In-Use wireless) and now is paused.
    pub(crate) fn paused(&self) -> bool {
        matches!(self.to, Car::Paused(_)) && !matches!(self.from, Car::Paused(_))
    }

    /// The car became Available from Paused or In-Use.
    #[cfg(test)]
    pub(crate) fn became_available(&self) -> bool {
        self.to == Car::Available
    }

    /// Available after a pause (not after a session): the boot-path edge.
    pub(crate) fn resumed(&self) -> bool {
        self.to == Car::Available && matches!(self.from, Car::Paused(_))
    }
}

pub(crate) struct CarMachine {
    state: Car,
    since: u64,
}

impl CarMachine {
    pub(crate) fn new(now: u64) -> Self {
        Self { state: Car::Paused(PauseReason::Boot), since: now }
    }

    pub(crate) fn state(&self) -> Car {
        self.state
    }

    /// The next state from the current one and the inputs (pure).
    pub(crate) fn next(state: Car, i: CarInputs) -> Car {
        let exit_check = |i: CarInputs| match i.hold_reason() {
            Some(reason) => Car::Paused(reason),
            None => Car::Available,
        };
        match state {
            Car::Paused(_) => {
                if i.wired {
                    Car::InUse(Mode::Wired)
                } else {
                    match i.hold_reason() {
                        Some(reason) => Car::Paused(reason),
                        // A session that was left alone through the pause is still
                        // running: the car is in use, not available.
                        None if i.wireless_session => Car::InUse(Mode::Wireless),
                        None => Car::Available,
                    }
                }
            }
            Car::Available => {
                if i.wired {
                    Car::InUse(Mode::Wired)
                } else if let Some(reason) = i.hold_reason() {
                    Car::Paused(reason)
                } else if i.wireless_session {
                    Car::InUse(Mode::Wireless)
                } else {
                    Car::Available
                }
            }
            Car::InUse(Mode::Wireless) => {
                if matches!(i.hold_reason(), Some(PauseReason::Hotspot | PauseReason::Standby)) {
                    // Directly to Paused: never through Available, so nothing
                    // dials or restarts while the hotspot is down.
                    Car::Paused(i.hold_reason().unwrap())
                } else if i.wireless_session {
                    Car::InUse(Mode::Wireless)
                } else if i.wired {
                    Car::InUse(Mode::Wired)
                } else {
                    exit_check(i)
                }
            }
            Car::InUse(Mode::Wired) => {
                if i.wired {
                    Car::InUse(Mode::Wired)
                } else if i.wireless_session && i.hold_reason().is_none() {
                    Car::InUse(Mode::Wireless)
                } else {
                    exit_check(i)
                }
            }
        }
    }

    /// One pass. Logs and returns the transition, if any.
    pub(crate) fn step(&mut self, i: CarInputs, now: u64) -> Option<Transition> {
        let to = Self::next(self.state, i);
        if to == self.state {
            return None;
        }
        let from = self.state;
        eprintln!(
            "[car] {} -> {} after {} ms (hmi_ready={} hotspot_up={} standby={} wired={} session={}) elapsed_ms={now}",
            from.name(),
            to.name(),
            now.saturating_sub(self.since),
            i.hmi_ready as u8,
            i.hotspot_up as u8,
            i.standby as u8,
            i.wired as u8,
            i.wireless_session as u8,
        );
        self.state = to;
        self.since = now;
        Some(Transition { from, to })
    }

    /// The hotspot (or standby) holds wireless: the old `waiting_for_bss`.
    pub(crate) fn hotspot_held(&self) -> bool {
        matches!(self.state, Car::Paused(PauseReason::Hotspot | PauseReason::Standby))
    }

    pub(crate) fn is_available(&self) -> bool {
        self.state == Car::Available
    }
}

/// Every action that reaches a phone or the receiver.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Act {
    /// Ask the Bluetooth stack to open an iAP2 link to a phone.
    Dial,
    /// A new SI START: an accepted or resumed offer, a wired-release or
    /// manual re-admission, a synthetic start after a Wi-Fi search.
    Start,
    /// A step inside the current attempt: SI busy retry, the 25 s connect
    /// retry, the receiver reset before the last try.
    Retry,
    /// Look for the phone's CarPlay Control service on the car Wi-Fi, or
    /// connect to it.
    WifiConnect,
    /// Close a Bluetooth link so the car can dial it again.
    CloseForRedial,
}

impl Act {
    fn name(self) -> &'static str {
        match self {
            Act::Dial => "dial",
            Act::Start => "SI START",
            Act::Retry => "start retry",
            Act::WifiConnect => "Wi-Fi connect",
            Act::CloseForRedial => "close for redial",
        }
    }
}

/// The single action gate. Housekeeping (closing a dead link, the steady
/// Bluetooth close of a streaming session, cancels) is not gated.
pub(crate) struct Gate {
    denied_logged: Option<(Car, Act)>,
    phone_denied_logged: Option<Act>,
}

impl Default for Gate {
    fn default() -> Self {
        Self { denied_logged: None, phone_denied_logged: None }
    }
}

impl Gate {
    /// Pure rule.
    pub(crate) fn permits(car: Car, act: Act) -> bool {
        match car {
            Car::Available => true,
            // The one attempt keeps its own steps; nothing new starts.
            Car::InUse(Mode::Wireless) => matches!(act, Act::Retry | Act::WifiConnect),
            Car::InUse(Mode::Wired) => false,
            // Boot: HMI not ready yet. Nothing dials or starts.
            Car::Paused(_) => false,
        }
    }

    /// 0.8.0-rc2: the phone rule. A rejected phone gets nothing: no dial,
    /// START, retry, Wi-Fi connect or close for redial.
    pub(crate) fn permits_phone(rejected: Option<RejectReason>, _act: Act) -> bool {
        rejected.is_none()
    }

    /// The car rule and the phone rule together; logs the first denial.
    pub(crate) fn allow_phone(&mut self, car: Car, rejected: Option<RejectReason>, act: Act) -> bool {
        if !self.allow(car, act) {
            return false;
        }
        if Self::permits_phone(rejected, act) {
            return true;
        }
        if self.phone_denied_logged != Some(act) {
            self.phone_denied_logged = Some(act);
            eprintln!(
                "[gate] {} held: phone rejected ({})",
                act.name(),
                rejected.map(RejectReason::name).unwrap_or("")
            );
        }
        false
    }

    /// Ask, and log the first denial of each kind in each car state.
    pub(crate) fn allow(&mut self, car: Car, act: Act) -> bool {
        if Self::permits(car, act) {
            return true;
        }
        if self.denied_logged != Some((car, act)) {
            self.denied_logged = Some((car, act));
            eprintln!("[gate] {} held: car is {}", act.name(), car.name());
        }
        false
    }
}

/// One phone's place in its lifecycle, for the log and for the Held,
/// Absent, Awaiting user and Rejected rules.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Phone {
    Absent,
    BtLinked,
    Offered,
    Starting,
    WaitingForVideo,
    Streaming,
    /// Streaming on Wi-Fi with the Bluetooth link closed, 15 s unbroken
    /// (0.8.6: the link closes at 3 s; the budgets still reset at 15 s).
    Steady,
    Recovering(Recover),
    Watching,
    /// The car left Available: identity kept, no timers.
    Held,
    /// 0.8.0-rc2: the stock popup or disclaimer for this phone is open.
    AwaitingUser,
    /// 0.8.0-rc2: rejected; the gate refuses every action for this phone.
    Rejected(RejectReason),
}

/// Why a phone is rejected.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum RejectReason {
    /// Declined on the PCM popup, or disconnected by hand, this drive (SI 9).
    PopupThisDrive,
    /// Declined on the PCM popup with "remember" (SI 10).
    PopupSaved,
    /// Wireless CarPlay or automatic connection is off (SI 7).
    PolicyOff,
}

impl RejectReason {
    pub(crate) fn name(self) -> &'static str {
        match self {
            RejectReason::PopupThisDrive => "declined on the PCM this drive",
            RejectReason::PopupSaved => "declined on the PCM, saved",
            RejectReason::PolicyOff => "wireless or automatic connection off",
        }
    }
}

/// 0.8.0-rc2: the rejected phones, by Bluetooth address. Lives for the
/// daemon's life (one PCM run, like SI's own this-drive refusals).
#[derive(Default)]
pub(crate) struct Rejects {
    list: Vec<([u8; 6], RejectReason)>,
}

impl Rejects {
    const MAX: usize = 32;

    /// Reject `addr`; true when it was not rejected for this reason before.
    pub(crate) fn reject(&mut self, addr: [u8; 6], reason: RejectReason, key: &str) -> bool {
        if let Some(entry) = self.list.iter_mut().find(|(a, _)| *a == addr) {
            if entry.1 == reason {
                return false;
            }
            entry.1 = reason;
        } else {
            if self.list.len() >= Self::MAX {
                self.list.remove(0);
            }
            self.list.push((addr, reason));
        }
        eprintln!(
            "[phone] {key} rejected ({}): no dial, START or redial until a PCM tap on it, delete and re-pair, or the next drive",
            reason.name()
        );
        true
    }

    pub(crate) fn reason(&self, addr: [u8; 6]) -> Option<RejectReason> {
        self.list.iter().find(|(a, _)| *a == addr).map(|(_, r)| *r)
    }

    pub(crate) fn contains(&self, addr: [u8; 6]) -> bool {
        self.reason(addr).is_some()
    }

    /// Lift the reject; `why` names the exit rule.
    pub(crate) fn clear(&mut self, addr: [u8; 6], key: &str, why: &str) -> bool {
        let before = self.list.len();
        self.list.retain(|(a, _)| *a != addr);
        if self.list.len() == before {
            return false;
        }
        eprintln!("[phone] {key} no longer rejected ({why})");
        true
    }

    /// Lift every PolicyOff reject once the policy allows automatic
    /// connection again (the settings page changed it).
    pub(crate) fn clear_policy_off(&mut self) -> bool {
        let before = self.list.len();
        self.list.retain(|(_, r)| *r != RejectReason::PolicyOff);
        if self.list.len() == before {
            return false;
        }
        eprintln!("[phone] wireless and automatic connection on again; policy rejects lifted");
        true
    }

    pub(crate) fn addresses(&self) -> Vec<[u8; 6]> {
        self.list.iter().map(|(a, _)| *a).collect()
    }

    pub(crate) fn has_policy_off(&self) -> bool {
        self.list.iter().any(|(_, r)| *r == RejectReason::PolicyOff)
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Recover {
    Boot,
    LostLink,
    EndedBtUp,
    Stall,
    WiredRelease,
    Tap,
    Search,
}

impl Phone {
    pub(crate) fn name(self) -> &'static str {
        match self {
            Phone::Absent => "Absent",
            Phone::BtLinked => "BT linked",
            Phone::Offered => "Offered",
            Phone::Starting => "Starting",
            Phone::WaitingForVideo => "Waiting for video",
            Phone::Streaming => "Streaming",
            Phone::Steady => "Steady",
            Phone::Recovering(Recover::Boot) => "Recovering (boot)",
            Phone::Recovering(Recover::LostLink) => "Recovering (lost link)",
            Phone::Recovering(Recover::EndedBtUp) => "Recovering (ended, BT up)",
            Phone::Recovering(Recover::Stall) => "Recovering (stall)",
            Phone::Recovering(Recover::WiredRelease) => "Recovering (wired release)",
            Phone::Recovering(Recover::Tap) => "Recovering (tap)",
            Phone::Recovering(Recover::Search) => "Recovering (Wi-Fi search)",
            Phone::Watching => "Watching",
            Phone::Held => "Held",
            Phone::AwaitingUser => "Awaiting user",
            Phone::Rejected(RejectReason::PopupThisDrive) => "Rejected (declined this drive)",
            Phone::Rejected(RejectReason::PopupSaved) => "Rejected (declined, saved)",
            Phone::Rejected(RejectReason::PolicyOff) => "Rejected (policy off)",
        }
    }
}

/// 0.8.0-rc2: the HMI's "popup open" marker (Pcm4acWirelessFix writes it
/// when the stock popup or disclaimer is left on screen for a wireless phone
/// and deletes it when the popup is answered or after 300 s).
pub(crate) const POPUP_MARKER: &str = "/tmp/pcm4-wireless-popup";
/// The HMI lets go of an unanswered popup after this; an older marker is stale.
pub(crate) const POPUP_HOLD_MS: u64 = 300_000;

pub(crate) struct PopupMarker {
    path: std::path::PathBuf,
    next_check: u64,
    /// Some(address digits, "" when the HMI gave none) while the marker is open.
    open: Option<String>,
    opened_at: u64,
    mtime: Option<std::time::SystemTime>,
    /// The marker (by modification time) that outlived the hold; ignored
    /// until it is deleted or written again.
    stale: Option<Option<std::time::SystemTime>>,
}

impl PopupMarker {
    pub(crate) fn new(path: impl Into<std::path::PathBuf>) -> Self {
        Self { path: path.into(), next_check: 0, open: None, opened_at: 0, mtime: None, stale: None }
    }

    /// "bt:aa:bb..", "AA-BB.." -> "AABBCCDDEEFF"; None unless 12 hex digits.
    pub(crate) fn digits(value: &str) -> Option<String> {
        let v = value.trim();
        let v = v.strip_prefix("bt:").or_else(|| v.strip_prefix("BT:")).unwrap_or(v);
        let mut out = String::with_capacity(12);
        for c in v.chars() {
            if c.is_ascii_hexdigit() {
                out.push(c.to_ascii_uppercase());
            } else if c != ':' && c != '-' {
                return None;
            }
        }
        (out.len() == 12).then_some(out)
    }

    /// Re-read the marker at most every 250 ms. Logs open and close.
    pub(crate) fn poll(&mut self, now: u64) {
        if now < self.next_check {
            return;
        }
        self.next_check = now.saturating_add(250);
        let text = std::fs::read_to_string(&self.path).ok();
        self.mtime = text
            .as_ref()
            .and_then(|_| std::fs::metadata(&self.path).and_then(|m| m.modified()).ok());
        if text.is_none() {
            self.stale = None;
        }
        let fresh = text.is_some()
            && self.stale != Some(self.mtime)
            && self
                .mtime
                .and_then(|t| std::time::SystemTime::now().duration_since(t).ok())
                .is_none_or(|age| age.as_millis() < POPUP_HOLD_MS as u128);
        let next = text.filter(|_| fresh).map(|t| {
            t.lines()
                .find_map(|l| l.trim().strip_prefix("address="))
                .and_then(Self::digits)
                .unwrap_or_default()
        });
        self.apply(next, now);
    }

    fn apply(&mut self, next: Option<String>, now: u64) {
        if next == self.open {
            if self.open.is_some() && now.saturating_sub(self.opened_at) > POPUP_HOLD_MS {
                // The HMI let go but its delete did not happen: stop waiting.
                eprintln!("[phone] popup marker older than {} s; ignored", POPUP_HOLD_MS / 1000);
                self.open = None;
                self.stale = Some(self.mtime);
            }
            return;
        }
        match &next {
            Some(a) => eprintln!("[phone] PCM popup or disclaimer open for {}", if a.is_empty() { "the connecting phone" } else { a }),
            None => eprintln!("[phone] PCM popup or disclaimer closed"),
        }
        self.open = next;
        self.opened_at = now;
    }

    /// True while the popup is open for this phone (or for the connecting
    /// phone, when the HMI gave no address). Either byte order matches.
    pub(crate) fn open_for(&self, addr: Option<[u8; 6]>) -> bool {
        let Some(open) = self.open.as_deref() else {
            return false;
        };
        if open.is_empty() {
            return addr.is_some();
        }
        let Some(a) = addr else {
            return false;
        };
        let fwd: String = a.iter().map(|b| format!("{b:02X}")).collect();
        let rev: String = a.iter().rev().map(|b| format!("{b:02X}")).collect();
        open == fwd || open == rev
    }

    #[cfg(test)]
    pub(crate) fn is_open(&self) -> bool {
        self.open.is_some()
    }
}

/// What the loop knows about the phone of interest this pass.
#[derive(Debug, Clone, Copy, Default)]
pub(crate) struct PhoneView {
    /// A phone identity is known (RFCOMM peer, synthetic peer or a remembered one).
    pub known: bool,
    pub bt_linked: bool,
    /// 0.8.0-rc2: why this phone is rejected, if it is.
    pub rejected: Option<RejectReason>,
    /// 0.8.0-rc2: the HMI's popup marker names this phone.
    pub awaiting_user: bool,
    pub offered: bool,
    pub starting: bool,
    pub waiting_for_video: bool,
    pub streaming: bool,
    pub steady: bool,
    pub recovering: Option<Recover>,
    pub watching: bool,
}

impl PhoneView {
    /// Pure classification. Car state wins: wired means Absent, a pause Held.
    pub(crate) fn classify(&self, car: Car) -> Phone {
        if !self.known {
            return Phone::Absent;
        }
        if car == Car::InUse(Mode::Wired) {
            return Phone::Absent;
        }
        if let Some(reason) = self.rejected {
            return Phone::Rejected(reason);
        }
        if self.awaiting_user {
            return Phone::AwaitingUser;
        }
        if self.steady {
            return Phone::Steady;
        }
        if self.streaming {
            return Phone::Streaming;
        }
        if self.waiting_for_video {
            return Phone::WaitingForVideo;
        }
        if self.starting {
            return Phone::Starting;
        }
        if matches!(car, Car::Paused(_)) {
            return Phone::Held;
        }
        if self.offered {
            return Phone::Offered;
        }
        if let Some(reason) = self.recovering {
            return Phone::Recovering(reason);
        }
        if self.bt_linked {
            return Phone::BtLinked;
        }
        if self.watching {
            return Phone::Watching;
        }
        Phone::Absent
    }
}

#[derive(Default)]
pub(crate) struct PhoneTracker {
    state: Option<Phone>,
    since: u64,
}

impl PhoneTracker {
    /// One pass; logs a change. Returns true when the phone just became Steady
    /// (the budgets reset).
    pub(crate) fn step(&mut self, view: PhoneView, car: Car, now: u64) -> bool {
        let next = view.classify(car);
        let prev = self.state.unwrap_or(Phone::Absent);
        if self.state == Some(next) {
            return false;
        }
        eprintln!(
            "[phone] {} -> {} after {} ms elapsed_ms={now}",
            prev.name(),
            next.name(),
            now.saturating_sub(self.since)
        );
        self.state = Some(next);
        self.since = now;
        next == Phone::Steady
    }

    #[cfg(test)]
    pub(crate) fn state(&self) -> Phone {
        self.state.unwrap_or(Phone::Absent)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn i(hmi: bool, hotspot: bool, wired: bool, session: bool) -> CarInputs {
        CarInputs { hmi_ready: hmi, hotspot_up: hotspot, standby: false, wired, wireless_session: session }
    }

    #[test]
    fn boot_waits_for_hmi_and_hotspot() {
        let mut car = CarMachine::new(0);
        assert_eq!(car.state(), Car::Paused(PauseReason::Boot));
        assert!(car.step(i(false, true, false, false), 1).is_none());
        car.step(i(false, false, false, false), 2);
        assert_eq!(car.state(), Car::Paused(PauseReason::Hotspot));
        car.step(i(true, false, false, false), 3);
        assert_eq!(car.state(), Car::Paused(PauseReason::Hotspot));
        let t = car.step(i(true, true, false, false), 4).unwrap();
        assert!(t.resumed() && t.became_available());
        assert!(car.is_available());
    }

    #[test]
    fn wireless_session_goes_straight_to_paused_on_hotspot_stop() {
        let mut car = CarMachine::new(0);
        car.step(i(true, true, false, false), 1);
        car.step(i(true, true, false, true), 2);
        assert_eq!(car.state(), Car::InUse(Mode::Wireless));
        // Ignition off during the start: hotspot down while the session is in flight.
        let t = car.step(i(true, false, false, true), 3).unwrap();
        assert_eq!(t.to, Car::Paused(PauseReason::Hotspot));
        assert!(t.paused());
        // Session ends while paused: stays paused, never Available.
        assert!(car.step(i(true, false, false, false), 4).is_none());
        assert!(!Gate::permits(car.state(), Act::Dial));
        assert!(!Gate::permits(car.state(), Act::Retry));
    }

    #[test]
    fn wired_owns_the_car_and_ignores_the_hotspot_until_unplug() {
        let mut car = CarMachine::new(0);
        car.step(i(true, true, false, false), 1);
        car.step(i(true, true, true, false), 2);
        assert_eq!(car.state(), Car::InUse(Mode::Wired));
        // Ignition off while wired: stays wired, the input is recorded.
        assert!(car.step(i(true, false, true, false), 3).is_none());
        // Unplug with the hotspot down: exit check pauses.
        car.step(i(true, false, false, false), 4);
        assert_eq!(car.state(), Car::Paused(PauseReason::Hotspot));
        // Hotspot back: Available.
        car.step(i(true, true, false, false), 5);
        assert!(car.is_available());
        // Wired from Paused too.
        car.step(i(true, false, false, false), 6);
        car.step(i(true, false, true, false), 7);
        assert_eq!(car.state(), Car::InUse(Mode::Wired));
    }

    #[test]
    fn cable_during_wireless_stays_wireless_then_hands_to_wired() {
        let mut car = CarMachine::new(0);
        car.step(i(true, true, false, false), 1);
        car.step(i(true, true, false, true), 2);
        // Cable in during wireless (iPod hold): wireless session still owns SI.
        assert!(car.step(i(true, true, false, true), 3).is_none());
        // Session ends with the cable in and stock starts wired.
        car.step(i(true, true, true, false), 4);
        assert_eq!(car.state(), Car::InUse(Mode::Wired));
    }

    #[test]
    fn session_end_exit_check() {
        let mut car = CarMachine::new(0);
        car.step(i(true, true, false, false), 1);
        car.step(i(true, true, false, true), 2);
        let t = car.step(i(true, true, false, false), 3).unwrap();
        assert!(t.became_available() && !t.resumed());
    }

    #[test]
    fn standby_pauses_from_everywhere_but_wired() {
        let mut car = CarMachine::new(0);
        car.step(i(true, true, false, false), 1);
        let mut s = i(true, true, false, false);
        s.standby = true;
        car.step(s, 2);
        assert_eq!(car.state(), Car::Paused(PauseReason::Standby));
        assert!(car.hotspot_held());
    }

    #[test]
    fn gate_rules() {
        for act in [Act::Dial, Act::Start, Act::Retry, Act::WifiConnect, Act::CloseForRedial] {
            assert!(Gate::permits(Car::Available, act));
            assert!(!Gate::permits(Car::Paused(PauseReason::Hotspot), act));
            assert!(!Gate::permits(Car::Paused(PauseReason::Boot), act));
            assert!(!Gate::permits(Car::InUse(Mode::Wired), act));
        }
        assert!(Gate::permits(Car::InUse(Mode::Wireless), Act::Retry));
        assert!(!Gate::permits(Car::InUse(Mode::Wireless), Act::Dial));
        assert!(!Gate::permits(Car::InUse(Mode::Wireless), Act::Start));
    }

    #[test]
    fn phone_held_absent_rejected() {
        let v = PhoneView { known: true, bt_linked: true, ..Default::default() };
        assert_eq!(v.classify(Car::Available), Phone::BtLinked);
        assert_eq!(v.classify(Car::Paused(PauseReason::Hotspot)), Phone::Held);
        assert_eq!(v.classify(Car::InUse(Mode::Wired)), Phone::Absent);
        let d = PhoneView { rejected: Some(RejectReason::PopupThisDrive), ..v };
        assert_eq!(d.classify(Car::Available), Phone::Rejected(RejectReason::PopupThisDrive));
        // Rejected wins over a popup marker; the marker wins over Starting.
        let a = PhoneView { awaiting_user: true, starting: true, ..v };
        assert_eq!(a.classify(Car::Available), Phone::AwaitingUser);
        assert_eq!(PhoneView { awaiting_user: true, ..d }.classify(Car::Available), Phone::Rejected(RejectReason::PopupThisDrive));
        // A session left alone through a pause still shows what it does.
        let s = PhoneView { streaming: true, ..v };
        assert_eq!(s.classify(Car::Paused(PauseReason::Hotspot)), Phone::Streaming);
        assert_eq!(PhoneView::default().classify(Car::Available), Phone::Absent);
    }

    #[test]
    fn popup_marker_matches_and_expires() {
        let dir = std::env::temp_dir().join(format!("popup-{}", std::process::id()));
        let _ = std::fs::create_dir_all(&dir);
        let path = dir.join("m");
        let _ = std::fs::remove_file(&path);
        let mut m = PopupMarker::new(&path);
        m.poll(0);
        assert!(!m.is_open());
        std::fs::write(&path, "address=bt:aa:bb:cc:dd:ee:ff\n").unwrap();
        m.poll(100); // inside 250 ms: not read yet
        assert!(!m.is_open());
        m.poll(300);
        assert!(m.open_for(Some([0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff])));
        assert!(m.open_for(Some([0xff, 0xee, 0xdd, 0xcc, 0xbb, 0xaa])));
        assert!(!m.open_for(Some([1, 2, 3, 4, 5, 6])));
        assert!(!m.open_for(None));
        // Still there after the hold: ignored, and stays ignored.
        m.poll(300 + POPUP_HOLD_MS + 1);
        assert!(!m.is_open());
        m.poll(300 + POPUP_HOLD_MS + 400);
        assert!(!m.is_open());
        std::fs::remove_file(&path).unwrap();
        let mut m = PopupMarker::new(&path);
        std::fs::write(&path, "address=\n").unwrap();
        m.poll(0);
        assert!(m.open_for(Some([1, 2, 3, 4, 5, 6])));
        std::fs::remove_file(&path).unwrap();
        m.poll(500);
        assert!(!m.is_open());
        assert_eq!(PopupMarker::digits("AA-BB-CC-DD-EE-0F").as_deref(), Some("AABBCCDDEE0F"));
        assert_eq!(PopupMarker::digits("xyz"), None);
    }

    #[test]
    fn rejects_gate_and_exits() {
        let mut r = Rejects::default();
        let a = [1, 2, 3, 4, 5, 6];
        let b = [6, 5, 4, 3, 2, 1];
        assert!(r.reject(a, RejectReason::PopupThisDrive, "a"));
        assert!(!r.reject(a, RejectReason::PopupThisDrive, "a"));
        assert!(r.reject(a, RejectReason::PopupSaved, "a"));
        assert_eq!(r.reason(a), Some(RejectReason::PopupSaved));
        assert!(!r.contains(b));
        let mut gate = Gate::default();
        for act in [Act::Dial, Act::Start, Act::Retry, Act::WifiConnect, Act::CloseForRedial] {
            assert!(!gate.allow_phone(Car::Available, r.reason(a), act));
            assert!(gate.allow_phone(Car::Available, r.reason(b), act));
        }
        assert!(r.reject(b, RejectReason::PolicyOff, "b"));
        assert!(r.has_policy_off());
        assert!(r.clear_policy_off());
        assert!(!r.contains(b) && r.contains(a));
        assert!(r.clear(a, "a", "PCM tap"));
        assert!(!r.clear(a, "a", "PCM tap"));
        for i in 0..40u8 {
            r.reject([i, 0, 0, 0, 0, 0], RejectReason::PopupThisDrive, "x");
        }
        assert_eq!(r.list.len(), Rejects::MAX);
    }

    // Scenarios (car inputs over time; the loop-level versions are in lib.rs).

    #[test]
    fn scenario_walk_away_while_paused_then_return() {
        let mut car = CarMachine::new(0);
        let mut phone = PhoneTracker::default();
        car.step(i(true, true, false, false), 1);
        let linked = PhoneView { known: true, bt_linked: true, ..Default::default() };
        phone.step(linked, car.state(), 1);
        // Ignition off: hotspot down, PCM on, BT still up.
        car.step(i(true, false, false, false), 10);
        phone.step(linked, car.state(), 10);
        assert_eq!(phone.state(), Phone::Held);
        // Walk away: BT drops. Still held: nothing dials while paused.
        let gone = PhoneView { known: true, ..Default::default() };
        phone.step(gone, car.state(), 20);
        assert_eq!(phone.state(), Phone::Held);
        assert!(!Gate::permits(car.state(), Act::Dial));
        // Back, ignition on: hotspot up -> Available -> fresh recovery.
        let t = car.step(i(true, true, false, false), 30).unwrap();
        assert!(t.resumed());
        let rec = PhoneView { recovering: Some(Recover::Boot), ..gone };
        phone.step(rec, car.state(), 30);
        assert_eq!(phone.state(), Phone::Recovering(Recover::Boot));
        assert!(Gate::permits(car.state(), Act::Dial));
    }

    #[test]
    fn scenario_wired_then_unplug() {
        let mut car = CarMachine::new(0);
        let mut phone = PhoneTracker::default();
        car.step(i(true, true, false, false), 1);
        car.step(i(true, true, true, false), 2);
        let p = PhoneView { known: true, ..Default::default() };
        phone.step(p, car.state(), 2);
        assert_eq!(phone.state(), Phone::Absent);
        // Unplug with the hotspot up: Available, the release redial may go.
        car.step(i(true, true, false, false), 3);
        assert!(Gate::permits(car.state(), Act::Dial));
        phone.step(PhoneView { recovering: Some(Recover::WiredRelease), ..p }, car.state(), 3);
        assert_eq!(phone.state(), Phone::Recovering(Recover::WiredRelease));
        // Unplug with the hotspot down: Held.
        car.step(i(true, true, true, false), 4);
        car.step(i(true, false, true, false), 5);
        car.step(i(true, false, false, false), 6);
        phone.step(PhoneView { recovering: Some(Recover::WiredRelease), ..p }, car.state(), 6);
        assert_eq!(phone.state(), Phone::Held);
    }

    #[test]
    fn scenario_phoneless_drive() {
        let mut car = CarMachine::new(0);
        let mut phone = PhoneTracker::default();
        car.step(i(true, true, false, false), 1);
        assert!(car.is_available());
        phone.step(PhoneView::default(), car.state(), 1);
        // Drive, park, ignition off: Available -> Paused, nothing else.
        car.step(i(true, false, false, false), 600_000);
        assert_eq!(car.state(), Car::Paused(PauseReason::Hotspot));
        phone.step(PhoneView::default(), car.state(), 600_000);
        assert_eq!(phone.state(), Phone::Absent);
    }

    #[test]
    fn scenario_pocket_drop_recovers_only_when_available() {
        let mut car = CarMachine::new(0);
        let mut phone = PhoneTracker::default();
        car.step(i(true, true, false, false), 1);
        car.step(i(true, true, false, true), 2);
        let steady = PhoneView { known: true, steady: true, streaming: true, ..Default::default() };
        assert!(phone.step(steady, car.state(), 20));
        // Weak signal: the session ends, BT is closed. Exit check: Available.
        let t = car.step(i(true, true, false, false), 60).unwrap();
        assert!(t.became_available());
        let lost = PhoneView { known: true, recovering: Some(Recover::LostLink), ..Default::default() };
        phone.step(lost, car.state(), 60);
        assert_eq!(phone.state(), Phone::Recovering(Recover::LostLink));
        assert!(Gate::permits(car.state(), Act::Dial));
        assert!(Gate::permits(car.state(), Act::WifiConnect));
    }
}
