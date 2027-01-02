//! Wi-Fi iAP2-over-CarPlay tunnel server (`127.0.0.1:57344`).
//!
//! `hook/wireless/iap_channel.c` relays raw iAP2 link bytes here from AirPlay
//! DataStream type 130 (`E9459FD0-BCAD-4C45-820F-1E72447EF2F2`) and
//! `iAPSendMessage` commands, and forwards our outbound bytes back to iPhone
//! via `AirPlayReceiverSessionSendCommand("iAPSendMessage")`.
//!
//! Runs the exact same `iap2_link::LinkEngine` + `control::ControlMachine`
//! (real MFi auth + Identification + RGI/PASCD/VehicleStatus/NowPlaying/CoverArt)
//! over Wi-Fi so Bluetooth can be disabled cleanly on `disableBluetooth`!

use crate::control::{
    AuthProvider, Config, ControlMachine, CsmReader, EaRequest, LOCATION_INFORMATION, Phase,
    message_id,
};
use crate::file_transfer::Transfers;
use crate::receiver_control::{ReceiverWorker, TUNNEL_GEN_BASE};
use iap2_link::{
    CONTROL_SESSION_ID, Event, FILE_TRANSFER_SESSION_ID, LinkConfig, LinkEngine, LinkState,
};
use std::collections::VecDeque;
use std::io::{self, Read, Write};
use std::net::{TcpListener, TcpStream};
use std::os::unix::net::UnixStream;

/// A21: at most two EA sessions (local.pcm4.vdata), each relayed to the
/// pcm4-vdata Unix socket. Buffers are bounded; a full buffer closes the session.
const EA_MAX_SESSIONS: usize = 2;
const EA_CHUNK: usize = 1024;
const EA_BUFFER_MAX: usize = 64 * 1024;
const EA_TX_BACKLOG_MAX: usize = 16 * 1024;

struct EaRelay {
    session: u16,
    sock: UnixStream,
    to_sock: VecDeque<u8>,
}

pub const TUNNEL_ADDR: &str = "127.0.0.1:57344";

struct ActiveTunnel<A: AuthProvider> {
    generation: u32,
    stream: TcpStream,
    engine: LinkEngine,
    machine: ControlMachine<A>,
    csm_reader: CsmReader,
    transfers: Transfers,
    tx_buf: VecDeque<u8>,
    authenticated: bool,
    subscribed: bool,
    now_playing: crate::np_keepalive::NowPlayingKeepalive,
    np_errors: u32,
    location_tx_count: u64,
    ea: Vec<EaRelay>,
}

impl<A: AuthProvider> ActiveTunnel<A> {
    fn new(generation: u32, stream: TcpStream, config: Config, auth: A, now_ms: u64) -> Self {
        let _ = stream.set_nodelay(true);
        let _ = stream.set_nonblocking(true);
        // Match LIVI livi_sock.rs:328-334: Wi-Fi iAPChannel uses control_version=2,
        // max_outgoing=4, zero_ack=true, and the accessory initiates detection!
        let link_cfg = LinkConfig {
            max_outgoing: 4,
            control_version: 2,
            zero_ack: true,
            ..LinkConfig::default()
        };
        let mut engine = LinkEngine::new(link_cfg);
        engine.start(true, now_ms);
        let mut tx_buf = VecDeque::new();
        tx_buf.extend(engine.take_output());
        Self {
            generation,
            stream,
            engine,
            machine: ControlMachine::new_for_tunnel(config, auth),
            csm_reader: CsmReader::default(),
            transfers: Transfers::default(),
            tx_buf,
            authenticated: false,
            subscribed: false,
            now_playing: Default::default(),
            np_errors: 0,
            location_tx_count: 0,
            ea: Vec::new(),
        }
    }

    fn ea_close(&mut self, session: u16, notify: bool, why: &str, now_ms: u64) {
        let before = self.ea.len();
        self.ea.retain(|r| r.session != session);
        if notify && self.engine.state() == LinkState::Normal {
            self.engine
                .send(CONTROL_SESSION_ID, ControlMachine::<A>::ea_status(session, false), now_ms);
        }
        if before != self.ea.len() || notify {
            eprintln!("[iap-tunnel] EA session {session} closed: {why} gen={:#x}", self.generation);
        }
    }

    fn ea_request(&mut self, req: EaRequest, now_ms: u64) {
        match req {
            EaRequest::Start(session) => {
                if self.ea.iter().any(|r| r.session == session) {
                    return;
                }
                if self.ea.len() >= EA_MAX_SESSIONS {
                    self.ea_close(session, true, "too many sessions", now_ms);
                    return;
                }
                let Some(path) = self.machine.eap_socket().map(str::to_owned) else {
                    self.ea_close(session, true, "no data server socket", now_ms);
                    return;
                };
                match UnixStream::connect(&path).and_then(|sock| {
                    sock.set_nonblocking(true)?;
                    Ok(sock)
                }) {
                    Ok(sock) => {
                        eprintln!(
                            "[iap-tunnel] EA session {session} relayed to pcm4-vdata gen={:#x}",
                            self.generation
                        );
                        self.ea.push(EaRelay { session, sock, to_sock: VecDeque::new() });
                    }
                    Err(e) => {
                        let why = format!("data server unavailable ({:?})", e.kind());
                        self.ea_close(session, true, &why, now_ms);
                    }
                }
            }
            EaRequest::Stop(session) => self.ea_close(session, false, "stopped by phone", now_ms),
        }
    }

    /// Moves bytes between the EA sessions and their sockets without blocking.
    fn ea_pump(&mut self, now_ms: u64) {
        let mut closed = Vec::new();
        for relay in self.ea.iter_mut() {
            while !relay.to_sock.is_empty() {
                let (slice, _) = relay.to_sock.as_slices();
                match relay.sock.write(slice) {
                    Ok(0) => {
                        closed.push((relay.session, "data server closed"));
                        break;
                    }
                    Ok(n) => {
                        relay.to_sock.drain(..n);
                    }
                    Err(e) if e.kind() == io::ErrorKind::WouldBlock => break,
                    Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
                    Err(_) => {
                        closed.push((relay.session, "data server write failed"));
                        break;
                    }
                }
            }
        }
        for relay in self.ea.iter_mut() {
            if closed.iter().any(|(s, _)| *s == relay.session) {
                continue;
            }
            for _ in 0..4 {
                if !self.engine.writable()
                    || self.engine.state() != LinkState::Normal
                    || self.tx_buf.len() > EA_TX_BACKLOG_MAX
                {
                    break;
                }
                let mut buf = [0u8; EA_CHUNK];
                match relay.sock.read(&mut buf) {
                    Ok(0) => {
                        closed.push((relay.session, "data server closed"));
                        break;
                    }
                    Ok(n) => {
                        self.engine.send_ea(relay.session, &buf[..n], now_ms);
                        self.tx_buf.extend(self.engine.take_output());
                    }
                    Err(e) if e.kind() == io::ErrorKind::WouldBlock => break,
                    Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
                    Err(_) => {
                        closed.push((relay.session, "data server read failed"));
                        break;
                    }
                }
            }
        }
        for (session, why) in closed {
            self.ea_close(session, true, why, now_ms);
        }
    }

    fn flush_tx(&mut self) -> io::Result<()> {
        while !self.tx_buf.is_empty() {
            let (slice, _) = self.tx_buf.as_slices();
            match self.stream.write(slice) {
                Ok(0) => {
                    return Err(io::Error::new(
                        io::ErrorKind::WriteZero,
                        "iAPChannel tunnel closed during write",
                    ));
                }
                Ok(n) => {
                    self.tx_buf.drain(..n);
                }
                Err(e) if e.kind() == io::ErrorKind::WouldBlock => break,
                Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
                Err(e) => return Err(e),
            }
        }
        Ok(())
    }

    fn send_control(&mut self, frame: Vec<u8>, now_ms: u64) {
        if self.engine.state() != LinkState::Normal {
            return;
        }
        if message_id(&frame).ok() == Some(LOCATION_INFORMATION) {
            self.location_tx_count = self.location_tx_count.wrapping_add(1);
            if self.location_tx_count == 1 || self.location_tx_count % 100 == 0 {
                eprintln!(
                    "[iap-tunnel] tx=0x{:04X} count={} len={} gen={:#x}",
                    LOCATION_INFORMATION,
                    self.location_tx_count,
                    frame.len(),
                    self.generation
                );
            }
        }
        self.engine.send(CONTROL_SESSION_ID, frame, now_ms);
        self.tx_buf.extend(self.engine.take_output());
        let _ = self.flush_tx();
    }

    /// Returns `Ok(true)` to keep alive, `Ok(false)` on clean EOF / dead link.
    fn step(&mut self, now_ms: u64, receiver: &ReceiverWorker) -> io::Result<bool> {
        let mut buf = [0u8; 4096];
        loop {
            match self.stream.read(&mut buf) {
                Ok(0) => {
                    self.engine.feed_eof();
                    return Ok(false);
                }
                Ok(n) => {
                    self.engine.feed(&buf[..n], now_ms);
                }
                Err(e) if e.kind() == io::ErrorKind::WouldBlock => break,
                Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
                Err(e) => return Err(e),
            }
        }

        self.engine.advance_time(now_ms);
        self.tx_buf.extend(self.engine.take_output());

        let mut control_chunks = Vec::new();
        let mut file_chunks = Vec::new();
        let mut ea_chunks = Vec::new();
        let mut dead = false;
        while let Some(ev) = self.engine.poll_event() {
            match ev {
                Event::Control(bytes) => control_chunks.push(bytes),
                Event::FileTransfer(bytes) => {
                    if self.authenticated {
                        file_chunks.push(bytes);
                    }
                }
                Event::Dead { reason } => {
                    eprintln!("[iap-tunnel] link dead gen={:#x}: {:?}", self.generation, reason);
                    dead = true;
                }
                Event::Ea { stream_id, data } => {
                    if self.authenticated {
                        ea_chunks.push((stream_id, data));
                    }
                }
                _ => {}
            }
        }

        for chunk in control_chunks {
            for frame in self.csm_reader.push(&chunk).map_err(io::Error::other)? {
                if let Some(reply) = self.machine.handle(&frame).map_err(io::Error::other)? {
                    // Never emit 0x4301 CarPlayStartSession over the in-session Wi-Fi iAPChannel.
                    if message_id(&reply).map_err(io::Error::other)? != 0x4301 {
                        self.engine.send(CONTROL_SESSION_ID, reply, now_ms);
                    }
                }
                self.authenticated = self.machine.phase() == Phase::Authenticated;
            }
        }

        while let Some(req) = self.machine.take_ea_request() {
            self.ea_request(req, now_ms);
        }
        for (session, data) in ea_chunks {
            let mut overflow = false;
            if let Some(relay) = self.ea.iter_mut().find(|r| r.session == session) {
                if relay.to_sock.len() + data.len() > EA_BUFFER_MAX {
                    overflow = true;
                } else {
                    relay.to_sock.extend(data);
                }
            }
            if overflow {
                self.ea_close(session, true, "buffer full", now_ms);
            }
        }
        if !self.ea.is_empty() {
            self.ea_pump(now_ms);
        }

        if let Some(identify) = self.machine.take_identification() {
            if let Err(err) = receiver.identification(self.generation, identify) {
                eprintln!(
                    "[iap-tunnel] identification drop gen={:#x}: {err}",
                    self.generation
                );
            }
        }
        if self.authenticated && !self.subscribed {
            self.subscribed = true;
            eprintln!(
                "[iap-tunnel] authenticated gen={:#x}; subscribing NowPlaying/Telephony/Power (RGD/PASCD via hook)",
                self.generation
            );
            for sub in [
                ControlMachine::<crate::control::UnavailableAuth>::metadata_subscription(),
                ControlMachine::<crate::control::UnavailableAuth>::call_state_subscription(),
                ControlMachine::<crate::control::UnavailableAuth>::communications_subscription(),
                ControlMachine::<crate::control::UnavailableAuth>::list_updates_subscription(20, 20),
                ControlMachine::<crate::control::UnavailableAuth>::power_subscription(),
            ] {
                self.engine.send(CONTROL_SESSION_ID, sub, now_ms);
            }
            self.now_playing.subscribed(now_ms);
        }
        if self.subscribed {
            if let Some(why) = self.now_playing.due(now_ms, receiver.is_media_active()) {
                eprintln!(
                    "[iap-tunnel] NowPlaying subscription sent again gen={:#x} ({why}; updates so far {})",
                    self.generation,
                    self.now_playing.frames()
                );
                self.engine.send(
                    CONTROL_SESSION_ID,
                    ControlMachine::<crate::control::UnavailableAuth>::metadata_subscription(),
                    now_ms,
                );
            }
        }
        while let Some(frame) = self.machine.take_semantic() {
            if let Err(err) = receiver.semantic(self.generation, 1, frame) {
                eprintln!(
                    "[iap-tunnel] semantic control drop gen={:#x}: {err}",
                    self.generation
                );
            }
        }
        while let Some(frame) = self.machine.take_metadata() {
            let count = self.now_playing.frame();
            if crate::np_keepalive::worth_logging(count) {
                eprintln!(
                    "[iap-tunnel] rx NowPlaying n={count} len={} groups={:#x} gen={:#x}",
                    frame.len(),
                    crate::np_keepalive::groups(&frame),
                    self.generation
                );
            }
            if let Err(err) = receiver.now_playing(self.generation, frame) {
                self.np_errors = self.np_errors.saturating_add(1);
                if crate::np_keepalive::worth_logging(self.np_errors) {
                    eprintln!(
                        "[iap-tunnel] NowPlaying handoff failed gen={:#x} (n={}): {err}",
                        self.generation, self.np_errors
                    );
                }
            }
        }
        if let Some(name) = self.machine.take_peer_name() {
            let _ = receiver.update_peer_name(name);
        }

        for file_frame in file_chunks {
            let file_id = file_frame.first().copied().unwrap_or(0);
            let file_len = file_frame.len();
            let (forward, mut replies) = self.transfers.accept(&file_frame);
            if forward {
                if let Err(err) = receiver.semantic(self.generation, 2, file_frame) {
                    eprintln!(
                        "[iap-tunnel] semantic file drop gen={:#x} id={file_id} len={file_len}: {err}",
                        self.generation
                    );
                    self.transfers.cancel(file_id);
                    replies.retain(|r| r[0] != file_id);
                    replies.push([file_id, 2]);
                }
            }
            for reply in replies {
                self.engine
                    .send(FILE_TRANSFER_SESSION_ID, reply.to_vec(), now_ms);
            }
        }

        self.tx_buf.extend(self.engine.take_output());
        self.flush_tx()?;

        if dead || self.engine.state() == LinkState::Dead {
            return Ok(false);
        }
        Ok(true)
    }
}

pub struct TunnelServer<A: AuthProvider> {
    next_gen: u32,
    active: Option<ActiveTunnel<A>>,
}

impl<A: AuthProvider> Default for TunnelServer<A> {
    fn default() -> Self {
        Self {
            next_gen: TUNNEL_GEN_BASE,
            active: None,
        }
    }
}

impl<A: AuthProvider> TunnelServer<A> {
    pub fn generation(&self) -> Option<u32> {
        self.active.as_ref().map(|t| t.generation)
    }

    pub fn is_authenticated(&self) -> bool {
        self.active.as_ref().is_some_and(|t| t.authenticated)
    }

    pub fn send_control(&mut self, generation: u32, frame: Vec<u8>, now_ms: u64) -> bool {
        if let Some(t) = self.active.as_mut() {
            if t.generation == generation && t.engine.state() == LinkState::Normal {
                t.send_control(frame, now_ms);
                return true;
            }
        }
        false
    }

    /// 0.8.5-rc4: end the Wi-Fi iAPChannel now (the car stopped its hotspot, so
    /// the phone is off the car Wi-Fi). Same teardown as a socket close.
    pub fn close(&mut self, receiver: &ReceiverWorker, why: &str) -> Option<u32> {
        let t = self.active.take()?;
        let gen_id = t.generation;
        eprintln!("[iap-tunnel] Wi-Fi iAPChannel closed gen={gen_id:#x} ({why})");
        let _ = receiver.tunnel_closed(gen_id);
        Some(gen_id)
    }

    pub fn poll(
        &mut self,
        listener: Option<&TcpListener>,
        now_ms: u64,
        config: &Config,
        auth_factory: &mut impl FnMut() -> A,
        receiver: &ReceiverWorker,
    ) {
        if let Some(listener) = listener {
            loop {
                match listener.accept() {
                    Ok((stream, _)) => {
                        if let Some(old) = self.active.take() {
                            let _ = receiver.tunnel_closed(old.generation);
                        }
                        self.next_gen = self.next_gen.wrapping_add(1);
                        if self.next_gen < TUNNEL_GEN_BASE || self.next_gen >= 0x8000_0000 {
                            self.next_gen = TUNNEL_GEN_BASE + 1;
                        }
                        let gen_id = self.next_gen;
                        eprintln!("[iap-tunnel] Wi-Fi iAPChannel connected gen={gen_id:#x}");
                        self.active = Some(ActiveTunnel::new(
                            gen_id,
                            stream,
                            config.clone(),
                            auth_factory(),
                            now_ms,
                        ));
                    }
                    Err(e) if e.kind() == io::ErrorKind::WouldBlock => break,
                    Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
                    Err(e) => {
                        eprintln!("[iap-tunnel] accept error: {e}");
                        break;
                    }
                }
            }
        }

        if let Some(t) = self.active.as_mut() {
            match t.step(now_ms, receiver) {
                Ok(true) => {}
                Ok(false) => {
                    let gen_id = t.generation;
                    eprintln!("[iap-tunnel] Wi-Fi iAPChannel closed gen={gen_id:#x}");
                    self.active = None;
                    let _ = receiver.tunnel_closed(gen_id);
                }
                Err(e) => {
                    let gen_id = t.generation;
                    eprintln!("[iap-tunnel] Wi-Fi iAPChannel error gen={gen_id:#x}: {e}");
                    self.active = None;
                    let _ = receiver.tunnel_closed(gen_id);
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::control::AuthProvider;
    use crate::receiver_control::{ReceiverControl, ReceiverPhase};
    use std::sync::{Arc, Mutex};
    use std::time::Duration;

    #[derive(Clone, Default)]
    struct MockAuth;
    impl AuthProvider for MockAuth {
        fn certificate(&mut self) -> Result<Vec<u8>, String> {
            Ok(vec![0x30, 0x82, 0x01, 0x00])
        }
        fn sign(&mut self, challenge: &[u8]) -> Result<Vec<u8>, String> {
            Ok(challenge.to_vec())
        }
    }

    #[derive(Clone, Default)]
    struct MockReceiver {
        semantic_in: Arc<Mutex<Vec<(u32, u8, Vec<u8>)>>>,
        outgoing: Arc<Mutex<VecDeque<Vec<u8>>>>,
        peer_names: Arc<Mutex<Vec<String>>>,
    }
    impl ReceiverControl for MockReceiver {
        fn semantic(&mut self, generation: u32, kind: u8, data: &[u8]) -> io::Result<()> {
            self.semantic_in
                .lock()
                .unwrap()
                .push((generation, kind, data.to_vec()));
            Ok(())
        }
        fn semantic_outgoing(&mut self, _generation: u32) -> io::Result<Option<Vec<u8>>> {
            Ok(self.outgoing.lock().unwrap().pop_front())
        }
        fn now_playing(&mut self, _generation: u32, _frame: &[u8]) -> io::Result<()> {
            Ok(())
        }
        fn update_peer_name(&mut self, name: &str) -> io::Result<Option<String>> {
            self.peer_names.lock().unwrap().push(name.to_string());
            Ok(Some("bt:01:02:03:04:05:06".into()))
        }
        fn poll(&mut self) -> io::Result<ReceiverPhase> {
            Ok(ReceiverPhase::Streaming)
        }
        fn start(&mut self, _generation: u32) -> io::Result<()> {
            Ok(())
        }
        fn stop(&mut self, _generation: u32) -> io::Result<()> {
            Ok(())
        }
    }

    fn csm(id: u16, body: &[u8]) -> Vec<u8> {
        let len = (6 + body.len()) as u16;
        let mut out = vec![0x40, 0x40];
        out.extend_from_slice(&len.to_be_bytes());
        out.extend_from_slice(&id.to_be_bytes());
        out.extend_from_slice(body);
        out
    }

    #[test]
    fn wifi_iap_tunnel_authenticates_and_exchanges_rgi_without_bt() {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let addr = listener.local_addr().unwrap();
        listener.set_nonblocking(true).unwrap();

        let mock = MockReceiver::default();
        // Queue a 0x5200 StartRouteGuidanceUpdates from hook side.
        mock.outgoing.lock().unwrap().push_back(csm(0x5200, &[0, 6, 0, 0, 0, 16]));
        let worker = ReceiverWorker::new(mock.clone());
        let cfg = Config {
            name: "CarPlay".into(),
            manufacturer: "Audi".into(),
            model: "MHI2Q".into(),
            serial: "MHI2Q-TEST".into(),
            firmware: "1.0".into(),
            hardware: "MHI2Q".into(),
            bt_mac: [0x2C, 0xDC, 0xAD, 0x56, 0x64, 0x3E],
            ssid: "Audi_MMI_9137".into(),
            passphrase: "password123".into(),
            channel: 1,
            ip_address: "10.173.189.1".into(),
            airplay_port: 5000,
            device_id: "00:05:04:03:02:01".into(),
            pairing_id: Some("TEST-PAIR-ID".into()),
            source_version: "210.81".into(),
            vehicle_engine: iap2_csm::messages::identification::EngineType::Gas,
            language: "en".into(),
            supported_languages: vec!["en".into()],
            vehicle_display_name: "Audi".into(),
            location_motion: false,
            location_rfcomm: false,
            car_name_file: None,
            eap_socket: None,
        };
        let mut server = TunnelServer::<MockAuth>::default();

        // Phone side connects through iap_channel.c loopback relay.
        let mut phone_sock = TcpStream::connect(addr).unwrap();
        phone_sock.set_nonblocking(true).unwrap();
        let mut phone_link = LinkEngine::new(LinkConfig {
            max_outgoing: 4,
            control_version: 2,
            zero_ack: true,
            ..LinkConfig::default()
        });
        phone_link.start(false, 0);

        let mut phone_csm = CsmReader::default();
        let mut sent_req_ident = false;
        let mut sent_auth_req = false;
        let mut sent_auth_ok = false;
        let mut sent_rgi_5201 = false;
        let mut phone_saw_5200 = false;
        let mut phone_saw_4157 = false;
        let mut phone_saw_4170 = false;
        let mut phone_saw_ae00 = false;

        for tick in 0..120u64 {
            let now = tick * 20;
            server.poll(Some(&listener), now, &cfg, &mut || MockAuth, &worker);
            while let Some((gen_id, frame)) = worker.try_outgoing() {
                server.send_control(gen_id, frame, now);
            }

            let mut buf = [0u8; 4096];
            while let Ok(n) = phone_sock.read(&mut buf) {
                if n == 0 {
                    break;
                }
                phone_link.feed(&buf[..n], now);
            }
            phone_link.advance_time(now);

            while let Some(ev) = phone_link.poll_event() {
                if let Event::Control(bytes) = ev {
                    for f in phone_csm.push(&bytes).unwrap() {
                        match message_id(&f).unwrap() {
                            0x1D01 => {
                                phone_link.send(CONTROL_SESSION_ID, csm(0x1D02, &[]), now);
                                if !sent_auth_req {
                                    sent_auth_req = true;
                                    phone_link.send(CONTROL_SESSION_ID, csm(0xAA00, &[]), now);
                                }
                            }
                            0xAA01 if !sent_auth_ok => {
                                sent_auth_ok = true;
                                phone_link.send(CONTROL_SESSION_ID, csm(0xAA05, &[]), now);
                                phone_link.send(
                                    CONTROL_SESSION_ID,
                                    crate::device_name::frame("Luka's iPhone\0".as_bytes()),
                                    now,
                                );
                            }
                            0x4157 => {
                                phone_saw_4157 = true;
                                phone_link.send(CONTROL_SESSION_ID, csm(0x4158, &[0, 5, 0, 0, 4]), now);
                            }
                            0x4170 => {
                                phone_saw_4170 = true;
                                phone_link.send(CONTROL_SESSION_ID, csm(0x4171, &[0, 5, 0, 0, 1]), now);
                            }
                            0xAE00 => {
                                phone_saw_ae00 = true;
                                phone_link.send(CONTROL_SESSION_ID, csm(0xAE01, &[0, 6, 0, 6, 0, 88]), now);
                            }
                            0x5200 => {
                                phone_saw_5200 = true;
                                if !sent_rgi_5201 {
                                    sent_rgi_5201 = true;
                                    phone_link.send(
                                        CONTROL_SESSION_ID,
                                        csm(0x5201, &[0, 6, 0, 0, 0, 16, 0, 5, 0, 1, 1]),
                                        now,
                                    );
                                }
                            }
                            _ => {}
                        }
                    }
                }
            }
            if phone_link.state() == LinkState::Normal && !sent_req_ident {
                sent_req_ident = true;
                phone_link.send(CONTROL_SESSION_ID, csm(0x1D00, &[]), now);
            }
            let out = phone_link.take_output();
            if !out.is_empty() {
                phone_sock.write_all(&out).unwrap();
            }
            let sem_ids: Vec<u16> = mock
                .semantic_in
                .lock()
                .unwrap()
                .iter()
                .filter(|(_, k, _)| *k == 1)
                .filter_map(|(_, _, d)| message_id(d).ok())
                .collect();
            if phone_saw_5200
                && phone_saw_4157
                && phone_saw_4170
                && phone_saw_ae00
                && !mock.peer_names.lock().unwrap().is_empty()
                && sem_ids.contains(&0x5201)
                && sem_ids.contains(&0x4158)
                && sem_ids.contains(&0x4171)
                && sem_ids.contains(&0xAE01)
            {
                break;
            }
            std::thread::sleep(Duration::from_millis(10));
        }

        assert!(phone_saw_5200, "phone never received 0x5200 over Wi-Fi iAPChannel");
        assert!(phone_saw_4157, "phone never received 0x4157 StartCommunicationsUpdates");
        assert!(phone_saw_4170, "phone never received 0x4170 StartListUpdates");
        assert!(phone_saw_ae00, "phone never received 0xAE00 StartPowerUpdates");
        assert_eq!(
            mock.peer_names.lock().unwrap().as_slice(),
            ["Luka's iPhone"]
        );
        assert_eq!(
            worker.try_renamed_peer(),
            Some(("bt:01:02:03:04:05:06".into(), "Luka's iPhone".into()))
        );
        let received = mock.semantic_in.lock().unwrap();
        for want in [0x5201u16, 0x4158, 0x4171, 0xAE01] {
            assert!(
                received
                    .iter()
                    .any(|(g, k, d)| *g >= TUNNEL_GEN_BASE && *k == 1 && message_id(d).ok() == Some(want)),
                "hook never received {want:#06x} over Wi-Fi iAPChannel"
            );
        }
    }

    fn tunnel_config(eap_socket: Option<String>, car_name_file: Option<String>) -> Config {
        Config {
            name: "Porsche".into(),
            manufacturer: "Porsche".into(),
            model: "MHI2Q".into(),
            serial: "MHI2Q-TEST".into(),
            firmware: "1.0".into(),
            hardware: "MHI2Q".into(),
            bt_mac: [0x02, 0, 0, 0, 0, 1],
            ssid: "Test_AP".into(),
            passphrase: "password123".into(),
            channel: 1,
            ip_address: "10.173.189.1".into(),
            airplay_port: 5000,
            device_id: "00:05:04:03:02:01".into(),
            pairing_id: Some("TEST-PAIR-ID".into()),
            source_version: "210.81".into(),
            vehicle_engine: iap2_csm::messages::identification::EngineType::Gas,
            language: "en".into(),
            supported_languages: vec!["en".into()],
            vehicle_display_name: "Porsche".into(),
            location_motion: true,
            location_rfcomm: false,
            car_name_file,
            eap_socket,
        }
    }

    struct Phone {
        sock: TcpStream,
        link: LinkEngine,
        csm: CsmReader,
        identified: bool,
        auth_ok: bool,
        identification: Option<Vec<u8>>,
        ea_in: Vec<(u16, Vec<u8>)>,
        controls: Vec<Vec<u8>>,
    }

    impl Phone {
        fn connect(addr: std::net::SocketAddr) -> Self {
            let sock = TcpStream::connect(addr).unwrap();
            sock.set_nonblocking(true).unwrap();
            let mut link = LinkEngine::new(LinkConfig {
                max_outgoing: 4,
                control_version: 2,
                zero_ack: true,
                ..LinkConfig::default()
            });
            link.start(false, 0);
            Self {
                sock, link, csm: CsmReader::default(), identified: false, auth_ok: false,
                identification: None, ea_in: Vec::new(), controls: Vec::new(),
            }
        }

        fn tick(&mut self, now: u64) {
            let mut buf = [0u8; 4096];
            while let Ok(n) = self.sock.read(&mut buf) {
                if n == 0 {
                    break;
                }
                self.link.feed(&buf[..n], now);
            }
            self.link.advance_time(now);
            while let Some(ev) = self.link.poll_event() {
                match ev {
                    Event::Control(bytes) => {
                        for f in self.csm.push(&bytes).unwrap() {
                            match message_id(&f).unwrap() {
                                0x1D01 => {
                                    self.identification = Some(f.clone());
                                    self.link.send(CONTROL_SESSION_ID, csm(0x1D02, &[]), now);
                                    self.link.send(CONTROL_SESSION_ID, csm(0xAA00, &[]), now);
                                }
                                0xAA01 if !self.auth_ok => {
                                    self.auth_ok = true;
                                    self.link.send(CONTROL_SESSION_ID, csm(0xAA05, &[]), now);
                                }
                                _ => self.controls.push(f),
                            }
                        }
                    }
                    Event::Ea { stream_id, data } => self.ea_in.push((stream_id, data)),
                    _ => {}
                }
            }
            if self.link.state() == LinkState::Normal && !self.identified {
                self.identified = true;
                self.link.send(CONTROL_SESSION_ID, csm(0x1D00, &[]), now);
            }
            let out = self.link.take_output();
            if !out.is_empty() {
                self.sock.write_all(&out).unwrap();
            }
        }
    }

    fn temp_path(name: &str) -> std::path::PathBuf {
        let dir = std::env::temp_dir().join(format!("pcm4-a21-{}-{name}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        dir
    }

    fn contains(hay: &[u8], needle: &[u8]) -> bool {
        hay.windows(needle.len()).any(|w| w == needle)
    }

    #[test]
    fn wifi_tunnel_relays_ea_session_to_vdata_socket() {
        use iap2_csm::CsmMessage;
        use iap2_csm::messages::eap::*;
        use std::os::unix::net::UnixListener;
        let dir = temp_path("ea");
        let sock_path = dir.join("vdata.sock");
        let unix = UnixListener::bind(&sock_path).unwrap();
        unix.set_nonblocking(true).unwrap();
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let addr = listener.local_addr().unwrap();
        listener.set_nonblocking(true).unwrap();
        let worker = ReceiverWorker::new(MockReceiver::default());
        let cfg = tunnel_config(Some(sock_path.to_str().unwrap().into()), None);
        let mut server = TunnelServer::<MockAuth>::default();
        let mut phone = Phone::connect(addr);
        let mut sent_start = false;
        let mut app: Option<UnixStream> = None;
        let mut app_got = Vec::new();
        let mut replied = false;
        let mut closed_by_server = false;
        for tick in 0..300u64 {
            let now = tick * 20;
            server.poll(Some(&listener), now, &cfg, &mut || MockAuth, &worker);
            while let Some((gen_id, frame)) = worker.try_outgoing() {
                server.send_control(gen_id, frame, now);
            }
            phone.tick(now);
            if phone.auth_ok && !sent_start && server.is_authenticated() {
                sent_start = true;
                let start = StartExternalAccessoryProtocolSession { protocol_id: 1, session_id: 7 };
                phone.link.send(CONTROL_SESSION_ID, start.encode(), now);
                phone.link.send_ea(7, b"PV-hello", now);
                // A protocol id we never offered is ignored.
                let other = StartExternalAccessoryProtocolSession { protocol_id: 9, session_id: 8 };
                phone.link.send(CONTROL_SESSION_ID, other.encode(), now);
            }
            if app.is_none() {
                if let Ok((s, _)) = unix.accept() {
                    s.set_nonblocking(true).unwrap();
                    app = Some(s);
                }
            }
            if let Some(s) = app.as_mut() {
                let mut buf = [0u8; 256];
                if let Ok(n) = s.read(&mut buf) {
                    app_got.extend_from_slice(&buf[..n]);
                }
                if app_got.ends_with(b"PV-hello") && !replied {
                    replied = true;
                    s.write_all(b"PV-reply").unwrap();
                }
            }
            if replied && phone.ea_in.iter().any(|(id, d)| *id == 7 && d == b"PV-reply") && app.is_some() && !closed_by_server {
                closed_by_server = true;
                app = None; // pcm4-vdata closes: the phone gets Status Close
            }
            if closed_by_server
                && phone.controls.iter().any(|f| message_id(f).ok() == Some(0xEA03))
            {
                break;
            }
            let out = phone.link.take_output();
            if !out.is_empty() {
                phone.sock.write_all(&out).unwrap();
            }
            std::thread::sleep(Duration::from_millis(5));
        }
        let ident = phone.identification.clone().expect("no identification");
        assert!(contains(&ident, b"local.pcm4.vdata"), "EA protocol not offered");
        let identity = iap2_csm::messages::identification::IdentificationInformation::decode(&ident).unwrap();
        assert_eq!(identity.supported_external_accessory_protocol.len(), 1);
        assert!(identity.messages_received_from_accessory.chunks(2).any(|c| c == [0xEA, 0x00]));
        assert!(identity.messages_sent_by_accessory.chunks(2).any(|c| c == [0xEA, 0x03]));
        assert_eq!(app_got, b"PV-hello");
        assert!(phone.ea_in.iter().any(|(id, d)| *id == 7 && d == b"PV-reply"));
        let status: Vec<_> = phone.controls.iter()
            .filter(|f| message_id(f).ok() == Some(0xEA03))
            .map(|f| StatusExternalAccessoryProtocolSession::decode(f).unwrap())
            .collect();
        assert_eq!(status.len(), 1, "only session 7 is closed, session 8 was ignored");
        assert_eq!(status[0].session_id, 7);
        assert_eq!(status[0].status, SessionStatus::Close);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn hotspot_stop_closes_the_authenticated_tunnel_once() {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let addr = listener.local_addr().unwrap();
        listener.set_nonblocking(true).unwrap();
        let worker = ReceiverWorker::new(MockReceiver::default());
        let cfg = tunnel_config(None, None);
        let mut server = TunnelServer::<MockAuth>::default();
        assert_eq!(server.close(&worker, "no tunnel"), None);
        let mut phone = Phone::connect(addr);
        for tick in 0..300u64 {
            let now = tick * 20;
            server.poll(Some(&listener), now, &cfg, &mut || MockAuth, &worker);
            while let Some((gen_id, frame)) = worker.try_outgoing() {
                server.send_control(gen_id, frame, now);
            }
            phone.tick(now);
            if server.is_authenticated() {
                break;
            }
            std::thread::sleep(Duration::from_millis(5));
        }
        assert!(server.is_authenticated(), "tunnel never authenticated");
        let generation = server.generation().expect("no generation");
        assert_eq!(server.close(&worker, "hotspot stopped"), Some(generation));
        assert_eq!(server.generation(), None);
        assert!(!server.is_authenticated());
        assert_eq!(server.close(&worker, "again"), None, "a second close is a no-op");
        // The phone's socket sees the car end the channel.
        let mut eof = false;
        let mut buf = [0u8; 4096];
        for _ in 0..200 {
            match phone.sock.read(&mut buf) {
                Ok(0) => {
                    eof = true;
                    break;
                }
                Ok(_) => {}
                Err(e) if e.kind() == io::ErrorKind::WouldBlock => {
                    std::thread::sleep(Duration::from_millis(5))
                }
                Err(_) => {
                    eof = true;
                    break;
                }
            }
        }
        assert!(eof, "phone socket still open");
    }

    #[test]
    fn wifi_tunnel_closes_ea_session_without_vdata_and_omits_ea_when_unconfigured() {
        use iap2_csm::CsmMessage;
        use iap2_csm::messages::eap::*;
        let dir = temp_path("ea-missing");
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let addr = listener.local_addr().unwrap();
        listener.set_nonblocking(true).unwrap();
        let worker = ReceiverWorker::new(MockReceiver::default());
        let cfg = tunnel_config(Some(dir.join("absent.sock").to_str().unwrap().into()), None);
        let mut server = TunnelServer::<MockAuth>::default();
        let mut phone = Phone::connect(addr);
        let mut sent = false;
        for tick in 0..300u64 {
            let now = tick * 20;
            server.poll(Some(&listener), now, &cfg, &mut || MockAuth, &worker);
            while let Some((gen_id, frame)) = worker.try_outgoing() {
                server.send_control(gen_id, frame, now);
            }
            phone.tick(now);
            if phone.auth_ok && !sent && server.is_authenticated() {
                sent = true;
                let start = StartExternalAccessoryProtocolSession { protocol_id: 1, session_id: 3 };
                phone.link.send(CONTROL_SESSION_ID, start.encode(), now);
                let out = phone.link.take_output();
                phone.sock.write_all(&out).unwrap();
            }
            if phone.controls.iter().any(|f| message_id(f).ok() == Some(0xEA03)) {
                break;
            }
            std::thread::sleep(Duration::from_millis(5));
        }
        let f = phone.controls.iter().find(|f| message_id(f).ok() == Some(0xEA03)).expect("no status");
        let status = StatusExternalAccessoryProtocolSession::decode(f).unwrap();
        assert_eq!((status.session_id, status.status), (3, SessionStatus::Close));

        // Without CP_EAP_SOCKET the identification is unchanged: no EA protocol, no EA ids.
        let plain = ControlMachine::new_for_tunnel(tunnel_config(None, None), MockAuth);
        let with = ControlMachine::new_for_tunnel(tunnel_config(Some("/tmp/x.sock".into()), None), MockAuth);
        assert!(!plain.offers_eap() && with.offers_eap());
        let rfcomm = ControlMachine::new(tunnel_config(Some("/tmp/x.sock".into()), None), MockAuth);
        assert!(!rfcomm.offers_eap(), "EA is offered on the Wi-Fi tunnel only");
        let _ = std::fs::remove_dir_all(&dir);
    }
}
