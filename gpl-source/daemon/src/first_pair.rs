//! 0.8.0: CarPlay calls to a newly paired phone that the car could not make at once.
//!
//! The HMI asks for one call when a phone bonds, or when the pairing window
//! opens with that phone connected ("pair" probe). Before 0.8.0 such a call was
//! lost when the car was busy: a probe that arrived while a link was open was
//! kept 20 s and then dropped without a log line, and a call already queued or
//! dialling was cancelled for good when the car paused, became in use or
//! another phone's link opened. The phone then never got the CarPlay question.
//!
//! A first-pairing call (the phone carries a pair tag) now waits until the car is
//! free, for as long as the tag lasts; any other new-peer call keeps the old 20 s.
//! A dropped call is logged. The round itself is never restarted here: a call is
//! queued again only after the car cancelled it.
//!
//! The pairing window may also take over a link the phone already holds without
//! a session: the phone reported CarPlay unavailable, or the link is at least
//! `IDLE_LINK_MS` old with no offer. The car closes that link and dials the
//! phone, so iOS asks again. A younger link is left alone: a phone that opened
//! its own link at the bond may be showing "Use CarPlay?" on it.

/// A new-peer call for a phone without a pair tag waits this long for a free car.
pub(crate) const DEFER_MS: u64 = 20_000;
const MAX_WAITING: usize = 4;
/// A link without a CarPlay offer this old counts as idle (the stall watchdog's
/// hold for a new phone, so an iOS question on screen is not cut off).
pub(crate) const IDLE_LINK_MS: u64 = crate::stall_watch::NEW_PHONE_HOLD_MS;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
struct Waiting {
    peer: [u8; 6],
    until: u64,
    first_pair: bool,
}

/// Calls waiting for a free car, oldest first.
#[derive(Debug, Default)]
pub(crate) struct CallQueue {
    waiting: Vec<Waiting>,
}

fn key(peer: [u8; 6]) -> String {
    crate::receiver_control::PeerIdentity::from_sdk_address(peer).key
}

impl CallQueue {
    /// Keep a call for `peer`. `pair_until` is the end of its pair tag, if it has one.
    pub(crate) fn defer(&mut self, peer: [u8; 6], now: u64, pair_until: Option<u64>, why: &str) {
        let first_pair = pair_until.is_some_and(|until| until > now);
        let until = match pair_until {
            Some(until) if first_pair => until.max(now.saturating_add(DEFER_MS)),
            _ => now.saturating_add(DEFER_MS),
        };
        self.waiting.retain(|w| w.peer != peer);
        if self.waiting.len() >= MAX_WAITING {
            let old = self.waiting.remove(0);
            eprintln!("[wireless-bt] call for {} dropped: too many calls waiting", key(old.peer));
        }
        self.waiting.push(Waiting { peer, until, first_pair });
        eprintln!(
            "[wireless-bt] call for {} waits for a free car ({why}; {} s at most{})",
            key(peer),
            until.saturating_sub(now) / 1000,
            if first_pair { ", first pairing" } else { "" }
        );
    }

    /// The call that may go out now, if the car is free. Expired calls are dropped and logged.
    pub(crate) fn take_ready(&mut self, now: u64, free: bool) -> Option<[u8; 6]> {
        self.waiting.retain(|w| {
            let keep = now <= w.until;
            if !keep {
                eprintln!(
                    "[wireless-bt] call for {} dropped: the car stayed busy{}",
                    key(w.peer),
                    if w.first_pair { " until its first-pairing time ran out" } else { " for 20 s" }
                );
            }
            keep
        });
        if !free || self.waiting.is_empty() {
            return None;
        }
        Some(self.waiting.remove(0).peer)
    }

    /// The phone's call went out by another route, it started a session, or it left.
    pub(crate) fn forget(&mut self, peer: [u8; 6]) {
        self.waiting.retain(|w| w.peer != peer);
    }

    pub(crate) fn forget_key(&mut self, key: &str) {
        if let Some(addr) = crate::bt_reconnect::sdk_address(key) {
            self.forget(addr);
        }
    }

    #[cfg(test)]
    pub(crate) fn is_empty(&self) -> bool {
        self.waiting.is_empty()
    }
}

/// End of `peer`'s pair tag, if it has a live one.
pub(crate) fn pair_until(tags: &[([u8; 6], u64)], peer: [u8; 6], now: u64, tag_ms: u64) -> Option<u64> {
    tags.iter()
        .filter(|(p, at)| *p == peer && now.saturating_sub(*at) <= tag_ms)
        .map(|(_, at)| at.saturating_add(tag_ms))
        .max()
}

/// The link open right now, as the pairing window sees it.
#[derive(Debug, Clone, Copy, Default)]
pub(crate) struct OpenLink {
    /// The phone on the open iAP2 link.
    pub peer: Option<[u8; 6]>,
    /// A session runs or is starting on any route (receiver, tunnel, start queued, wired).
    pub session: bool,
    /// The phone offered CarPlay (0x4300): the car owns the start.
    pub offered: bool,
    /// The PCM's CarPlay popup is open.
    pub awaiting_user: bool,
    /// The car is Available.
    pub available: bool,
    /// A stall or lost-link recovery owns the link right now.
    pub recovering: bool,
    /// The phone reported CarPlay unavailable on this link (0x4E0D / 0x4300 false).
    pub unavailable: bool,
    /// How long the link has been open.
    pub age_ms: u64,
}

/// A pairing-window call for `peer` finds that phone's own link open with no
/// session: the car closes it and dials the phone (the call would otherwise wait
/// behind the phone's own idle link and run out).
pub(crate) fn window_takes_link(peer: [u8; 6], pair: bool, link: OpenLink) -> bool {
    pair && link.available
        && link.peer == Some(peer)
        && !link.session
        && !link.offered
        && !link.awaiting_user
        && !link.recovering
        && (link.unavailable || link.age_ms >= IDLE_LINK_MS)
}

#[cfg(test)]
mod tests {
    use super::*;
    const A: [u8; 6] = [0x10, 1, 2, 3, 4, 5];
    const B: [u8; 6] = [0x20, 1, 2, 3, 4, 5];
    const TAG: u64 = 600_000;

    #[test]
    fn plain_call_waits_20_s_then_is_dropped() {
        let mut q = CallQueue::default();
        q.defer(A, 1_000, None, "link open");
        assert_eq!(q.take_ready(2_000, false), None);
        assert_eq!(q.take_ready(1_000 + DEFER_MS + 1, true), None, "expired before the car was free");
        assert!(q.is_empty());
        q.defer(A, 50_000, None, "link open");
        assert_eq!(q.take_ready(60_000, true), Some(A));
        assert_eq!(q.take_ready(60_001, true), None, "sent once");
    }

    #[test]
    fn first_pair_call_waits_until_its_tag_ends() {
        let mut q = CallQueue::default();
        let tags = [(A, 10_000)];
        let until = pair_until(&tags, A, 12_000, TAG);
        assert_eq!(until, Some(10_000 + TAG));
        q.defer(A, 12_000, until, "car paused");
        // Busy for five minutes: still waiting.
        assert_eq!(q.take_ready(12_000 + 300_000, false), None);
        assert_eq!(q.take_ready(12_000 + 300_001, true), Some(A));
        // Busy past the tag: dropped.
        q.defer(A, 20_000, until, "car in use");
        assert_eq!(q.take_ready(10_000 + TAG + 1, true), None);
        assert!(q.is_empty());
    }

    #[test]
    fn expired_tag_counts_as_plain_call() {
        let tags = [(A, 0)];
        assert_eq!(pair_until(&tags, A, TAG + 1, TAG), None);
        assert_eq!(pair_until(&tags, B, 1, TAG), None);
        let mut q = CallQueue::default();
        q.defer(A, 100_000, Some(50_000), "link open");
        assert_eq!(q.take_ready(100_000 + DEFER_MS + 1, true), None);
    }

    #[test]
    fn several_phones_wait_in_order_and_forget_removes_one() {
        let mut q = CallQueue::default();
        q.defer(A, 0, Some(TAG), "car paused");
        q.defer(B, 1, Some(TAG), "car paused");
        q.defer(A, 2, Some(TAG), "car paused"); // A again: moves behind B, not twice
        assert_eq!(q.take_ready(3, true), Some(B));
        assert_eq!(q.take_ready(4, true), Some(A));
        assert_eq!(q.take_ready(5, true), None);
        q.defer(A, 10, Some(TAG), "x");
        q.defer(B, 11, Some(TAG), "x");
        q.forget_key("bt:10:01:02:03:04:05");
        assert_eq!(q.take_ready(12, true), Some(B));
        assert!(q.is_empty());
    }

    #[test]
    fn queue_is_bounded() {
        let mut q = CallQueue::default();
        for i in 0..6u8 {
            q.defer([i, 0, 0, 0, 0, 1], u64::from(i), Some(TAG), "x");
        }
        let mut out = Vec::new();
        while let Some(p) = q.take_ready(10, true) {
            out.push(p[0]);
        }
        assert_eq!(out, vec![2, 3, 4, 5], "the oldest two were dropped");
    }

    fn idle_link(peer: [u8; 6]) -> OpenLink {
        OpenLink { peer: Some(peer), available: true, age_ms: IDLE_LINK_MS, ..OpenLink::default() }
    }

    #[test]
    fn window_takes_the_same_phones_idle_link() {
        assert!(window_takes_link(A, true, idle_link(A)));
        // Reported unavailable: taken at any age.
        assert!(window_takes_link(A, true, OpenLink { unavailable: true, age_ms: 0, ..idle_link(A) }));
    }

    #[test]
    fn young_link_without_a_report_is_left_for_the_ios_question() {
        // A phone that opened its own link at the bond: its first-pairing call
        // must not cut the link while iOS may be asking "Use CarPlay?".
        assert!(!window_takes_link(A, true, OpenLink { age_ms: 0, ..idle_link(A) }));
        assert!(!window_takes_link(A, true, OpenLink { age_ms: IDLE_LINK_MS - 1, ..idle_link(A) }));
    }

    #[test]
    fn window_leaves_every_other_link_alone() {
        assert!(!window_takes_link(A, false, idle_link(A)), "not a window or first-pairing call");
        assert!(!window_takes_link(A, true, idle_link(B)), "another phone's link");
        assert!(!window_takes_link(A, true, OpenLink::default()), "no link");
        for link in [
            OpenLink { session: true, ..idle_link(A) },
            OpenLink { offered: true, ..idle_link(A) },
            OpenLink { awaiting_user: true, ..idle_link(A) },
            OpenLink { available: false, ..idle_link(A) },
            OpenLink { recovering: true, ..idle_link(A) },
        ] {
            assert!(!window_takes_link(A, true, link), "{link:?}");
        }
    }
}
