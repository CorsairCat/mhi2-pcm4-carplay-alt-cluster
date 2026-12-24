//! 0.6.12: keep the phone's Now Playing feed alive on the Wi-Fi iAP2 tunnel.
//!
//! The tunnel asked once for StartNowPlayingUpdates (0x5000) when it
//! authenticated. iOS can leave that publisher stale (documented in the donor
//! hook: re-sending 0x5000 after media starts is the known recovery), and the
//! wired-to-wireless handover happens about one second after the request.
//! This asks again while no NowPlayingUpdate (0x5001) has arrived, and once
//! each time media starts. An identical 0x5000 replaces the subscription.

/// Retries after the first request, while no 0x5001 has arrived (ms).
const RETRY_AFTER_MS: [u64; 6] = [2_000, 5_000, 15_000, 30_000, 60_000, 120_000];
/// Media start: ask again this long after streaming begins.
const MEDIA_DELAY_MS: u64 = 1_000;
/// At most this many media-start requests per tunnel.
const MEDIA_MAX: u8 = 8;

#[derive(Default)]
pub(crate) struct NowPlayingKeepalive {
    subscribed_at: Option<u64>,
    retries: usize,
    frames: u32,
    media_was_active: bool,
    media_due: Option<u64>,
    media_sent: u8,
}

impl NowPlayingKeepalive {
    pub fn subscribed(&mut self, now_ms: u64) {
        self.subscribed_at = Some(now_ms);
    }

    /// Counts a received 0x5001; returns the running count.
    pub fn frame(&mut self) -> u32 {
        self.frames = self.frames.saturating_add(1);
        self.frames
    }

    pub fn frames(&self) -> u32 {
        self.frames
    }

    /// Whether 0x5000 should be sent now, and why.
    pub fn due(&mut self, now_ms: u64, media_active: bool) -> Option<&'static str> {
        let start = self.subscribed_at?;
        if media_active && !self.media_was_active && self.media_sent < MEDIA_MAX {
            self.media_due = Some(now_ms + MEDIA_DELAY_MS);
        }
        self.media_was_active = media_active;
        if let Some(at) = self.media_due {
            if now_ms >= at {
                self.media_due = None;
                self.media_sent += 1;
                return Some("media started");
            }
        }
        if self.frames == 0 && self.retries < RETRY_AFTER_MS.len() && now_ms >= start + RETRY_AFTER_MS[self.retries]
        {
            // Skip retries that a long stall left behind: one request now.
            while self.retries < RETRY_AFTER_MS.len() && now_ms >= start + RETRY_AFTER_MS[self.retries] {
                self.retries += 1;
            }
            return Some("no NowPlaying update yet");
        }
        None
    }
}

/// Bit per parameter group present in a 0x5001 frame (0 media item,
/// 1 playback); no field contents.
pub(crate) fn groups(frame: &[u8]) -> u32 {
    let mut mask = 0u32;
    let mut pos = 6usize;
    while pos + 4 <= frame.len() {
        let len = u16::from_be_bytes([frame[pos], frame[pos + 1]]) as usize;
        let id = u16::from_be_bytes([frame[pos + 2], frame[pos + 3]]);
        if len < 4 {
            break;
        }
        if id < 16 {
            mask |= 1 << id;
        }
        pos += len;
    }
    mask
}

/// First, then every 30th: enough to see the feed without flooding the log.
pub(crate) fn worth_logging(count: u32) -> bool {
    count == 1 || count % 30 == 0
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn retries_until_the_first_update_then_stops() {
        let mut k = NowPlayingKeepalive::default();
        assert_eq!(k.due(0, false), None, "nothing before the first request");
        k.subscribed(1_000);
        assert_eq!(k.due(2_000, false), None);
        assert_eq!(k.due(3_000, false), Some("no NowPlaying update yet"));
        assert_eq!(k.due(3_100, false), None);
        assert_eq!(k.due(6_000, false), Some("no NowPlaying update yet"));
        k.frame();
        assert_eq!(k.due(16_000, false), None);
        assert_eq!(k.due(200_000, false), None);
    }

    #[test]
    fn a_long_stall_sends_one_request_and_retries_end() {
        let mut k = NowPlayingKeepalive::default();
        k.subscribed(0);
        assert_eq!(k.due(40_000, false), Some("no NowPlaying update yet"));
        assert_eq!(k.due(40_001, false), None);
        assert_eq!(k.due(60_000, false), Some("no NowPlaying update yet"));
        assert_eq!(k.due(120_000, false), Some("no NowPlaying update yet"));
        assert_eq!(k.due(500_000, false), None);
    }

    #[test]
    fn each_media_start_asks_again_once_capped() {
        let mut k = NowPlayingKeepalive::default();
        k.subscribed(0);
        k.frame();
        for round in 0..10u64 {
            let t = 1_000_000 * (round + 1);
            assert_eq!(k.due(t, true), None);
            let expect = if round < 8 { Some("media started") } else { None };
            assert_eq!(k.due(t + 1_000, true), expect, "round {round}");
            assert_eq!(k.due(t + 2_000, true), None);
            assert_eq!(k.due(t + 3_000, false), None);
        }
    }

    #[test]
    fn group_mask_and_log_rate() {
        let frame = [0x40, 0x40, 0, 19, 0x50, 1, 0, 4, 0, 0, 0, 9, 0, 1, 0, 5, 0, 0, 1];
        assert_eq!(groups(&frame), 0b11);
        assert_eq!(groups(&frame[..6]), 0);
        assert!(worth_logging(1) && !worth_logging(2) && worth_logging(30) && worth_logging(60));
    }
}
