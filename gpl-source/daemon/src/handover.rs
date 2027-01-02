//! 0.7.1: Bluetooth hand-over grace and redial after a session ends.
//!
//! Before 0.7.1 the car closed the phone's BT RFCOMM link about 0.1 s after the
//! Wi-Fi iAPChannel was authenticated and the receiver reported Streaming. On a
//! CN car (0.7.0 log, boot 3) the cluster video stopped right after that close
//! and the phone ended the session 7 s later. Now:
//!
//!  - Grace: the link stays up until the session has been Streaming (with the
//!    Wi-Fi iAPChannel authenticated) for `STEADY_MS` without a break (15 s
//!    until 0.8.5, 3 s from 0.8.6). The redial and stall budgets still reset
//!    only after `BUDGET_STEADY_MS` of unbroken Wi-Fi streaming (the phone
//!    lifecycle's Steady), so a session that keeps dying a few seconds after the
//!    close does not earn fresh redials.
//!  - Redial: a session that ends while the phone's RFCOMM link is still up
//!    is restarted the way that works in every log: `ENDED_DELAY_MS` later
//!    (stock teardown done, no new session from the phone), the car closes the
//!    link and dials the phone again. Before 0.7.1 the car only looked for the
//!    phone on the car Wi-Fi, which never answered (2.7 min without CarPlay).
//!    At most `MAX_ENDED_REDIALS` per phone until a session reaches the steady
//!    point again; never while the phone reports CarPlay unavailable or
//!    declined, while a cable is in, or for another phone.

/// Streaming this long, without a break, before the car closes BT RFCOMM.
pub(crate) const STEADY_MS: u64 = 3_000;
/// 0.8.6: unbroken Wi-Fi streaming this long before the budgets reset (the
/// old close point; kept when the close moved to 3 s).
pub(crate) const BUDGET_STEADY_MS: u64 = 15_000;
/// Wait after Ended before closing the link and redialling.
pub(crate) const ENDED_DELAY_MS: u64 = 3_000;
/// A redial still blocked (receiver cleanup, another recovery) this long after
/// it was due is dropped.
pub(crate) const ENDED_EXPIRE_MS: u64 = 60_000;
/// Redials after an ended session per phone, until a session is steady again.
pub(crate) const MAX_ENDED_REDIALS: u8 = 3;
const MAX_PEERS: usize = 16;

/// What the loop knows when a pending redial is checked.
#[derive(Debug, Clone, Copy)]
pub(crate) struct EndedView {
    pub link_generation: Option<u32>,
    /// A new session started or is starting on this link.
    pub session_active: bool,
    /// The phone reports CarPlay unavailable or declined.
    pub unavailable: bool,
    /// A cable session is active: the user moved to wired.
    pub wired: bool,
    /// Receiver cleanup or a manual/lost-link recovery is still running: wait.
    pub busy: bool,
}

#[derive(Debug, PartialEq, Eq)]
pub(crate) enum EndedAction {
    None,
    Close { generation: u32, peer: [u8; 6] },
}

pub(crate) struct Handover {
    steady_ms: u64,
    budget_ms: u64,
    steady_since: Option<(u32, u64)>,
    steady_logged: Option<u32>,
    ended: Option<(u32, [u8; 6], u64)>,
    used: Vec<([u8; 6], u8)>,
}

impl Default for Handover {
    fn default() -> Self {
        Self { budget_ms: BUDGET_STEADY_MS, ..Self::with_steady_ms(STEADY_MS) }
    }
}

fn key(peer: [u8; 6]) -> String {
    crate::receiver_control::PeerIdentity::from_sdk_address(peer).key
}

impl Handover {
    /// The loop's own integration tests run in real time and use 0 (both
    /// the close and the budget point).
    pub fn with_steady_ms(steady_ms: u64) -> Self {
        Self { steady_ms, budget_ms: steady_ms, steady_since: None, steady_logged: None, ended: None, used: Vec::new() }
    }

    /// 0.8.6: true once Wi-Fi streaming that began at `since` has lasted the
    /// budget point (the phone lifecycle's Steady, which resets the budgets).
    pub fn budget_steady(&self, since: Option<u64>, now: u64) -> bool {
        since.is_some_and(|at| now.saturating_sub(at) >= self.budget_ms)
    }

    /// Once per loop. `ready`: Wi-Fi iAPChannel authenticated, receiver
    /// Streaming, and the RFCOMM link belongs to the media phone. True when the
    /// link `generation` may be closed now.
    pub fn steady_due(
        &mut self,
        generation: Option<u32>,
        ready: bool,
        peer: Option<[u8; 6]>,
        now: u64,
    ) -> bool {
        let Some(generation) = generation.filter(|_| ready) else {
            self.steady_since = None;
            return false;
        };
        let since = match self.steady_since {
            Some((g, at)) if g == generation => at,
            _ => {
                self.steady_since = Some((generation, now));
                if self.steady_logged != Some(generation) {
                    self.steady_logged = Some(generation);
                    eprintln!(
                        "[bridge] Wi-Fi session streaming on gen={generation}; keeping BT RFCOMM until it has been steady {} ms",
                        self.steady_ms
                    );
                }
                now
            }
        };
        let _ = peer;
        now.saturating_sub(since) >= self.steady_ms
    }

    /// The receiver reported Ended/Restarted for `generation` while its RFCOMM
    /// link to `peer` is still up. Returns true when a redial is armed.
    pub fn session_ended(&mut self, generation: u32, peer: [u8; 6], now: u64) -> bool {
        self.steady_since = None;
        let used = self.used.iter().find(|(p, _)| *p == peer).map_or(0, |(_, n)| *n);
        if used >= MAX_ENDED_REDIALS {
            eprintln!(
                "[wireless-recovery] gen={generation} {}: session ended with BT up, but {MAX_ENDED_REDIALS} redials used without a steady session; left alone",
                key(peer)
            );
            self.ended = None;
            return false;
        }
        eprintln!(
            "[wireless-recovery] gen={generation} {}: session ended with BT up; the car redials in {ENDED_DELAY_MS} ms unless a new session starts",
            key(peer)
        );
        self.ended = Some((generation, peer, now.saturating_add(ENDED_DELAY_MS)));
        true
    }

    /// Once per loop.
    pub fn ended_step(&mut self, now: u64, view: EndedView) -> EndedAction {
        let Some((generation, peer, due)) = self.ended else {
            return EndedAction::None;
        };
        let cancel = if view.link_generation != Some(generation) {
            Some("BT link already closed")
        } else if view.session_active {
            Some("a new session started")
        } else if view.unavailable {
            Some("phone reports CarPlay unavailable or declined")
        } else if view.wired {
            Some("cable connected")
        } else if now > due.saturating_add(ENDED_EXPIRE_MS) {
            Some("car stayed busy")
        } else {
            None
        };
        if let Some(why) = cancel {
            eprintln!("[wireless-recovery] gen={generation} {}: redial after Ended cancelled ({why})", key(peer));
            self.ended = None;
            return EndedAction::None;
        }
        if now < due || view.busy {
            return EndedAction::None;
        }
        self.ended = None;
        match self.used.iter_mut().find(|(p, _)| *p == peer) {
            Some((_, n)) => *n = n.saturating_add(1),
            None => {
                if self.used.len() >= MAX_PEERS {
                    self.used.remove(0);
                }
                self.used.push((peer, 1));
            }
        }
        EndedAction::Close { generation, peer }
    }

    /// 0.8.0: a redial after Ended is pending (for the phone lifecycle log).
    pub fn redial_pending(&self) -> bool {
        self.ended.is_some()
    }

    /// 0.8.0: the car left Available: drop a pending redial after Ended.
    pub fn car_paused(&mut self) {
        if let Some((generation, peer, _)) = self.ended.take() {
            eprintln!("[wireless-recovery] gen={generation} {}: redial after Ended cancelled (car paused)", key(peer));
        }
    }

    /// 0.8.0: budgets reset when the car becomes Available.
    pub fn reset_budgets(&mut self) {
        self.used.clear();
    }

    /// A phone deleted from the PCM device list is never dialled.
    pub fn forget_peer(&mut self, peer: [u8; 6]) {
        if self.ended.is_some_and(|(_, p, _)| p == peer) {
            self.ended = None;
        }
        self.used.retain(|(p, _)| *p != peer);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    const A: [u8; 6] = [0x10, 1, 2, 3, 4, 5];
    const B: [u8; 6] = [0x20, 1, 2, 3, 4, 5];

    fn view(link: Option<u32>) -> EndedView {
        EndedView { link_generation: link, session_active: false, unavailable: false, wired: false, busy: false }
    }

    #[test]
    fn grace_waits_for_steady_streaming() {
        let mut h = Handover::default();
        assert!(!h.steady_due(Some(1), true, Some(A), 1_000));
        assert!(!h.steady_due(Some(1), true, Some(A), 1_000 + STEADY_MS - 1));
        assert!(h.steady_due(Some(1), true, Some(A), 1_000 + STEADY_MS));
    }

    #[test]
    fn grace_restarts_after_a_break() {
        let mut h = Handover::default();
        assert!(!h.steady_due(Some(1), true, Some(A), 0));
        assert!(!h.steady_due(Some(1), false, Some(A), 10_000));
        assert!(!h.steady_due(Some(1), true, Some(A), 11_000));
        assert!(!h.steady_due(Some(1), true, Some(A), 11_000 + STEADY_MS - 1));
        assert!(h.steady_due(Some(1), true, Some(A), 11_000 + STEADY_MS));
    }

    #[test]
    fn grace_restarts_on_a_new_link() {
        let mut h = Handover::default();
        assert!(!h.steady_due(Some(1), true, Some(A), 0));
        assert!(!h.steady_due(Some(2), true, Some(A), STEADY_MS));
        assert!(h.steady_due(Some(2), true, Some(A), 2 * STEADY_MS));
        assert!(!h.steady_due(None, true, Some(A), 3 * STEADY_MS));
    }

    #[test]
    fn ended_with_bt_up_closes_after_the_delay() {
        let mut h = Handover::default();
        assert!(h.session_ended(3, A, 100));
        assert_eq!(h.ended_step(100 + ENDED_DELAY_MS - 1, view(Some(3))), EndedAction::None);
        assert_eq!(
            h.ended_step(100 + ENDED_DELAY_MS, view(Some(3))),
            EndedAction::Close { generation: 3, peer: A }
        );
        assert_eq!(h.ended_step(200 + ENDED_DELAY_MS, view(Some(3))), EndedAction::None);
    }

    #[test]
    fn ended_redial_cancels() {
        let mut h = Handover::default();
        for v in [
            view(None),
            view(Some(4)),
            EndedView { session_active: true, ..view(Some(3)) },
            EndedView { unavailable: true, ..view(Some(3)) },
            EndedView { wired: true, ..view(Some(3)) },
        ] {
            assert!(h.session_ended(3, A, 0));
            assert_eq!(h.ended_step(ENDED_DELAY_MS, v), EndedAction::None);
            assert_eq!(h.ended_step(2 * ENDED_DELAY_MS, view(Some(3))), EndedAction::None);
        }
    }

    #[test]
    fn ended_redial_budget_resets_on_a_steady_session() {
        let mut h = Handover::default();
        for i in 0..MAX_ENDED_REDIALS as u64 {
            let t = i * 100_000;
            assert!(h.session_ended(1, A, t));
            assert!(matches!(h.ended_step(t + ENDED_DELAY_MS, view(Some(1))), EndedAction::Close { .. }));
        }
        assert!(!h.session_ended(1, A, 900_000));
        assert!(h.session_ended(1, B, 900_000), "another phone has its own budget");
        h.ended = None;
        assert!(!h.steady_due(Some(9), true, Some(A), 1_000_000));
        assert!(h.steady_due(Some(9), true, Some(A), 1_000_000 + STEADY_MS));
        // 0.8.6: closing the link at 3 s does not reset the budget ...
        assert!(!h.session_ended(9, A, 1_000_000 + STEADY_MS + 1_000), "a session dying after the close earns no redial");
        // ... 15 s of unbroken Wi-Fi streaming (the lifecycle's Steady) does.
        assert!(!h.budget_steady(Some(1_000_000), 1_000_000 + BUDGET_STEADY_MS - 1));
        assert!(h.budget_steady(Some(1_000_000), 1_000_000 + BUDGET_STEADY_MS));
        assert!(!h.budget_steady(None, 2_000_000));
        h.reset_budgets();
        assert!(h.session_ended(9, A, 1_100_000));
    }

    #[test]
    fn close_point_is_3_s_budget_point_15_s() {
        assert_eq!(STEADY_MS, 3_000);
        assert_eq!(BUDGET_STEADY_MS, 15_000);
        let h = Handover::with_steady_ms(0);
        assert!(h.budget_steady(Some(5), 5), "the loop tests use 0 for both");
    }

    #[test]
    fn ended_redial_waits_while_busy_then_expires() {
        let mut h = Handover::default();
        let busy = EndedView { busy: true, ..view(Some(3)) };
        assert!(h.session_ended(3, A, 0));
        assert_eq!(h.ended_step(ENDED_DELAY_MS, busy), EndedAction::None);
        assert_eq!(h.ended_step(ENDED_DELAY_MS + 5_000, busy), EndedAction::None);
        assert_eq!(
            h.ended_step(ENDED_DELAY_MS + 6_000, view(Some(3))),
            EndedAction::Close { generation: 3, peer: A }
        );
        assert!(h.session_ended(3, A, 100_000));
        assert_eq!(h.ended_step(100_000 + ENDED_DELAY_MS + ENDED_EXPIRE_MS + 1, busy), EndedAction::None);
        assert_eq!(h.ended_step(200_000, view(Some(3))), EndedAction::None);
    }

    #[test]
    fn forget_peer_drops_a_pending_redial() {
        let mut h = Handover::default();
        assert!(h.session_ended(1, A, 0));
        h.forget_peer(A);
        assert_eq!(h.ended_step(ENDED_DELAY_MS, view(Some(1))), EndedAction::None);
    }
}
