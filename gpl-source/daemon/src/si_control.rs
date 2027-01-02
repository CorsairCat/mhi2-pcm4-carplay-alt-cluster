//! SI-owned receiver admission. SI is authoritative for device/child lifetime;
//! the existing receiver bridge is authoritative for AirPlay readiness and pi.
use crate::receiver_control::{
    LoopbackReceiverControl, PeerIdentity, ReceiverControl, ReceiverPhase,
};
use std::io::{self, Read, Write};
use std::os::unix::net::UnixStream;
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

const SIZE: usize = 192;
const HELLO: u8 = 1;
const SNAPSHOT: u8 = 2;
const UPSERT: u8 = 3;
const ACTIVATE: u8 = 4;
const CANCEL: u8 = 5;
const REMOVE: u8 = 6;
const SET_POLICY: u8 = 9;
const CLEAR_REFUSAL: u8 = 11;
const FORGET_PEER: u8 = 12;

#[derive(Debug, Clone, Copy)]
struct Reply {
    epoch: u64,
    result: u32,
    device: u32,
    session: u32,
    app: i32,
    state: i32,
    active_device: u32,
    child: u32,
    /// Word 60: bit 0 phone present, bit 1 wired CarPlay active, bits 2..7
    /// manual-connect counter from HMI taps, bits 8..31 SI's wired-release
    /// counter. An SI without the counters sends zero.
    wired_active: bool,
    manual_connect: u32,
    wired_release: u32,
}
const WIRED_ACTIVE: u32 = 2;
const MANUAL_CONNECT_SHIFT: u32 = 2;
const MANUAL_CONNECT_MASK: u32 = 0x3F;
fn word(bytes: &[u8], offset: usize) -> u32 {
    u32::from_le_bytes(bytes[offset..offset + 4].try_into().unwrap())
}
fn put(bytes: &mut [u8], offset: usize, value: u32) {
    bytes[offset..offset + 4].copy_from_slice(&value.to_le_bytes());
}
/// 0.8.0-rc2: why SI refused a START. Carried as the payload of a
/// PermissionDenied error so the bridge loop can put the phone in
/// Rejected with the reason (refusal_of).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum SiRefusal {
    /// Result 7: wireless CarPlay or automatic connection is off.
    PolicyOff,
    /// Result 9: declined on the PCM popup (or disconnected by hand) this drive.
    RejectedThisDrive,
    /// Result 10: declined on the PCM popup with "remember".
    RejectedSaved,
}

impl std::fmt::Display for SiRefusal {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.write_str(match self {
            SiRefusal::PolicyOff => "SI policy denied (wireless or automatic connection off)",
            SiRefusal::RejectedThisDrive => "SI: phone rejected on the PCM this drive",
            SiRefusal::RejectedSaved => "SI: phone rejected on the PCM (saved)",
        })
    }
}

impl std::error::Error for SiRefusal {}

impl From<SiRefusal> for io::Error {
    fn from(refusal: SiRefusal) -> Self {
        io::Error::new(io::ErrorKind::PermissionDenied, refusal)
    }
}

/// The error for a non-zero SI result.
fn result_error(operation: u8, result: u32) -> io::Error {
    match result {
        3 | 6 => io::Error::new(io::ErrorKind::WouldBlock, "SI busy"),
        2 => invalid("stale SI session/link/daemon epoch"),
        // 0.8.0-rc2: the stock SI did not make the phone active after the
        // connect call. A failed attempt, retried like SI busy.
        8 => io::Error::new(io::ErrorKind::WouldBlock, "SI did not take the connect"),
        7 => SiRefusal::PolicyOff.into(),
        9 => SiRefusal::RejectedThisDrive.into(),
        10 => SiRefusal::RejectedSaved.into(),
        _ => io::Error::other(format!("SI operation {operation} rejected: {result}")),
    }
}

/// The refusal inside a START error, if SI refused it.
pub fn refusal_of(error: &io::Error) -> Option<SiRefusal> {
    error.get_ref()?.downcast_ref::<SiRefusal>().copied()
}

fn invalid(message: &str) -> io::Error {
    io::Error::new(io::ErrorKind::InvalidData, message)
}
fn field(out: &mut [u8], value: &str) -> io::Result<()> {
    if value.is_empty() || value.len() >= out.len() || value.chars().any(char::is_control) {
        return Err(invalid("invalid SI text field"));
    }
    out[..value.len()].copy_from_slice(value.as_bytes());
    Ok(())
}
fn encode(
    operation: u8,
    flags: u8,
    request: u32,
    epoch: u64,
    daemon: u32,
    link: u32,
    session: u32,
    peer: &PeerIdentity,
) -> io::Result<[u8; SIZE]> {
    let mut bytes = [0; SIZE];
    bytes[..4].copy_from_slice(b"SIW2");
    bytes[4] = 2;
    bytes[5] = operation;
    bytes[6] = flags;
    put(&mut bytes, 8, SIZE as u32);
    put(&mut bytes, 12, request);
    bytes[16..24].copy_from_slice(&epoch.to_le_bytes());
    put(&mut bytes, 24, daemon);
    put(&mut bytes, 28, link);
    put(&mut bytes, 160, session);
    if !peer
        .key
        .bytes()
        .all(|b| b.is_ascii_alphanumeric() || b":-_".contains(&b))
    {
        return Err(invalid("invalid SI phone key"));
    }
    field(&mut bytes[32..64], &peer.key)?;
    field(&mut bytes[64..160], &peer.name)?;
    Ok(bytes)
}
fn decode(bytes: &[u8; SIZE], operation: u8, request: u32) -> io::Result<Reply> {
    if &bytes[..4] != b"SIR2"
        || bytes[4] != 2
        || bytes[5] != operation
        || bytes[6..8] != [0, 0]
        || word(bytes, 8) != SIZE as u32
        || word(bytes, 12) != request
        || bytes[24..32]
            .iter()
            .chain(bytes[64..].iter())
            .any(|&b| b != 0)
    {
        return Err(invalid("invalid SI response envelope"));
    }
    Ok(Reply {
        epoch: u64::from_le_bytes(bytes[16..24].try_into().unwrap()),
        result: word(bytes, 32),
        device: word(bytes, 36),
        session: word(bytes, 40),
        app: word(bytes, 44) as i32,
        state: word(bytes, 48) as i32,
        active_device: word(bytes, 52),
        child: word(bytes, 56),
        wired_active: word(bytes, 60) & WIRED_ACTIVE != 0,
        manual_connect: (word(bytes, 60) >> MANUAL_CONNECT_SHIFT) & MANUAL_CONNECT_MASK,
        wired_release: word(bytes, 60) >> 8,
    })
}

/// Edge detector over SI's wired-release and manual-connect counters. Both
/// belong to one SI epoch: the first reply of an epoch is only a baseline, so
/// neither a daemon start nor an SI restart triggers a spurious edge.
#[derive(Debug, Default)]
struct WiredWatch {
    epoch: u64,
    counter: u32,
    wired_active: bool,
    pending: Option<u32>,
    manual_counter: u32,
    manual_pending: Option<u32>,
    release_time: Option<Instant>,
}
impl WiredWatch {
    fn observe(&mut self, reply: &Reply) {
        self.wired_active = reply.wired_active;
        if reply.wired_active || self.epoch != reply.epoch || self.manual_counter != reply.manual_connect {
            self.release_time = None;
        } else if self.counter != reply.wired_release && crate::jp_devices::ENABLED {
            self.release_time = Some(Instant::now());
        }
        if self.epoch != reply.epoch {
            self.epoch = reply.epoch;
            self.counter = reply.wired_release;
            self.pending = None;
            self.manual_counter = reply.manual_connect;
            self.manual_pending = None;
        } else {
            if self.counter != reply.wired_release {
                self.counter = reply.wired_release;
                self.pending = Some(reply.wired_release);
            }
            if self.manual_counter != reply.manual_connect {
                self.manual_counter = reply.manual_connect;
                self.manual_pending = Some(reply.manual_connect);
            }
        }
    }
}

/// A key no phone can have: SNAPSHOT for it reads SI state and touches no
/// phone record or admission freshness.
fn watch_identity() -> PeerIdentity {
    PeerIdentity {
        key: "wired-release-watch".into(),
        name: "watch".into(),
    }
}
const WATCH_DEADLINE: Duration = Duration::from_secs(1);

#[derive(Clone)]
struct Client {
    path: PathBuf,
    daemon: u32,
    serial: Arc<Mutex<u32>>,
    wired: Arc<Mutex<WiredWatch>>,
}
impl Client {
    fn new(path: PathBuf) -> io::Result<Self> {
        if !path.is_absolute() || path.as_os_str().len() > 100 {
            return Err(invalid(
                "SI endpoint must be an absolute local socket path of at most 100 bytes",
            ));
        }
        let mut random = [0; 4];
        std::fs::File::open("/dev/urandom")
            .map_err(|e| io::Error::new(e.kind(), format!("SI epoch random open: {e}")))?
            .read_exact(&mut random)
            .map_err(|e| io::Error::new(e.kind(), format!("SI epoch random read: {e}")))?;
        let daemon = u32::from_ne_bytes(random).max(1);
        Ok(Self {
            path,
            daemon,
            serial: Arc::new(Mutex::new(0)),
            wired: Arc::new(Mutex::new(WiredWatch::default())),
        })
    }
    fn call(
        &self,
        operation: u8,
        epoch: u64,
        link: u32,
        session: u32,
        peer: &PeerIdentity,
    ) -> io::Result<Reply> {
        self.call_within(operation, epoch, link, session, peer, Duration::from_secs(5))
    }
    fn call_within(
        &self,
        operation: u8,
        epoch: u64,
        link: u32,
        session: u32,
        peer: &PeerIdentity,
        budget: Duration,
    ) -> io::Result<Reply> {
        self.call_within_flags(operation, 0, epoch, link, session, peer, budget)
    }
    fn call_within_flags(
        &self,
        operation: u8,
        flags: u8,
        epoch: u64,
        link: u32,
        session: u32,
        peer: &PeerIdentity,
        budget: Duration,
    ) -> io::Result<Reply> {
        let request = {
            let mut counter = self
                .serial
                .lock()
                .map_err(|_| invalid("SI request ledger poisoned"))?;
            *counter = counter
                .checked_add(1)
                .ok_or_else(|| invalid("SI request sequence exhausted"))?;
            *counter
        };
        let bytes = encode(
            operation,
            flags,
            request,
            epoch,
            self.daemon,
            link,
            session,
            peer,
        )?;
        let deadline = Instant::now() + budget;
        loop {
            let exchange = (|| -> io::Result<[u8; SIZE]> {
                let mut stream = UnixStream::connect(&self.path)?;
                let remaining = deadline.saturating_duration_since(Instant::now());
                if remaining.is_zero() {
                    return Err(io::Error::new(
                        io::ErrorKind::TimedOut,
                        "SI request deadline",
                    ));
                }
                stream.set_write_timeout(Some(remaining.min(Duration::from_secs(2))))?;
                stream.write_all(&bytes)?;
                let mut response = [0; SIZE];
                let mut received = 0;
                while received < SIZE {
                    let remaining = deadline.saturating_duration_since(Instant::now());
                    if remaining.is_zero() {
                        return Err(io::Error::new(io::ErrorKind::TimedOut, "SI request deadline"));
                    }
                    stream.set_read_timeout(Some(remaining.min(Duration::from_secs(2))))?;
                    match stream.read(&mut response[received..]) {
                        Ok(0) => return Err(io::ErrorKind::UnexpectedEof.into()),
                        Ok(count) => received += count,
                        Err(error) if error.kind() == io::ErrorKind::Interrupted => continue,
                        Err(error) => return Err(error),
                    }
                }
                Ok(response)
            })();
            let response = match exchange {
                Ok(response) => response,
                Err(error)
                    if Instant::now() < deadline
                        && matches!(
                            error.kind(),
                            io::ErrorKind::TimedOut
                                | io::ErrorKind::WouldBlock
                                | io::ErrorKind::UnexpectedEof
                                | io::ErrorKind::ConnectionReset
                                | io::ErrorKind::BrokenPipe
                        ) =>
                {
                    // Unknown outcome: retry the exact request ID/payload.
                    // SI's retained result prevents a second native action.
                    std::thread::sleep(Duration::from_millis(20));
                    continue;
                }
                Err(error) => return Err(error),
            };
            let reply = decode(&response, operation, request)?;
            if reply.epoch == 0 {
                return Err(invalid("empty SI epoch"));
            }
            if operation != HELLO && reply.epoch != epoch {
                return Err(io::Error::new(
                    io::ErrorKind::ConnectionAborted,
                    "SI restarted during request",
                ));
            }
            match reply.result {
                0 => {
                    if let Ok(mut wired) = self.wired.lock() {
                        wired.observe(&reply);
                    }
                    return Ok(reply);
                }
                6 if Instant::now() < deadline => std::thread::sleep(Duration::from_millis(20)),
                result => return Err(result_error(operation, result)),
            }
        }
    }
}
#[derive(Clone)]
struct Binding {
    peer: PeerIdentity,
    epoch: u64,
    /// Monotonic SI-side link ID for this daemon epoch (never poisoned by high
    /// synthetic recovery generations when RFCOMM reconnects with low IDs).
    link: u32,
    /// Caller-side generation (RFCOMM or synthetic) for stop/identity validation.
    caller_link: u32,
    session: u32,
    device: u32,
    child: u32,
    draining: bool,
    /// True after SI watchdog/auto-reconnect replaced `child` with a fresh
    /// unstarted `dio_manager` that has not yet received `OP_START`.
    awaiting_restart_start: bool,
    ready_at: Instant,
}
#[derive(Clone)]
struct PostUsb {
    release:u32,
    manual:u32,
    since:Option<Instant>,
}

// Action 2 starts a continuous wait after HTTP success. Action 4 abandons
// the fast path, 5 asks the existing idle-only cancellation path to recheck.
#[inline(never)]
extern "C" fn jp20_idle_action(g:u32, http:u32, owner:u32, age:u32)->u32 {
    if g<=0x8000_0000 {return 4;}
    if age==u32::MAX {
        if g==http && g==owner {2} else {0}
    } else if g!=http || g!=owner {4}
    else if age>=12000 {5} else {0}
}
impl PostUsb {
    fn check(&mut self,now:Instant,g:u32,unchanged:bool,http:u32,owner:u32)->u32 {
        if !unchanged {return 4;}
        let age=self.since.map_or(u32::MAX,|t|now.saturating_duration_since(t)
            .as_millis().min((u32::MAX-1) as u128) as u32);
        let action=jp20_idle_action(g,http,owner,age);
        if action==2 {self.since=Some(now);}
        action
    }
}
#[test]
fn jp20_accepted_usb_wait_is_continuous_and_owned() {
    let g=0x8000_0001;
    let mut p=PostUsb{release:3,manual:4,since:None};
    let now=Instant::now();
    assert_eq!(p.check(now,g,true,0,g),0);
    assert_eq!(p.check(now,g,true,g,0),0);
    assert_eq!(p.check(now,g,true,g,g),2);
    assert_eq!(p.check(now+Duration::from_millis(11999),g,true,g,g),0);
    let due=now+Duration::from_secs(12);
    assert_eq!(p.check(due,g,false,g,g),4);
    assert_eq!(p.check(due,g,true,g,g+1),4);
    assert_eq!(p.check(due,g,true,g+1,g),4);
    assert_eq!(p.check(due,g,true,g,g),5);
    assert_eq!(jp20_idle_action(1,1,1,13000),4);
}
/// A watchdog may replace the first child, but admission cannot follow a crash loop.
#[derive(Default)]
struct AdmissionChild {
    pid: u32,
    replaced: bool,
}

impl AdmissionChild {
    fn observe(&mut self, pid: u32) -> io::Result<Option<u32>> {
        if pid == 0 || pid == self.pid {
            return Ok(None);
        }
        if pid == 1 || (self.pid != 0 && self.replaced) {
            return Err(invalid("SI receiver changed again during admission"));
        }
        let previous = self.pid;
        self.pid = pid;
        if previous != 0 {
            self.replaced = true;
        }
        Ok(Some(previous))
    }
}

const RESTART_IDLE_WAIT: Duration = Duration::from_secs(12);
const OWNERSHIP_WAIT: Duration = Duration::from_secs(2);
const CLEANUP_RETRY: Duration = Duration::from_secs(4);
/// Native SI still owns the session but the receiver already exited (A9:
/// app=0, state 18 for minutes). Re-cancelling every 4 s can restart a slow
/// native stop, so back off up to this bound.
const CLEANUP_RETRY_MAX: Duration = Duration::from_secs(32);

/// Delay before the next CANCEL/REMOVE reissue: CLEANUP_RETRY while the old
/// receiver lives or SI respawned one, doubling per reissue once it is gone.
fn cleanup_retry_delay(reissues: u32, receiver_alive: bool) -> Duration {
    if receiver_alive {
        return CLEANUP_RETRY;
    }
    CLEANUP_RETRY
        .saturating_mul(1u32 << reissues.min(3))
        .min(CLEANUP_RETRY_MAX)
}
/// SI and the DIO owner lock already enforce a single receiver. When SI
/// reports global idle but kill(pid, 0) keeps answering (an unreaped zombie
/// or EPERM), trust SI after this bound instead of draining forever (A7/A8).
const IDLE_LIVE_PID_BOUND: Duration = Duration::from_secs(10);

// The JP trace can retain a dead receiver in state 11 for minutes.
// Never equate an error, a different child or this state alone with idle.
fn jp_stale(state: &Reply, child: u32, device: u32, alive: bool, retries: u32) -> bool {
    !state.wired_active && state.app == 0 && state.state == 11 &&
        state.active_device == device && device != 0 && state.child == child &&
        (2..=i32::MAX as u32).contains(&child) && !alive && retries >= 2
}
fn jp_idle(state: &Reply, epoch: u64) -> bool {
    state.epoch == epoch && state.app == -1 && state.child == 0 && !state.wired_active
}

fn pid_alive(pid: u32) -> bool {
    unsafe extern "C" { fn kill(pid: i32, signal: i32) -> i32; }
    const ESRCH: i32 = 3; // QNX 6.5 and the Unix test hosts.
    pid > 1 && pid <= i32::MAX as u32 && (unsafe { kill(pid as i32, 0) } == 0
        || io::Error::last_os_error().raw_os_error() != Some(ESRCH))
}
fn startup_wait(value:Option<&str>)->io::Result<Duration> {
    let milliseconds=match value {
        None=>12_000,
        Some(v) if !v.is_empty()&&v.bytes().all(|b|b.is_ascii_digit())=>
            v.parse::<u64>().map_err(|_|invalid("invalid SI startup wait"))?,
        _=>return Err(invalid("invalid SI startup wait")),
    };
    if !(1000..=60_000).contains(&milliseconds){return Err(invalid("SI startup wait outside 1000..60000 ms"));}
    Ok(Duration::from_millis(milliseconds))
}
// Only an eligible RFCOMM admission may reserve the JP map. Never retry a
// crashed/replaced child. A verified live idle stop can return it once.
#[derive(Clone,Default)]
struct MapTrial {
    since: Option<Instant>,
    check_at: Option<Instant>,
    grant: Option<(u64,u32)>,
    returned: bool,
}

impl MapTrial {
    fn enabled() -> bool { cfg!(target_os="nto") && crate::jp_devices::ENABLED }
    fn root() -> &'static Path { Path::new(crate::jp_devices::RAM) }
    fn tick(&mut self, dir: &Path, now: Instant) {
        if self.check_at.is_some_and(|t| now<t) { return; }
        self.check_at=Some(now+Duration::from_secs(1));
        let arm=dir.join("jp8-map.once");
        let held=dir.join("jp14-map.hold");
        if !arm.is_file() && !held.is_file() {
            self.since=None;
            self.grant=None;
            self.returned=false;
            return;
        }
        let since=*self.since.get_or_insert(now);
        if now.saturating_duration_since(since)>=Duration::from_secs(180) {
            for f in [arm,held,dir.join("jp14-map.go")] { let _=std::fs::remove_file(f); }
            self.grant=None;
            eprintln!("[JP14] map expired");
        }
    }
    fn offer(&mut self, dir:&Path, epoch:u64, link:u32, generation:u32) {
        let grant=dir.join("jp14-map.go");
        let _=std::fs::remove_file(&grant);
        self.grant=None;
        self.check_at=None;
        self.tick(dir, Instant::now());
        if !dir.join("jp8-map.once").is_file() { return; }
        if generation>=0x8000_0001 || generation==0 {
            eprintln!("[JP14] map deferred gen={generation}");
            return;
        }
        let tmp=dir.join("jp14-map.new");
        if std::fs::write(&tmp,format!("{epoch:x}.{link}\n"))
            .and_then(|_|std::fs::rename(&tmp,&grant)).is_ok() {
            self.grant=Some((epoch,link));
            eprintln!("[JP14] map granted gen={generation}");
        }
    }
    fn finish(&mut self, dir:&Path, epoch:u64, link:u32, session:u32, clean_idle:bool) {
        if self.grant!=Some((epoch,link)) {return;}
        let held=dir.join("jp14-map.hold");
        let marker=dir.join("jp10-map.attempt");
        let expected=format!("{epoch:x}.{session}");
        if std::fs::read_to_string(marker).ok().as_deref().map(str::trim)!=Some(expected.as_str()) ||
            !held.is_file() {return;}
        self.grant=None;
        if clean_idle && !self.returned && !dir.join("jp8-map.once").exists()
            && self.since.is_some_and(|t| t.elapsed()<Duration::from_secs(180))
            && std::fs::rename(&held,dir.join("jp8-map.once")).is_ok() {
            self.returned=true;
            eprintln!("[JP14] map returned session={session}");
        } else {
            let _=std::fs::remove_file(held);
            eprintln!("[JP14] map committed session={session}");
        }
    }
}

#[cfg(test)]
#[test]
fn jp14_trial_deferred_scoped_and_bounded() {
    let dir=std::env::temp_dir().join(format!("jp14-{}",std::process::id()));
    std::fs::create_dir(&dir).unwrap();
    let arm=dir.join("jp8-map.once");
    let go=dir.join("jp14-map.go");
    let held=dir.join("jp14-map.hold");
    std::fs::write(&arm,"jp971-r8\n").unwrap();
    let mut trial=MapTrial::default();
    trial.offer(&dir,42,1,0x8000_0001);
    assert!(arm.exists() && !go.exists());
    for link in [2,3] {
        trial.offer(&dir,42,link,5);
        assert_eq!(std::fs::read_to_string(&go).unwrap().trim(),format!("2a.{link}"));
        std::fs::rename(&arm,&held).unwrap();
        std::fs::write(dir.join("jp10-map.attempt"),"2a.7\n").unwrap();
        trial.finish(&dir,42,link,8,true);
        assert!(held.exists());
        trial.finish(&dir,42,link,7,true);
        assert_eq!(arm.exists(),link==2);
    }
    assert!(!held.exists());
    std::fs::write(&arm,"jp971-r8\n").unwrap();
    trial.tick(&dir,Instant::now()+Duration::from_secs(181));
    assert!(!arm.exists() && !go.exists());
    std::fs::remove_dir_all(dir).unwrap();
}

#[derive(Clone)]
pub struct SiReceiverControl {
    jp_map: MapTrial,
    client: Client,
    receiver: LoopbackReceiverControl,
    peer: Option<PeerIdentity>,
    binding: Option<Binding>,
    feature_link: Option<u32>,
    next_si_link: u32,
    /// 0.7.19: (RFCOMM generation, peer key) already shown to the HMI early.
    prepublished: Option<(u32, String)>,
    startup_wait: Duration,
    restart_idle_wait: Duration,
    /// SI epoch the unbound wired-release watch last greeted.
    watch_epoch: Option<u64>,
    watch_failed: bool,
    /// Last policy flags pushed from Java (:19811); re-sent automatically after SI restart.
    last_policy: Option<u8>,
    receipt_path: Option<PathBuf>,
    runtime_pid: Option<u32>,
    receipt: Option<(u64, u32, u32, u32)>,
    cleanup_observation: Option<(i32, u32, u32, bool)>,
    cleanup_retry_at: Instant,
    cleanup_reissues: u32,
    idle_live_since: Option<Instant>,
    post_usb: Option<PostUsb>,
}
impl SiReceiverControl {
    pub fn new(path: impl AsRef<Path>, airplay_port: u32) -> io::Result<Self> {
        Ok(Self {
            jp_map: MapTrial::default(),
            client: Client::new(path.as_ref().into())?,
            receiver: LoopbackReceiverControl::new(airplay_port)?,
            peer: None,
            binding: None,
            feature_link: None,
            next_si_link: 0,
            prepublished: None,
            startup_wait: startup_wait(std::env::var("CP_SI_STARTUP_WAIT_MS").ok().as_deref())?,
            restart_idle_wait: RESTART_IDLE_WAIT,
            watch_epoch: None,
            watch_failed: false,
            last_policy: None,
            receipt_path: std::env::var_os("CP_CN_RECEIPT_PATH").map(PathBuf::from),
            runtime_pid: std::env::var("CP_CN_RUNTIME_PID").ok().and_then(|pid| pid.parse().ok()),
            receipt: None,
            cleanup_observation: None,
            cleanup_retry_at: Instant::now(),
            cleanup_reissues: 0,
            idle_live_since: None,
            post_usb: None,
        })
    }
    fn update_receipt(&mut self, streaming: bool) {
        let Some(path) = &self.receipt_path else { return };
        let current = self.binding.as_ref().filter(|binding| streaming && !binding.draining)
            .map(|binding| (binding.epoch, binding.caller_link, binding.session, binding.child));
        if self.receipt == current { return; }
        let result = if let (Some(runtime), Some((epoch, link, session, child))) =
            (self.runtime_pid, current)
        {
            let daemon = std::process::id();
            let temporary = path.with_extension(format!("{daemon}.new"));
            std::fs::write(&temporary, format!("{runtime} {daemon} {epoch} {link} {session} {child}\n"))
                .and_then(|()| std::fs::rename(&temporary, path))
                .inspect_err(|_| { let _ = std::fs::remove_file(&temporary); })
        } else {
            match std::fs::remove_file(path) {
                Err(error) if error.kind() == io::ErrorKind::NotFound => Ok(()),
                result => result,
            }
        };
        match result {
            Ok(()) => {
                self.receipt = current;
                if let Some((epoch, link, session, child)) = current {
                    eprintln!("[si-admission] media verified epoch={epoch:x} link={link} session={session} pid={child}");
                }
            }
            Err(error) => eprintln!("[si-admission] could not update media receipt: {error}"),
        }
    }

    /// SI reports global idle for this binding. Release once the old child is
    /// gone, or after IDLE_LIVE_PID_BOUND if its PID still answers kill(0).
    fn idle_release_allowed(&mut self, pid: u32) -> bool {
        if !pid_alive(pid) {
            self.idle_live_since = None;
            return true;
        }
        let since = *self.idle_live_since.get_or_insert_with(Instant::now);
        if since.elapsed() < IDLE_LIVE_PID_BOUND {
            return false;
        }
        eprintln!(
            "[si-cleanup] SI idle for {} ms while pid {pid} still answers kill(0); trusting SI and the DIO owner lock",
            since.elapsed().as_millis()
        );
        self.idle_live_since = None;
        true
    }

    /// With no wireless admission nothing else talks to SI, so a wired-only
    /// session would end unseen. Read SI's snapshot for a key that names no
    /// phone; every accepted reply feeds the release counter. Failures are
    /// expected while SI is down and are logged once per outage.
    fn watch_unbound(&mut self) {
        let peer = watch_identity();
        let result = (|| -> io::Result<()> {
            let epoch = match self.watch_epoch {
                Some(epoch) => epoch,
                None => {
                    let hello = self
                        .client
                        .call_within(HELLO, 0, 1, 0, &peer, WATCH_DEADLINE)?;
                    self.watch_epoch = Some(hello.epoch);
                    if let Some(flags) = self.last_policy {
                        let _ = self.client.call_within_flags(
                            SET_POLICY,
                            flags,
                            hello.epoch,
                            0,
                            0,
                            &peer,
                            WATCH_DEADLINE,
                        );
                    }
                    hello.epoch
                }
            };
            self.client
                .call_within(SNAPSHOT, epoch, 1, 0, &peer, WATCH_DEADLINE)
                .map(|_| ())
        })();
        match result {
            Ok(()) => {
                if self.watch_failed {
                    eprintln!("[si-control] wired-release watch restored");
                }
                self.watch_failed = false;
            }
            Err(error) => {
                // A restarted SI has a new epoch and a new counter: greet it again.
                self.watch_epoch = None;
                if !self.watch_failed {
                    eprintln!("[si-control] wired-release watch unavailable: {error}");
                }
                self.watch_failed = true;
            }
        }
    }
    fn snapshot(&self, b: &Binding) -> io::Result<Reply> {
        self.snapshot_before(b, Instant::now() + Duration::from_secs(5))
    }

    fn snapshot_before(&self, b: &Binding, deadline: Instant) -> io::Result<Reply> {
        let remaining = deadline.saturating_duration_since(Instant::now());
        if remaining.is_zero() {
            return Err(io::Error::new(io::ErrorKind::TimedOut, "SI receiver startup deadline"));
        }
        let state = self.client.call_within(
            SNAPSHOT, b.epoch, b.link, b.session, &b.peer, remaining.min(Duration::from_secs(5)),
        )?;
        if Instant::now() >= deadline {
            return Err(io::Error::new(io::ErrorKind::TimedOut, "SI receiver startup deadline"));
        }
        if state.device != b.device || state.session != b.session {
            return Err(invalid("SI receiver session changed"));
        }
        Ok(state)
    }
    fn begin(&mut self, generation: u32, peer: PeerIdentity) -> Result<(), (io::Error, bool)> {
        // If SI respawned an unstarted child for a DIFFERENT peer, immediately
        // cancel+remove that stale binding so the new peer can be admitted on
        // the next retry instead of hitting SI_BUSY indefinitely.
        if let Some(stale) = self
            .binding
            .as_ref()
            .filter(|b| b.awaiting_restart_start && !b.draining && b.peer.key != peer.key)
            .cloned()
        {
            let cancelled = self
                .client
                .call(
                    CANCEL,
                    stale.epoch,
                    stale.link,
                    stale.session,
                    &stale.peer,
                )
                .is_ok();
            let removed = self
                .client
                .call(
                    REMOVE,
                    stale.epoch,
                    stale.link,
                    stale.session,
                    &stale.peer,
                )
                .is_ok();
            if cancelled || removed {
                if let Some(current) = self.binding.as_mut() {
                    current.awaiting_restart_start = false;
                    current.draining = true;
                }
            }
            return Err((io::Error::new(io::ErrorKind::WouldBlock, "SI busy"), false));
        }
        // Reuse the active SI link whenever re-admitting the SAME peer on a
        // non-draining binding (e.g. after SI watchdog `Restarted` when RFCOMM
        // reconnects with a new generation, or synthetic DNS-SD recovery) so
        // SI UPSERT re-attaches in-place instead of rejecting with SI_BUSY.
        // Allocate a strictly monotonic new SI link for every fresh admission
        // so high synthetic IDs never poison subsequent low RFCOMM IDs.
        let si_link = if let Some(b) = self
            .binding
            .as_ref()
            .filter(|b| b.peer.key == peer.key && !b.draining)
        {
            b.link
        } else {
            let next = self
                .next_si_link
                .checked_add(1)
                .ok_or_else(|| (invalid("SI link sequence exhausted"), false))?;
            self.next_si_link = next;
            next
        };
        let hello = self
            .client
            .call(HELLO, 0, si_link, 0, &peer)
            .map_err(|e| (e, false))?;
        if MapTrial::enabled() {
            self.jp_map.offer(MapTrial::root(), hello.epoch, si_link, generation);
        }
        let present = self
            .client
            .call(UPSERT, hello.epoch, si_link, hello.session, &peer)
            .map_err(|e| (e, false))?;
        let existing = if present.app == 0 && present.active_device == present.device {
            present.session
        } else {
            0
        };
        let started = self
            .client
            .call(ACTIVATE, hello.epoch, si_link, existing, &peer)
            .map_err(|e| (e, false))?;
        if started.device == 0 || started.session == 0 {
            return Err((invalid("SI returned an empty admission"), false));
        }
        let prev_binding = self.binding.clone();
        let prev_feature_link = self.feature_link;
        let prev_live_child = prev_binding.as_ref().and_then(|b| {
            if b.peer.key == peer.key
                && !b.draining
                && !b.awaiting_restart_start
                && b.epoch == hello.epoch
                && b.device == started.device
                && b.session == started.session
                && b.child != 0
            {
                Some(b.child)
            } else {
                None
            }
        });
        // A release belongs to exactly one fresh admission. Don't reuse it on
        // a watchdog replacement, manual connection, or a later retry.
        self.post_usb = self.client.wired.lock().ok().and_then(|mut w| {
            let edge=w.release_time.take()?;
            if generation <= 0x8000_0000 || edge.elapsed()>Duration::from_secs(12)
                || w.wired_active || existing!=0 || prev_binding.is_some() || w.manual_pending.is_some() {
                return None;
            }
            eprintln!("[JP20] usb action=1 elapsed=0");
            Some(PostUsb {release:w.counter, manual:w.manual_counter, since:None})
        });
        let mut binding = Binding {
            peer,
            epoch: hello.epoch,
            link: si_link,
            caller_link: generation,
            session: started.session,
            device: started.device,
            child: 0,
            draining: false,
            awaiting_restart_start: true,
            ready_at: Instant::now(),
        };
        self.binding = Some(binding.clone());
        self.idle_live_since = None;
        self.feature_link=Some(generation);
        self.receiver.bind_si(binding.epoch, binding.session);
        let admission_started = Instant::now();
        let mut deadline = admission_started + self.startup_wait;
        let mut bridge_started: Option<Instant> = None;
        let mut child = AdmissionChild::default();
        let mut last = None;
        let mut missing_child = false;
        let jp = crate::wifi_ie::jp_monitor();
        let mut tries = 0u32;
        let mut snapshot_misses = 0u32;
        let mut last_native = None;
        // The native SI activation is issued once. A bridge probe has its
        // own short deadline so it cannot starve the USB/owner checks.
        let bridge_wait = if jp { Duration::from_secs(20) } else { self.startup_wait };
        eprintln!(
            "[si-admission] START link={si_link} device={} session={} epoch={:x} reused_session={}",
            binding.device, binding.session, binding.epoch, existing != 0
        );
        while Instant::now() < deadline {
            let poll_until = if jp {
                deadline.min(Instant::now() + Duration::from_millis(1500))
            } else { deadline };
            let state = match self.snapshot_before(&binding, poll_until) {
                Ok(state) => {
                    if jp && last_native != Some((state.state, state.child)) {
                        eprintln!("[JP9] SI snapshot state={} child={} wired={} ms={}",
                            state.state, state.child, state.wired_active, admission_started.elapsed().as_millis());
                        last_native = Some((state.state, state.child));
                    }
                    snapshot_misses = 0;
                    state
                }
                // A snapshot is read-only. Never retry an activation or
                // infer ownership from an earlier reply after transport loss.
                Err(error) if jp && snapshot_misses < 2 && Instant::now() < deadline &&
                    (matches!(error.kind(),io::ErrorKind::TimedOut | io::ErrorKind::Interrupted |
                        io::ErrorKind::ConnectionReset | io::ErrorKind::BrokenPipe | io::ErrorKind::UnexpectedEof)
                        || (error.kind()==io::ErrorKind::WouldBlock && error.raw_os_error().is_some())) => {
                    snapshot_misses += 1;
                    eprintln!("[JP9] SI snapshot retry={snapshot_misses} kind={:?} ms={}",
                        error.kind(),admission_started.elapsed().as_millis());
                    std::thread::sleep(Duration::from_millis(100));
                    continue;
                }
                Err(error) => {
                    let phase = if bridge_started.is_some() { "bridge readiness snapshot" } else { "child discovery" };
                    let error = io::Error::new(error.kind(), format!(
                        "SI admission {phase} after {} ms: {error}", admission_started.elapsed().as_millis()
                    ));
                    if binding.child == 0 && prev_live_child.is_some() {
                        // Transient snapshot error before observing the already-live child:
                        // restore the previous live binding so stop() does not see
                        // awaiting_restart_start=true and kill an active streaming session.
                        self.binding = prev_binding;
                        self.feature_link = prev_feature_link;
                        return Err((error, false));
                    }
                    return Err((error, true));
                }
            };
            if state.active_device != binding.device || state.app != 0 {
                return Err((io::Error::other("SI stopped/preempted wireless activation"), true));
            }
            if state.wired_active {
                if jp { eprintln!("[JP9] receiver yielded to USB during SI admission"); }
                return Err((invalid("SI wired session took over during admission"), true));
            }
            if state.child == 0 {
                if child.pid != 0 && !missing_child {
                    eprintln!(
                        "[si-admission] receiver pid={} went away session={} native_state={} elapsed_ms={} previous_start_error={:?}",
                        child.pid, binding.session, state.state, admission_started.elapsed().as_millis(), last
                    );
                    missing_child = true;
                }
            } else {
                missing_child = false;
                match child.observe(state.child) {
                    Ok(Some(previous)) => eprintln!(
                        "[si-admission] receiver pid={} prior_pid={previous} session={} native_state={} retry={} elapsed_ms={} previous_start_error={:?}",
                        state.child, binding.session, state.state, child.replaced, admission_started.elapsed().as_millis(), last
                    ),
                    Ok(None) => (),
                    Err(error) => {
                        eprintln!(
                            "[si-admission] abort receiver pid={} candidate_pid={} session={} native_state={} elapsed_ms={}",
                            child.pid, state.child, binding.session, state.state, admission_started.elapsed().as_millis()
                        );
                        return Err((error, true));
                    }
                }
                if bridge_started.is_none() {
                    let started = Instant::now();
                    bridge_started = Some(started);
                    deadline = started + bridge_wait;
                    if jp {
                        eprintln!("[JP9] receiver bridge wait budget_ms={} poll_ms=2500",bridge_wait.as_millis());
                    }
                }
                binding.child = state.child;
                if prev_live_child == Some(state.child) {
                    // Same already-started child survived RFCOMM drop; keep live-media
                    // stop() guard intact if receiver.start() transiently errors.
                    binding.awaiting_restart_start = false;
                }
                self.receiver.bind_child(state.child);
                self.binding = Some(binding.clone());
                tries += 1;
                let until = if jp {
                    deadline.min(Instant::now() + Duration::from_millis(2500))
                } else { deadline };
                match self.receiver.start_before(si_link, until) {
                    Ok(()) => {
                        let bridge_ms = bridge_started.unwrap().elapsed().as_millis();
                        eprintln!("[si-admission] bridge READY pid={} session={} elapsed_ms={bridge_ms}",
                            binding.child, binding.session);
                        let confirmed = self.snapshot_before(&binding, Instant::now() + OWNERSHIP_WAIT)
                            .map_err(|error| (io::Error::new(error.kind(),
                                format!("SI ownership confirmation after bridge READY: {error}")), true))?;
                        if confirmed.wired_active || confirmed.active_device != binding.device
                            || confirmed.app != 0 || confirmed.child != binding.child
                        {
                            return Err((invalid("receiver lost ownership before READY"), true));
                        }
                        eprintln!(
                            "[si-admission] READY pid={} session={} retry={} elapsed_ms={}",
                            binding.child, binding.session, child.replaced, admission_started.elapsed().as_millis()
                        );
                        // The phone's pre-media grace starts at receiver
                        // READY, not at SI admission before native startup.
                        let current = self.binding.as_mut().unwrap();
                        current.awaiting_restart_start = false;
                        current.ready_at = Instant::now();
                        return Ok(());
                    },
                    Err(error)
                        if matches!(
                            error.kind(),
                            io::ErrorKind::WouldBlock
                                | io::ErrorKind::TimedOut
                                | io::ErrorKind::ConnectionRefused
                                | io::ErrorKind::ConnectionReset
                                | io::ErrorKind::ConnectionAborted
                                | io::ErrorKind::BrokenPipe
                                | io::ErrorKind::UnexpectedEof
                        ) =>
                    {
                        if jp && (tries <= 3 || tries % 10 == 0 ||
                            last.as_ref().is_none_or(|e: &io::Error| e.kind()!=error.kind())) {
                            eprintln!("[JP9] receiver pending try={tries} kind={:?} os={:?} state={} elapsed_ms={} detail={}",
                                error.kind(),error.raw_os_error(),state.state,
                                admission_started.elapsed().as_millis(),error);
                        }
                        last = Some(error);
                    }
                    Err(error) => return Err((error, true)),
                }
            }
            std::thread::sleep(
                Duration::from_millis(100).min(deadline.saturating_duration_since(Instant::now())),
            );
        }
        if crate::jp_devices::ENABLED {
            eprintln!("[JP8] admission timeout child_seen={} elapsed_ms={} alive={} errno={:?}",
                bridge_started.is_some(), admission_started.elapsed().as_millis(),
                pid_alive(binding.child), last.as_ref().and_then(|e| e.raw_os_error()));
        }
        Err((
            io::Error::new(io::ErrorKind::TimedOut, match (bridge_started, last) {
                (Some(_), Some(error)) => format!("SI receiver bridge readiness deadline: {error}"),
                (Some(_), None) => "SI receiver bridge readiness deadline".into(),
                (None, _) => "SI receiver child discovery deadline".into(),
            }),
            true,
        ))
    }

    fn control_epoch(&mut self, peer: &PeerIdentity) -> io::Result<u64> {
        if let Some(binding) = &self.binding {
            return Ok(binding.epoch);
        }
        if let Some(epoch) = self.watch_epoch {
            return Ok(epoch);
        }
        let hello = self
            .client
            .call_within(HELLO, 0, 1, 0, peer, WATCH_DEADLINE)?;
        self.watch_epoch = Some(hello.epoch);
        Ok(hello.epoch)
    }
}
impl ReceiverControl for SiReceiverControl {
    fn semantic(&mut self,generation:u32,kind:u8,data:&[u8])->io::Result<()> {
        let b=self.binding.as_ref().ok_or_else(||invalid("semantic input without admission"))?;
        let tunnel = crate::receiver_control::is_tunnel_generation(generation);
        if generation==0||(kind!=0&&self.feature_link.unwrap_or(b.caller_link)!=generation)||
           b.draining||b.awaiting_restart_start||(!tunnel && self.peer.as_ref().is_none_or(|p|p.key!=b.peer.key)){return Err(invalid("stale semantic peer/link"));}
        let s=self.snapshot(b)?;
        if s.app!=0||s.active_device!=b.device||s.child!=b.child{return Err(invalid("semantic child changed"));}
        // A fresh authenticated Identify (or Wi-Fi iAPChannel tunnel after
        // disableBluetooth) may reattach iAP2 to retained IP media. Never
        // rewrite the immutable native child's SI birth link.
        self.receiver.semantic(b.link,kind,data)?;
        if kind==0 {self.feature_link=Some(generation);}
        Ok(())
    }
    fn semantic_outgoing(&mut self,generation:u32)->io::Result<Option<Vec<u8>>> {
        let b=self.binding.as_ref().ok_or_else(||invalid("semantic output without admission"))?;
        let tunnel = crate::receiver_control::is_tunnel_generation(generation);
        if self.feature_link.unwrap_or(b.caller_link)!=generation||b.draining||b.awaiting_restart_start||
           (!tunnel && self.peer.as_ref().is_none_or(|p|p.key!=b.peer.key)){return Err(invalid("stale semantic output"));}
        let s=self.snapshot(b)?;
        if s.app!=0||s.active_device!=b.device||s.child!=b.child{return Err(invalid("semantic output child changed"));}
        self.receiver.semantic_outgoing(b.link)
    }
    fn now_playing(&mut self, generation: u32, frame: &[u8]) -> io::Result<()> {
        let binding = self
            .binding
            .as_ref()
            .ok_or_else(|| invalid("metadata without admission"))?;
        let tunnel = crate::receiver_control::is_tunnel_generation(generation);
        if self.feature_link.unwrap_or(binding.caller_link) != generation
            || binding.draining
            || binding.awaiting_restart_start
            || (!tunnel && self.peer.as_ref().is_none_or(|p| p.key != binding.peer.key))
        {
            return Err(invalid("metadata from stale peer/generation"));
        }
        let state = self.snapshot(binding)?;
        if state.app != 0 || state.active_device != binding.device || state.child != binding.child {
            return Err(invalid("metadata native receiver changed"));
        }
        self.receiver.now_playing(binding.link, frame)
    }
    fn set_policy(&mut self, flags: u8) -> io::Result<()> {
        self.last_policy = Some(flags);
        let peer = watch_identity();
        let epoch = self.control_epoch(&peer)?;
        let res = self.client.call_within_flags(
            SET_POLICY,
            flags,
            epoch,
            0,
            0,
            &peer,
            WATCH_DEADLINE,
        );
        if res.is_err() {
            self.watch_epoch = None;
        }
        res.map(|_| ())
    }

    fn forget_peer(&mut self, key: &str) -> io::Result<()> {
        let peer = PeerIdentity {
            key: key.to_string(),
            name: "iPhone".into(),
        };
        let epoch = self.control_epoch(&watch_identity())?;
        let res = self
            .client
            .call_within(FORGET_PEER, epoch, 0, 0, &peer, WATCH_DEADLINE);
        match res {
            Ok(reply) => {
                if reply.device == 0
                    && self
                        .binding
                        .as_ref()
                        .is_some_and(|b| b.peer.key.eq_ignore_ascii_case(key))
                {
                    self.binding = None;
                }
                Ok(())
            }
            Err(error) => {
                self.watch_epoch = None;
                Err(error)
            }
        }
    }
    /// 0.6.12: SI_CLEAR_REFUSAL (op 11) lifts the trip block a forget leaves,
    /// for a phone paired again after it was deleted from the PCM list.
    fn clear_refusal(&mut self, key: &str) -> io::Result<()> {
        let peer = PeerIdentity {
            key: key.to_string(),
            name: "iPhone".into(),
        };
        let epoch = self.control_epoch(&watch_identity())?;
        let res = self
            .client
            .call_within(CLEAR_REFUSAL, epoch, 0, 0, &peer, WATCH_DEADLINE);
        if res.is_err() {
            self.watch_epoch = None;
        }
        res.map(|_| ())
    }
    fn set_peer(&mut self, peer: Option<PeerIdentity>) -> io::Result<()> {
        self.peer = peer.clone();
        if let (Some(identity), Some(binding)) = (&peer, &self.binding) {
            if !binding.draining
                && identity.key == binding.peer.key
                && identity.name != binding.peer.name
            {
                let reply = self.client.call(
                    UPSERT,
                    binding.epoch,
                    binding.link,
                    binding.session,
                    identity,
                )?;
                if reply.device != binding.device || reply.session != binding.session {
                    return Err(invalid("SI changed identity during phone rename"));
                }
                self.binding.as_mut().unwrap().peer = identity.clone();
            }
        }
        Ok(())
    }
    fn prepublish(&mut self, generation: u32, peer: &PeerIdentity) -> io::Result<bool> {
        if generation == 0
            || peer.key == "bt:00:00:00:00:00:00"
            || peer.key == "bt:FF:FF:FF:FF:FF:FF"
            || self.binding.is_some()
            || self
                .prepublished
                .as_ref()
                .is_some_and(|(g, k)| *g == generation && *k == peer.key)
        {
            return Ok(false);
        }
        // Once per generation, even if SI refuses: START publishes anyway.
        self.prepublished = Some((generation, peer.key.clone()));
        // Same calls as the first half of begin(): a fresh SI link, HELLO,
        // UPSERT. A later START takes the next link; SI keeps the record's
        // first publish time, so its HMI discovery settle has already run.
        let link = self
            .next_si_link
            .checked_add(1)
            .ok_or_else(|| invalid("SI link sequence exhausted"))?;
        self.next_si_link = link;
        let hello = self.client.call(HELLO, 0, link, 0, peer)?;
        self.client
            .call(UPSERT, hello.epoch, link, hello.session, peer)?;
        Ok(true)
    }
    fn update_peer_name(&mut self, name: &str) -> io::Result<Option<String>> {
        if let Some(binding) = &self.binding {
            if !binding.draining {
                let mut updated = binding.peer.clone();
                if updated.name != name {
                    updated.name = name.to_string();
                    let reply = self.client.call(
                        UPSERT,
                        binding.epoch,
                        binding.link,
                        binding.session,
                        &updated,
                    )?;
                    if reply.device != binding.device || reply.session != binding.session {
                        return Err(invalid("SI changed identity during phone rename"));
                    }
                    self.binding.as_mut().unwrap().peer = updated.clone();
                }
                if let Some(peer) = self.peer.as_mut() {
                    if peer.key == updated.key {
                        peer.name = updated.name.clone();
                    }
                }
                return Ok(Some(updated.key));
            }
        }
        Ok(None)
    }
    fn start(&mut self, generation: u32) -> io::Result<()> {
        if generation == 0 {
            return Err(invalid("zero RFCOMM generation"));
        }
        let peer = self
            .peer
            .clone()
            .ok_or_else(|| invalid("SI mode requires RFCOMM peer identity"))?;
        if peer.key == "bt:00:00:00:00:00:00" || peer.key == "bt:FF:FF:FF:FF:FF:FF" {
            return Err(invalid("invalid RFCOMM peer identity"));
        }
        // Last gate for retries and synthetic DNS-SD starts. Do not tear
        // down an already admitted stream on a station sampler failure.
        if crate::wifi_ie::jp_monitor() && (self.cleanup_pending() ||
            (self.binding.is_none() && !crate::wifi_ie::ap_station_count().is_some_and(|n| n > 0))) {
            eprintln!("[JP8] SI admission deferred, no fresh station or pending cleanup");
            return Err(io::Error::new(io::ErrorKind::WouldBlock, "SI busy"));
        }
        match self.begin(generation, peer) {
            Ok(()) => Ok(()),
            Err((error, should_stop)) => {
                if should_stop {
                    if let Err(cleanup) = self.stop(generation) {
                        eprintln!("[si-cleanup] rfcomm_gen={generation} after failed START: {cleanup}");
                    }
                }
                Err(error)
            }
        }
    }
    fn stop(&mut self, generation: u32) -> io::Result<()> {
        let Some(binding) = self.binding.clone() else {
            return Ok(());
        };
        if generation != binding.caller_link {
            return Err(invalid("wrong SI receiver generation"));
        }
        let state = self.snapshot(&binding)?;
        if state.app == -1 && state.child == 0 {
            self.binding = None;
            return Ok(());
        }
        if state.app != -1 && (state.app != 0 || state.active_device != binding.device) {
            // Another owner (e.g., wired CarPlay) already preempted SI; do not
            // cancel its context or retain a stale binding for our peer.
            self.binding = None;
            return Ok(());
        }
        if binding.draining {
            if state.app == 0
                && state.active_device == binding.device
                && state.child != 0
                && state.child != binding.child
            {
                // SI watchdog respawned a child after an earlier CANCEL without
                // REMOVE; escalate to CANCEL + REMOVE so SI stops respawning.
                let cancelled = self
                    .client
                    .call(
                        CANCEL,
                        binding.epoch,
                        binding.link,
                        binding.session,
                        &binding.peer,
                    )
                    .is_ok();
                let removed = self
                    .client
                    .call(
                        REMOVE,
                        binding.epoch,
                        binding.link,
                        binding.session,
                        &binding.peer,
                    )
                    .is_ok();
                if cancelled || removed {
                    self.binding.as_mut().unwrap().child = state.child;
                }
            }
            return Err(io::Error::new(
                io::ErrorKind::WouldBlock,
                "SI native cleanup pending",
            ));
        }
        // A lost bootstrap link does not terminate established native IP media.
        // SI/DIO retain ownership; 3 is SERVICE_STARTED, 5 is INITIALIZED
        // while its native media notification may still be queued.
        // An unstarted watchdog replacement child has no live media to preserve.
        if !binding.awaiting_restart_start && matches!(state.state, 3 | 5) {
            match self.receiver.stop(binding.link) {
                Err(error) if error.kind() == io::ErrorKind::WouldBlock => {
                    // The receiver, rather than SI INITIALIZED alone, confirms
                    // an active native media session that must survive BT loss.
                    // Keep the correlated binding in the daemon-lifetime
                    // worker. Bootstrap ownership ends, while HEALTH/native
                    // cleanup continue even before RFCOMM comes back.
                    // A new link cannot replace this native admission until
                    // SI has reaped it; UPSERT keeps that gate authoritative.
                    return Ok(());
                }
                // Any non-BUSY error (e.g., BAD_REQUEST when START never became
                // active, or ConnectionRefused if DIO is down) means there is no
                // live media session to preserve; proceed to CANCEL + REMOVE.
                Err(_) | Ok(()) => (),
            }
        }
        self.update_receipt(false);
        self.cleanup_observation = None;
        self.idle_live_since = None;
        self.cleanup_retry_at = Instant::now() + CLEANUP_RETRY;
        self.cleanup_reissues = 0;
        crate::jp_devices::SI_WAIT.store(false, std::sync::atomic::Ordering::Release);
        let current = self.binding.as_mut().unwrap();
        current.awaiting_restart_start = false;
        current.draining = true;
        self.client.call(
            CANCEL,
            binding.epoch,
            binding.link,
            binding.session,
            &binding.peer,
        ).map_err(|error| io::Error::new(error.kind(), format!("SI cleanup CANCEL: {error}")))?;
        self.client.call(
            REMOVE,
            binding.epoch,
            binding.link,
            binding.session,
            &binding.peer,
        ).map_err(|error| io::Error::new(error.kind(), format!("SI cleanup REMOVE: {error}")))?;
        eprintln!(
            "[si-cleanup] cancel and removal accepted rfcomm_gen={generation} session={} child_pid={} native_state={}; waiting for SI",
            binding.session, state.child, state.state
        );
        Err(io::Error::new(
            io::ErrorKind::WouldBlock,
            "SI native cleanup pending",
        ))
    }
    fn pairing_identity(&mut self, generation: u32) -> io::Result<String> {
        let binding = self
            .binding
            .as_ref()
            .ok_or_else(|| invalid("SI receiver is not admitted"))?;
        if binding.caller_link != generation || binding.draining || binding.awaiting_restart_start {
            return Err(invalid("wrong or unready receiver generation"));
        }
        let identity = self.receiver.pairing_identity(binding.link)?;
        let state = self.snapshot(binding)?;
        if state.app != 0 || state.active_device != binding.device || state.child != binding.child {
            return Err(invalid("SI receiver changed before StartSession"));
        }
        Ok(identity)
    }
    fn take_wired_release(&mut self) -> Option<u32> {
        let mut wired = self.client.wired.lock().ok()?;
        let release = wired.pending.take()?;
        eprintln!(
            "[si-control] wired CarPlay released (SI release #{release}, epoch {:x})",
            wired.epoch
        );
        Some(release)
    }
    fn take_manual_connect(&mut self) -> Option<u32> {
        let mut wired = self.client.wired.lock().ok()?;
        let seq = wired.manual_pending.take()?;
        eprintln!(
            "[si-control] manual HMI connect requested (SI seq #{seq}, epoch {:x})",
            wired.epoch
        );
        Some(seq)
    }
    fn wired_active(&self) -> bool {
        self.client
            .wired
            .lock()
            .ok()
            .is_some_and(|w| w.wired_active)
    }
    fn cleanup_pending(&self) -> bool {
        self.binding.as_ref().is_some_and(|binding| binding.draining)
    }

    fn poll(&mut self) -> io::Result<ReceiverPhase> {
        let phase = self.poll_binding();
        if !matches!(phase, Ok(ReceiverPhase::Waiting)) && self.post_usb.take().is_some() {
            let action = match phase {
                Ok(ReceiverPhase::Connecting | ReceiverPhase::Streaming) => 3,
                _ => 4,
            };
            eprintln!("[JP20] usb action={action} elapsed=0");
        }
        if MapTrial::enabled() {
            self.jp_map.tick(MapTrial::root(),Instant::now());
            if matches!(phase,Ok(ReceiverPhase::Connecting | ReceiverPhase::Streaming))
                && let Some(b)=&self.binding {
                self.jp_map.finish(MapTrial::root(),b.epoch,b.link,b.session,false);
            }
        }
        if !self.cleanup_pending() {
            crate::jp_devices::SI_WAIT.store(false, std::sync::atomic::Ordering::Release);
        }
        self.update_receipt(matches!(phase, Ok(ReceiverPhase::Streaming)));
        phase
    }
}

impl SiReceiverControl {
    fn poll_binding(&mut self) -> io::Result<ReceiverPhase> {
        let Some(binding) = self.binding.clone() else {
            self.watch_unbound();
            return Ok(ReceiverPhase::Unknown);
        };
        let state = match self.snapshot(&binding) {
            Ok(state) => state,
            Err(error) if error.kind() == io::ErrorKind::ConnectionAborted => {
                let fresh = self.client.call(HELLO, 0, binding.link, 0, &binding.peer)?;
                if fresh.epoch == binding.epoch {
                    return Err(invalid("SI restart epoch did not change"));
                }
                if fresh.app == -1 && fresh.child == 0 && !fresh.wired_active
                    && self.idle_release_allowed(binding.child)
                {
                    self.binding = None;
                    return Ok(ReceiverPhase::Ended);
                }
                // Fresh SI may already own wired media. Never cancel it with
                // an old process's context, or infer readiness from RPC loss.
                return Ok(ReceiverPhase::WiredPreempted);
            }
            Err(error) => {
                // An old phone record can disappear before its daemon observes
                // the last keyed snapshot. Verify global SI idle and the old
                // child exit independently before releasing the queued offer.
                if binding.draining {
                    let idle = self.client.call_within(SNAPSHOT, binding.epoch, binding.link, 0,
                        &watch_identity(), OWNERSHIP_WAIT);
                    let global_idle = matches!(&idle,
                        Ok(state) if state.app == -1 && state.child == 0 && !state.wired_active);
                    if global_idle && self.idle_release_allowed(binding.child) {
                        eprintln!("[si-cleanup] global SI idle; old child {} released ({error})", binding.child);
                        self.binding = None;
                        return Ok(ReceiverPhase::Ended);
                    }
                    if !global_idle {
                        self.idle_live_since = None;
                    }
                    let observed = (-2, 0, binding.child, pid_alive(binding.child));
                    if self.cleanup_observation != Some(observed) {
                        self.cleanup_observation = Some(observed);
                        eprintln!("[si-cleanup] session={} keyed snapshot failed: {error}; global={}",
                            binding.session, match &idle {
                                Ok(state) => format!("app={} child={} wired={} native_state={}",
                                    state.app, state.child, state.wired_active, state.state),
                                Err(e) => format!("error {e}"),
                            });
                    }
                }
                return Err(error);
            }
        };
        if binding.draining {
            let pid = if state.child != 0 { state.child } else { binding.child };
            let alive = pid_alive(pid);
            let observed = (state.app, state.active_device, pid, alive);
            if self.cleanup_observation != Some(observed) {
                self.cleanup_observation = Some(observed);
                eprintln!("[si-cleanup] session={} app={} device={} retained_pid={} alive={} native_state={}",
                    binding.session, state.app, state.active_device, pid, alive, state.state);
            }
        }
        // SI clears its retained child only after kill(pid,0) confirms exit.
        // A socket error alone never authorizes a second receiver generation.
        if state.app == -1 && state.child == 0 {
            if binding.draining && !self.idle_release_allowed(binding.child) {
                return Ok(ReceiverPhase::Draining);
            }
            if binding.draining {
                eprintln!(
                    "[si-cleanup] child exited rfcomm_gen={} session={} prior_pid={} native_state={}",
                    binding.caller_link, binding.session, binding.child, state.state
                );
            }
            self.binding = None;
            return Ok(ReceiverPhase::Ended);
        }
        self.idle_live_since = None;
        if state.app == -1 {
            return Ok(ReceiverPhase::Draining);
        } // Old child still alive.
        if state.app != 0 || state.active_device != binding.device {
            return Ok(ReceiverPhase::WiredPreempted);
        }
        if binding.draining {
            let replacement = state.child != 0 && state.child != binding.child;
            if crate::jp_devices::ENABLED && state.wired_active {
                return Ok(ReceiverPhase::WiredPreempted);
            }
            if replacement || Instant::now() >= self.cleanup_retry_at {
                if crate::jp_devices::ENABLED &&
                    jp_stale(&state, binding.child, binding.device, pid_alive(binding.child), self.cleanup_reissues) {
                    self.cleanup_retry_at = Instant::now() + Duration::from_secs(4);
                    let idle = self.client.call_within(SNAPSHOT, binding.epoch, binding.link, 0,
                        &watch_identity(), OWNERSHIP_WAIT);
                    if matches!(idle, Ok(ref s) if jp_idle(s, binding.epoch)) && !pid_alive(binding.child) {
                        self.binding = None;
                        eprintln!("[JP8] cleanup confirmed global idle, released stale binding");
                        return Ok(ReceiverPhase::Ended);
                    }
                    if !crate::jp_devices::SI_WAIT.swap(true, std::sync::atomic::Ordering::AcqRel) {
                        eprintln!("[JP8] cleanup stalled native_state=11, read-only polling, restart PCM if persistent");
                    }
                    return Ok(ReceiverPhase::Draining);
                }
                crate::jp_devices::SI_WAIT.store(false, std::sync::atomic::Ordering::Release);
                let receiver_alive = replacement || pid_alive(state.child);
                if receiver_alive {
                    self.cleanup_reissues = 0;
                }
                let delay = cleanup_retry_delay(self.cleanup_reissues, receiver_alive);
                self.cleanup_reissues = self.cleanup_reissues.saturating_add(1);
                self.cleanup_retry_at = Instant::now() + delay;
                eprintln!("[si-cleanup] reissuing cancel/removal session={} pid={} replacement={replacement} native_state={} next_in_ms={}",
                    binding.session, state.child, state.state, delay.as_millis());
                let cancelled = self
                    .client
                    .call(
                        CANCEL,
                        binding.epoch,
                        binding.link,
                        binding.session,
                        &binding.peer,
                    )
                    .is_ok();
                let removed = self
                    .client
                    .call(
                        REMOVE,
                        binding.epoch,
                        binding.link,
                        binding.session,
                        &binding.peer,
                    )
                    .is_ok();
                if replacement && (cancelled || removed) {
                    self.binding.as_mut().unwrap().child = state.child;
                }
            }
            return Ok(ReceiverPhase::Draining);
        }
        if binding.awaiting_restart_start && binding.ready_at.elapsed() >= self.restart_idle_wait {
            // Check expiry BEFORE `state.child != binding.child` so a child
            // crash-looping faster than the 2s heartbeat (or transiently at
            // child == 0 mid-respawn) cannot shadow the 12s CANCEL+REMOVE failsafe.
            self.client.call(
                CANCEL,
                binding.epoch,
                binding.link,
                binding.session,
                &binding.peer,
            )?;
            self.client.call(
                REMOVE,
                binding.epoch,
                binding.link,
                binding.session,
                &binding.peer,
            )?;
            let current = self.binding.as_mut().unwrap();
            if state.child != 0 {
                current.child = state.child;
            }
            current.awaiting_restart_start = false;
            current.draining = true;
            return Ok(ReceiverPhase::Draining);
        }
        if state.child != binding.child {
            if state.child == 0 {
                return Ok(ReceiverPhase::Draining);
            }
            // Native SI watchdog may replace a crashed DIO while retaining
            // the same device/session/link. Its snapshot is authoritative;
            // a new Start/identity check must still validate the new CPRX
            // endpoint before the phone receives another 4301.
            let current = self.binding.as_mut().unwrap();
            current.child = state.child;
            if !current.awaiting_restart_start {
                current.awaiting_restart_start = true;
                current.ready_at = Instant::now();
            }
            return Ok(ReceiverPhase::Restarted);
        }
        if binding.awaiting_restart_start {
            // The replacement DIO has not received OP_START yet, so OP_HEALTH
            // would reject with status 2 (NotStarted) and wedge poll() forever.
            return Ok(ReceiverPhase::Unknown);
        }
        let is_bad_request = |error: &io::Error| {
            error.kind() == io::ErrorKind::Other && error.to_string().ends_with(": 2")
        };
        let already_stopped = match self.receiver.check_health(binding.link) {
            Ok(()) => false,
            Err(error) if is_bad_request(&error) => true,
            Err(error) => return Err(error),
        };
        let phase = if already_stopped {
            ReceiverPhase::Ended
        } else {
            match self.receiver.observe(binding.link) {
                Ok(phase) => phase,
                Err(error) if is_bad_request(&error) => ReceiverPhase::Ended,
                Err(error) => return Err(error),
            }
        };
        /* Must exceed the daemon's 2x25s AwaitingMedia retry + bounce schedule (50s) so
         * Retry #2 gets its full 25s window and Attempt #3 can cleanly bounce the receiver.
         * Only triggers on truly idle Waiting (0), never during active AirPlay SETUP (5). */
        let mut fast=false;
        if phase == ReceiverPhase::Waiting && let Some(ref mut gate)=self.post_usb {
            let g=binding.caller_link;
            let unchanged=state.wired_release==gate.release && state.manual_connect==gate.manual
                && !state.wired_active && state.epoch==binding.epoch && state.child!=0;
            let now=Instant::now();
            let decision=gate.check(now, g, unchanged,
                crate::jp_devices::JP20_HTTP.load(std::sync::atomic::Ordering::Acquire),
                crate::jp_devices::JP20_OWNER.load(std::sync::atomic::Ordering::Acquire));
            if decision!=0 {
                let elapsed=gate.since.map_or(0,|a| now.duration_since(a).as_millis());
                eprintln!("[JP20] usb action={decision} elapsed={elapsed}");
            }
            if decision==4 || decision==5 {self.post_usb=None;}
            if decision==5 {
                // Last observation is serialized against START by the receiver's
                // idle-only stop below. Never switch phone, re-dial or force a stop.
                fast=crate::jp_devices::JP20_OWNER.load(std::sync::atomic::Ordering::Acquire)==g
                    && !Path::new(crate::jp_devices::RAM).join("jp-request").exists()
                    && !Path::new(crate::jp_devices::RAM).join("jp191-hold").exists();
                if !fast {eprintln!("[JP20] usb action=4 elapsed=0");}
            }
        }
        let startup_idle = phase == ReceiverPhase::Waiting &&
            (fast || binding.ready_at.elapsed() > Duration::from_secs(55));
        if crate::jp_devices::ENABLED && startup_idle && !fast {eprintln!("[JP20] usb action=8 elapsed={}",binding.ready_at.elapsed().as_millis());}
        if phase == ReceiverPhase::Ended || startup_idle {
            // Serialized idle-stop checks the context again; a newly arriving
            // media SETUP wins over the startup timeout, never forcibly drains.
            if !already_stopped {
                match self.receiver.stop(binding.link) {
                    Ok(()) => {
                        if fast {eprintln!("[JP20] usb action=6 elapsed=0");}
                        if MapTrial::enabled() && startup_idle && pid_alive(binding.child) {
                            self.jp_map.finish(MapTrial::root(),binding.epoch,binding.link,binding.session,true);
                        }
                    }
                    // SETUP won the idle-stop race. The hook's authenticated
                    // pre-RECORD deadline remains authoritative; do not emit
                    // an error or cancel a context merely for existing.
                    Err(error) if error.kind() == io::ErrorKind::WouldBlock => {
                        if fast {eprintln!("[JP20] usb action=7 elapsed=0");}
                        return Ok(ReceiverPhase::Waiting);
                    }
                    Err(error) if is_bad_request(&error) => (),
                    Err(error) => return Err(error),
                }
            }
            self.client.call(
                CANCEL,
                binding.epoch,
                binding.link,
                binding.session,
                &binding.peer,
            )?;
            self.binding.as_mut().unwrap().draining = true;
            return Ok(ReceiverPhase::Draining);
        }
        Ok(phase)
    }
}

#[derive(Clone)]
pub enum ConfiguredReceiverControl {
    Standalone(LoopbackReceiverControl),
    Si(SiReceiverControl),
}
impl ConfiguredReceiverControl {
    pub fn from_env(airplay_port: u32) -> io::Result<Self> {
        match std::env::var("CP_SI_CONTROL") {
            Ok(path) if !path.is_empty() => {
                Ok(Self::Si(SiReceiverControl::new(path, airplay_port)?))
            }
            Ok(_) => Err(invalid("empty CP_SI_CONTROL")),
            Err(std::env::VarError::NotPresent) => Ok(Self::Standalone(
                LoopbackReceiverControl::new(airplay_port)?,
            )),
            Err(_) => Err(invalid("invalid CP_SI_CONTROL")),
        }
    }
}
impl ReceiverControl for ConfiguredReceiverControl {
    fn cleanup_pending(&self) -> bool {
        match self {
            Self::Si(control) => control.cleanup_pending(),
            Self::Standalone(control) => control.cleanup_pending(),
        }
    }
    fn semantic(&mut self,g:u32,k:u8,d:&[u8])->io::Result<()> {
        match self {Self::Si(c)=>c.semantic(g,k,d),Self::Standalone(c)=>c.semantic(g,k,d)}
    }
    fn semantic_outgoing(&mut self,g:u32)->io::Result<Option<Vec<u8>>> {
        match self {Self::Si(c)=>c.semantic_outgoing(g),Self::Standalone(c)=>c.semantic_outgoing(g)}
    }
    fn now_playing(&mut self, generation: u32, frame: &[u8]) -> io::Result<()> {
        match self {
            Self::Si(control) => control.now_playing(generation, frame),
            Self::Standalone(control) => control.now_playing(generation, frame),
        }
    }
    fn set_policy(&mut self, flags: u8) -> io::Result<()> {
        match self {
            Self::Standalone(c) => c.set_policy(flags),
            Self::Si(c) => c.set_policy(flags),
        }
    }
    fn forget_peer(&mut self, key: &str) -> io::Result<()> {
        match self {
            Self::Standalone(_) => Ok(()),
            Self::Si(c) => c.forget_peer(key),
        }
    }
    fn clear_refusal(&mut self, key: &str) -> io::Result<()> {
        match self {
            Self::Standalone(_) => Ok(()),
            Self::Si(c) => c.clear_refusal(key),
        }
    }
    fn set_peer(&mut self, p: Option<PeerIdentity>) -> io::Result<()> {
        match self {
            Self::Standalone(c) => c.set_peer(p),
            Self::Si(c) => c.set_peer(p),
        }
    }
    fn prepublish(&mut self, g: u32, p: &PeerIdentity) -> io::Result<bool> {
        match self {
            Self::Standalone(_) => Ok(false),
            Self::Si(c) => c.prepublish(g, p),
        }
    }
    fn update_peer_name(&mut self, name: &str) -> io::Result<Option<String>> {
        match self {
            Self::Standalone(c) => c.update_peer_name(name),
            Self::Si(c) => c.update_peer_name(name),
        }
    }
    fn start(&mut self, g: u32) -> io::Result<()> {
        match self {
            Self::Standalone(c) => c.start(g),
            Self::Si(c) => c.start(g),
        }
    }
    fn stop(&mut self, g: u32) -> io::Result<()> {
        match self {
            Self::Standalone(c) => c.stop(g),
            Self::Si(c) => c.stop(g),
        }
    }
    fn pairing_identity(&mut self, g: u32) -> io::Result<String> {
        match self {
            Self::Standalone(c) => c.pairing_identity(g),
            Self::Si(c) => c.pairing_identity(g),
        }
    }
    fn poll(&mut self) -> io::Result<ReceiverPhase> {
        match self {
            Self::Standalone(c) => c.poll(),
            Self::Si(c) => c.poll(),
        }
    }
    fn take_wired_release(&mut self) -> Option<u32> {
        match self {
            Self::Standalone(c) => c.take_wired_release(),
            Self::Si(c) => c.take_wired_release(),
        }
    }
    fn take_manual_connect(&mut self) -> Option<u32> {
        match self {
            Self::Standalone(c) => c.take_manual_connect(),
            Self::Si(c) => c.take_manual_connect(),
        }
    }
    fn wired_active(&self) -> bool {
        match self {
            Self::Standalone(c) => c.wired_active(),
            Self::Si(c) => c.wired_active(),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn result_codes_split_not_taken_from_rejected() {
        let e = result_error(ACTIVATE, 8);
        assert_eq!(e.kind(), io::ErrorKind::WouldBlock);
        assert_eq!(refusal_of(&e), None);
        assert_eq!(result_error(ACTIVATE, 3).kind(), io::ErrorKind::WouldBlock);
        for (code, refusal) in [
            (7, SiRefusal::PolicyOff),
            (9, SiRefusal::RejectedThisDrive),
            (10, SiRefusal::RejectedSaved),
        ] {
            let e = result_error(ACTIVATE, code);
            assert_eq!(e.kind(), io::ErrorKind::PermissionDenied);
            assert_eq!(refusal_of(&e), Some(refusal));
            // Still there after crossing a channel, as the receiver worker sends it.
            let (tx, rx) = std::sync::mpsc::channel::<io::Result<String>>();
            tx.send(Err(e)).unwrap();
            assert_eq!(refusal_of(&rx.recv().unwrap().unwrap_err()), Some(refusal));
        }
        assert_eq!(result_error(ACTIVATE, 11).kind(), io::ErrorKind::Other);
    }

    #[test]
    fn jp8_cleanup_only_same_dead_child_then_global_idle() {
        let s = Reply { epoch:2, result:0, device:7, session:1, app:0, state:11, active_device:7,
            child:42, wired_active:false, manual_connect:0, wired_release:0 };
        assert!(jp_stale(&s,42,7,false,2));
        assert!(!jp_stale(&s,42,7,true,5));
        assert!(!jp_stale(&s,42,7,false,1));
        assert!(!jp_stale(&s,41,7,false,3));
        assert!(!jp_stale(&s,42,8,false,3));
        assert!(!jp_stale(&Reply {wired_active:true,..s},42,7,false,3));
        assert!(!jp_stale(&Reply {state:18,..s},42,7,false,3));
        assert!(!jp_idle(&s,2));
        let idle=Reply {app:-1, child:0,..s};
        assert!(jp_idle(&idle,2));
        assert!(!jp_idle(&idle,3));
        assert!(!jp_idle(&Reply {wired_active:true,..idle},2));
        assert!(!jp_idle(&Reply {child:42,..idle},2));
    }

    #[test]
    fn cleanup_reissue_backs_off_only_after_receiver_exit() {
        // A live or respawned receiver keeps the 4 s cadence.
        assert_eq!(cleanup_retry_delay(0, true), Duration::from_secs(4));
        assert_eq!(cleanup_retry_delay(9, true), Duration::from_secs(4));
        // Dead receiver, native SI still busy (A9 state 18): 4, 8, 16, 32 s cap.
        let delays: Vec<u64> = (0..6).map(|n| cleanup_retry_delay(n, false).as_secs()).collect();
        assert_eq!(delays, vec![4, 8, 16, 32, 32, 32]);
        assert_eq!(cleanup_retry_delay(u32::MAX, false), CLEANUP_RETRY_MAX);
    }
    #[test]
    fn premedia_grace_begins_after_receiver_ready_ack() {
        check_first_ready(200);
    }

    #[test]
    fn first_receiver_ready_requires_unchanged_owner() {
        check_first_ready(201);
    }

    fn check_first_ready(confirmed_child: u32) {
        use std::net::{SocketAddr,TcpListener};use std::os::unix::net::UnixListener;
        let path=std::env::temp_dir().join(format!("si-ready-clock-{}-{confirmed_child}.sock",std::process::id()));
        let _=std::fs::remove_file(&path);let unix=UnixListener::bind(&path).unwrap();
        let tcp=TcpListener::bind("127.0.0.1:0").unwrap();let SocketAddr::V4(address)=tcp.local_addr().unwrap()else{unreachable!()};
        let si=std::thread::spawn(move|| {
            for (op, child) in [(HELLO, 0), (UPSERT, 0), (ACTIVATE, 0),
                                (SNAPSHOT, 200), (SNAPSHOT, confirmed_child)] {
                let (mut stream,_)=unix.accept().unwrap();let mut request=[0;SIZE];stream.read_exact(&mut request).unwrap();assert_eq!(request[5],op);
                let mut reply=[0;SIZE];reply[..4].copy_from_slice(b"SIR2");reply[4]=2;reply[5]=op;
                put(&mut reply,8,SIZE as u32);put(&mut reply,12,word(&request,12));reply[16..24].copy_from_slice(&42u64.to_le_bytes());
                for (o,v) in [(36,101),(40,19),(44,0),(48,5),(52,101),(56,child)]{put(&mut reply,o,v);}
                stream.write_all(&reply).unwrap();
            }
        });
        let media=std::thread::spawn(move|| {
            let (mut stream,_)=tcp.accept().unwrap();let mut request=[0;32];stream.read_exact(&mut request).unwrap();assert_eq!(request[5],1);
            std::thread::sleep(Duration::from_millis(50));let ack=Instant::now();stream.write_all(b"CPRA\x02\0\0\0").unwrap();ack
        });
        let mut c=SiReceiverControl::new(&path,5000).unwrap();c.receiver.test_endpoint(address);
        let peer = PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 1]);
        let result = c.begin(8, peer);
        let ack = media.join().unwrap();
        if confirmed_child == 200 {
            result.unwrap();
            assert!(c.binding.as_ref().unwrap().ready_at >= ack);
        } else {
            let (error, cleanup) = result.unwrap_err();
            assert_eq!(error.to_string(), "receiver lost ownership before READY");
            assert!(cleanup && c.binding.as_ref().unwrap().awaiting_restart_start);
        }
        si.join().unwrap();std::fs::remove_file(path).unwrap();
    }
    #[test]
    fn admission_accepts_only_one_replacement_and_ignores_empty_snapshots() {
        let mut child = AdmissionChild::default();
        assert_eq!(child.observe(0).unwrap(), None);
        assert_eq!(child.observe(100).unwrap(), Some(0));
        assert_eq!(child.observe(100).unwrap(), None);
        assert_eq!(child.observe(0).unwrap(), None);
        assert_eq!(child.observe(200).unwrap(), Some(100));
        assert!(child.replaced);
        assert_eq!(child.observe(200).unwrap(), None);
        assert!(child.observe(300).is_err());
        assert_eq!(child.pid, 200);
    }

    #[test]
    fn admission_retries_start_on_replacement_in_the_same_session() {
        use std::net::{SocketAddr, TcpListener};
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!("si-admission-retry-{}.sock", std::process::id()));
        let _ = std::fs::remove_file(&path);
        let unix = UnixListener::bind(&path).unwrap();
        let tcp = TcpListener::bind("127.0.0.1:0").unwrap();
        let SocketAddr::V4(address) = tcp.local_addr().unwrap() else { unreachable!() };
        let si = std::thread::spawn(move || {
            for (op, child) in [(HELLO, 0), (UPSERT, 0), (ACTIVATE, 0),
                (SNAPSHOT, 200), (SNAPSHOT, 201), (SNAPSHOT, 201)]
            {
                let (mut stream, _) = unix.accept().unwrap();
                let mut req = [0; SIZE];
                stream.read_exact(&mut req).unwrap();
                assert_eq!(req[5], op);
                assert_eq!(word(&req, 28), 1);
                if op == SNAPSHOT {
                    assert_eq!(word(&req, 160), 19);
                }
                let mut rep = [0; SIZE];
                rep[..4].copy_from_slice(b"SIR2");
                rep[4] = 2;
                rep[5] = op;
                put(&mut rep, 8, SIZE as u32);
                put(&mut rep, 12, word(&req, 12));
                rep[16..24].copy_from_slice(&42u64.to_le_bytes());
                for (offset, value) in [(36, 101), (40, 19), (44, 0), (48, 5), (52, 101), (56, child)] {
                    put(&mut rep, offset, value);
                }
                stream.write_all(&rep).unwrap();
            }
        });
        let media = std::thread::spawn(move || {
            for ready in [false, true] {
                let (mut stream, _) = tcp.accept().unwrap();
                let mut req = [0; 32];
                stream.read_exact(&mut req).unwrap();
                assert_eq!(req[5], 1);
                assert_eq!(word(&req, 8), 1);
                if ready {
                    stream.write_all(b"CPRA\x02\0\0\0").unwrap();
                }
            }
        });
        let mut receiver = SiReceiverControl::new(&path, 5000).unwrap();
        receiver.receiver.test_endpoint(address);
        receiver.peer = Some(PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 1]));
        receiver.start(1).unwrap();
        let binding = receiver.binding.as_ref().unwrap();
        assert_eq!((binding.session, binding.child), (19, 201));
        assert!(!binding.awaiting_restart_start);
        si.join().unwrap();
        media.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }

    #[test]
    fn startup_wait_is_bounded_and_outlasts_native_si_startup() {
        assert_eq!(startup_wait(None).unwrap(),Duration::from_secs(12));
        assert_eq!(startup_wait(Some("40000")).unwrap(),Duration::from_secs(40));
        for invalid in ["","999","60001","-1000"," 12000","12s","18446744073709551616"] {
            assert!(startup_wait(Some(invalid)).is_err(),"{invalid}");
        }
    }
    #[test]
    fn authenticated_reattach_keeps_native_birth_link_and_rejects_old_feature_link() {
        use std::net::{SocketAddr,TcpListener};use std::os::unix::net::UnixListener;
        let path=std::env::temp_dir().join(format!("si-feature-reattach-{}.sock",std::process::id()));
        let _=std::fs::remove_file(&path);let unix=UnixListener::bind(&path).unwrap();
        let tcp=TcpListener::bind("127.0.0.1:0").unwrap();
        let SocketAddr::V4(address)=tcp.local_addr().unwrap()else{unreachable!()};
        let si=std::thread::spawn(move|| {
            for _ in 0..4 {
                let (mut stream,_)=unix.accept().unwrap();let mut request=[0;SIZE];stream.read_exact(&mut request).unwrap();
                assert_eq!(request[5],SNAPSHOT);assert_eq!(word(&request,28),8);
                let mut reply=[0;SIZE];reply[..6].copy_from_slice(b"SIR2\x02\x02");
                put(&mut reply,8,SIZE as u32);put(&mut reply,12,word(&request,12));reply[16..24].copy_from_slice(&42u64.to_le_bytes());
                for (o,v) in [(36,101),(40,19),(44,0),(48,3),(52,101),(56,200)] {put(&mut reply,o,v);}
                stream.write_all(&reply).unwrap();
            }
        });
        let media=std::thread::spawn(move|| {
            for operation in [9u8,9,10,8] {
                let (mut stream,_)=tcp.accept().unwrap();let mut head=[0;32];stream.read_exact(&mut head).unwrap();
                assert_eq!(head[5],operation);assert_eq!(&head[8..12],&8u32.to_le_bytes());
                if operation==10 {let mut ack=[0;4];stream.read_exact(&mut ack).unwrap();assert_eq!(ack,[0;4]);}
                else {let mut size=[0;2];stream.read_exact(&mut size).unwrap();let mut data=vec![0;u16::from_le_bytes(size)as usize];stream.read_exact(&mut data).unwrap();}
                stream.write_all(b"CPRA\x02\0\0\0").unwrap();
                if operation==10 {stream.write_all(b"\x01\0\0\0\x06\0@@\0\x06\x52\0").unwrap();}
            }
        });
        let peer=PeerIdentity::from_sdk_address([6,5,4,3,2,1]);let mut c=SiReceiverControl::new(&path,5000).unwrap();
        c.receiver.test_endpoint(address);c.receiver.bind_si(42,19);c.peer=Some(peer.clone());
        c.binding=Some(Binding{peer,epoch:42,link:8,caller_link:8,session:19,device:101,child:200,draining:false,awaiting_restart_start:false,ready_at:Instant::now()});
        assert!(c.semantic(9,1,b"@@\0\x06\x52\x01").is_err());
        c.semantic(9,0,b"@@\0\x06\x1d\x01").unwrap();
        c.semantic(9,1,b"@@\0\x06\x52\x01").unwrap();
        assert!(c.semantic_outgoing(9).unwrap().is_some());c.now_playing(9,b"@@\0\x06\x50\x01").unwrap();
        assert!(c.semantic(8,1,b"@@\0\x06\x52\x01").is_err());
        assert!(c.now_playing(8,b"@@\0\x06\x50\x01").is_err());
        c.peer=Some(PeerIdentity::from_sdk_address([1,2,3,4,5,6]));assert!(c.semantic(10,0,b"Identify").is_err());
        assert_eq!(c.binding.as_ref().unwrap().link,8);
        si.join().unwrap();media.join().unwrap();std::fs::remove_file(path).unwrap();
    }
    #[test]
    fn native_end_does_not_rearm_until_si_idle_and_old_child_exited() {
        use std::net::{SocketAddr, TcpListener};
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!("si-media-end-{}.sock", std::process::id()));
        let _ = std::fs::remove_file(&path);
        let unix = UnixListener::bind(&path).unwrap();
        let tcp = TcpListener::bind("127.0.0.1:0").unwrap();
        let SocketAddr::V4(address) = tcp.local_addr().unwrap() else {
            unreachable!()
        };
        let si = std::thread::spawn(move || {
            // Active; context disappeared; cancel accepted; idle with live old
            // child; only then idle with the retained child cleared by SI.
            for (operation, app, child) in [
                (SNAPSHOT, 0, 200),
                (SNAPSHOT, 0, 200),
                (CANCEL, 0, 200),
                (SNAPSHOT, -1, 200),
                (SNAPSHOT, -1, 0),
            ] {
                let (mut stream, _) = unix.accept().unwrap();
                stream
                    .set_read_timeout(Some(Duration::from_secs(2)))
                    .unwrap();
                let mut request = [0; SIZE];
                stream.read_exact(&mut request).unwrap();
                assert_eq!(request[5], operation);
                assert_eq!(word(&request, 160), 19);
                let mut response = [0; SIZE];
                response[..4].copy_from_slice(b"SIR2");
                response[4] = 2;
                response[5] = operation;
                put(&mut response, 8, 192);
                put(&mut response, 12, word(&request, 12));
                response[16..24].copy_from_slice(&42u64.to_le_bytes());
                put(&mut response, 36, 101);
                put(&mut response, 40, 19);
                put(&mut response, 44, app as u32);
                put(&mut response, 48, 5);
                put(&mut response, 52, if app == 0 { 101 } else { 0 });
                put(&mut response, 56, child);
                stream.write_all(&response).unwrap();
            }
        });
        let media = std::thread::spawn(move || {
            for (operation, state) in [(7, 7), (6, 7), (7, 4), (6, 4), (2, 0)] {
                let (mut stream, _) = tcp.accept().unwrap();
                stream
                    .set_read_timeout(Some(Duration::from_secs(2)))
                    .unwrap();
                let mut request = [0; 32];
                stream.read_exact(&mut request).unwrap();
                assert_eq!(&request[..5], b"CPRX\x03");
                assert_eq!(request[5], operation);
                assert_eq!(word(&request, 8), 8);
                assert_eq!(word(&request, 24), 19);
                stream.write_all(b"CPRA\x02\0\0\0").unwrap();
                stream.write_all(&[state, 0, 0, 0]).unwrap();
            }
        });
        let peer = PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 1]);
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        c.receiver.test_endpoint(address);
        c.receiver.bind_si(42, 19);
        c.binding = Some(Binding {
            peer,
            epoch: 42,
            link: 8,
            caller_link: 8,
            session: 19,
            device: 101,
            child: 200,
            draining: false,
            awaiting_restart_start: false,
            ready_at: Instant::now(),
        });
        assert_eq!(c.poll().unwrap(), ReceiverPhase::Streaming);
        assert_eq!(c.poll().unwrap(), ReceiverPhase::Draining);
        assert!(c.binding.is_some());
        assert_eq!(c.poll().unwrap(), ReceiverPhase::Draining);
        assert!(c.binding.is_some());
        assert_eq!(c.poll().unwrap(), ReceiverPhase::Ended);
        assert!(c.binding.is_none());
        si.join().unwrap();
        media.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }
    fn idle_si_mock(path: &std::path::Path, replies: Vec<(u8, u32, i32, u32)>) -> std::thread::JoinHandle<()> {
        use std::os::unix::net::UnixListener;
        let _ = std::fs::remove_file(path);
        let unix = UnixListener::bind(path).unwrap();
        std::thread::spawn(move || {
            for (operation, device, app, child) in replies {
                let (mut stream, _) = unix.accept().unwrap();
                stream.set_read_timeout(Some(Duration::from_secs(2))).unwrap();
                let mut request = [0; SIZE];
                stream.read_exact(&mut request).unwrap();
                assert_eq!(request[5], operation);
                let mut response = [0; SIZE];
                response[..4].copy_from_slice(b"SIR2");
                response[4] = 2;
                response[5] = operation;
                put(&mut response, 8, 192);
                put(&mut response, 12, word(&request, 12));
                response[16..24].copy_from_slice(&42u64.to_le_bytes());
                put(&mut response, 36, device);
                put(&mut response, 40, if device == 0 { 0 } else { 19 });
                put(&mut response, 44, app as u32);
                put(&mut response, 48, 5);
                put(&mut response, 52, 0);
                put(&mut response, 56, child);
                stream.write_all(&response).unwrap();
            }
        })
    }
    fn draining_live_pid_binding() -> Binding {
        Binding {
            peer: PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 9]),
            epoch: 42,
            link: 8,
            caller_link: 8,
            session: 19,
            device: 101,
            // This test process stands in for an unreaped or EPERM child.
            child: std::process::id(),
            draining: true,
            awaiting_restart_start: false,
            ready_at: Instant::now(),
        }
    }
    #[test]
    fn idle_si_releases_a_drained_child_whose_pid_still_answers_after_bound() {
        let path = std::env::temp_dir().join(format!("si-idle-live-{}.sock", std::process::id()));
        let si = idle_si_mock(&path, vec![(SNAPSHOT, 101, -1, 0), (SNAPSHOT, 101, -1, 0)]);
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        c.binding = Some(draining_live_pid_binding());
        assert_eq!(c.poll().unwrap(), ReceiverPhase::Draining);
        assert!(c.idle_live_since.is_some());
        c.idle_live_since = Some(Instant::now() - IDLE_LIVE_PID_BOUND - Duration::from_millis(1));
        assert_eq!(c.poll().unwrap(), ReceiverPhase::Ended);
        assert!(c.binding.is_none());
        si.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }
    #[test]
    fn removed_phone_record_releases_on_global_idle_after_bound() {
        let path = std::env::temp_dir().join(format!("si-idle-removed-{}.sock", std::process::id()));
        // Keyed snapshot no longer names the phone; the global snapshot is idle.
        let si = idle_si_mock(&path, vec![
            (SNAPSHOT, 0, -1, 0), (SNAPSHOT, 0, -1, 0),
            (SNAPSHOT, 0, -1, 0), (SNAPSHOT, 0, -1, 0),
        ]);
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        c.binding = Some(draining_live_pid_binding());
        assert!(c.poll().is_err());
        assert!(c.binding.is_some() && c.idle_live_since.is_some());
        c.idle_live_since = Some(Instant::now() - IDLE_LIVE_PID_BOUND - Duration::from_millis(1));
        assert_eq!(c.poll().unwrap(), ReceiverPhase::Ended);
        assert!(c.binding.is_none());
        si.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }
    #[test]
    fn busy_si_keeps_draining_even_after_bound() {
        let path = std::env::temp_dir().join(format!("si-busy-live-{}.sock", std::process::id()));
        let si = idle_si_mock(&path, vec![(SNAPSHOT, 101, -1, 0), (SNAPSHOT, 101, 0, 0)]);
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        c.binding = Some(draining_live_pid_binding());
        assert_eq!(c.poll().unwrap(), ReceiverPhase::Draining);
        c.idle_live_since = Some(Instant::now() - IDLE_LIVE_PID_BOUND - Duration::from_millis(1));
        // Native app 0 again: SI is not idle, so the bound must not release.
        assert_ne!(c.poll().unwrap(), ReceiverPhase::Ended);
        assert!(c.binding.is_some() && c.idle_live_since.is_none());
        si.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }
    #[test]
    fn si_restart_waits_for_fresh_idle_without_cancelling_wired_context() {
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!("si-fresh-epoch-{}.sock", std::process::id()));
        let _ = std::fs::remove_file(&path);
        let listener = UnixListener::bind(&path).unwrap();
        let server = std::thread::spawn(move || {
            for (operation, app, active) in [
                (SNAPSHOT, 0, 1),
                (HELLO, 0, 1),
                (SNAPSHOT, -1, 0),
                (HELLO, -1, 0),
            ] {
                let (mut stream, _) = listener.accept().unwrap();
                stream
                    .set_read_timeout(Some(Duration::from_secs(2)))
                    .unwrap();
                let mut request = [0; SIZE];
                stream.read_exact(&mut request).unwrap();
                assert_eq!(request[5], operation);
                let mut response = [0; SIZE];
                response[..4].copy_from_slice(b"SIR2");
                response[4] = 2;
                response[5] = operation;
                put(&mut response, 8, SIZE as u32);
                put(&mut response, 12, word(&request, 12));
                response[16..24].copy_from_slice(&99u64.to_le_bytes());
                put(&mut response, 44, app as u32);
                put(&mut response, 52, active);
                stream.write_all(&response).unwrap();
            }
        });
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        c.binding = Some(Binding {
            peer: PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 1]),
            epoch: 42,
            link: 8,
            caller_link: 8,
            session: 19,
            device: 101,
            child: 200,
            draining: false,
            awaiting_restart_start: false,
            ready_at: Instant::now(),
        });
        assert_eq!(c.poll().unwrap(), ReceiverPhase::WiredPreempted);
        assert!(c.binding.is_some());
        assert_eq!(c.poll().unwrap(), ReceiverPhase::Ended);
        assert!(c.binding.is_none());
        server.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }
    #[test]
    fn rfcomm_reset_retains_active_binding_and_health_without_detach() {
        use std::net::{SocketAddr, TcpListener};
        use std::os::unix::net::UnixListener;
        let path =
            std::env::temp_dir().join(format!("si-detached-health-{}.sock", std::process::id()));
        let _ = std::fs::remove_file(&path);
        let unix = UnixListener::bind(&path).unwrap();
        let tcp = TcpListener::bind("127.0.0.1:0").unwrap();
        let SocketAddr::V4(address) = tcp.local_addr().unwrap() else {
            unreachable!()
        };
        let si = std::thread::spawn(move || {
            for _ in 0..2 {
                let (mut stream, _) = unix.accept().unwrap();
                stream
                    .set_read_timeout(Some(Duration::from_secs(2)))
                    .unwrap();
                let mut request = [0; SIZE];
                stream.read_exact(&mut request).unwrap();
                assert_eq!(request[5], SNAPSHOT); // No DETACH/CANCEL on lost bootstrap.
                let mut response = [0; SIZE];
                response[..4].copy_from_slice(b"SIR2");
                response[4] = 2;
                response[5] = SNAPSHOT;
                put(&mut response, 8, SIZE as u32);
                put(&mut response, 12, word(&request, 12));
                response[16..24].copy_from_slice(&42u64.to_le_bytes());
                for (offset, value) in [(36, 101), (40, 19), (44, 0), (48, 5), (52, 101), (56, 200)]
                {
                    put(&mut response, offset, value);
                }
                stream.write_all(&response).unwrap();
            }
        });
        let media = std::thread::spawn(move || {
            for (operation, busy) in [(2, true), (7, false), (6, false)] {
                let (mut stream, _) = tcp.accept().unwrap();
                stream
                    .set_read_timeout(Some(Duration::from_secs(2)))
                    .unwrap();
                let mut request = [0; 32];
                stream.read_exact(&mut request).unwrap();
                assert_eq!(request[5], operation);
                stream
                    .write_all(if busy {
                        b"CPRA\x02\x03\0\0"
                    } else {
                        b"CPRA\x02\0\0\0"
                    })
                    .unwrap();
                if !busy {
                    stream.write_all(&[7, 0, 0, 0]).unwrap();
                }
            }
        });
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        c.receiver.test_endpoint(address);
        c.receiver.bind_si(42, 19);
        c.binding = Some(Binding {
            peer: PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 1]),
            epoch: 42,
            link: 8,
            caller_link: 8,
            session: 19,
            device: 101,
            child: 200,
            draining: false,
            awaiting_restart_start: false,
            ready_at: Instant::now(),
        });
        c.stop(8).unwrap();
        assert!(c.binding.is_some());
        c.set_peer(None).unwrap();
        assert_eq!(c.poll().unwrap(), ReceiverPhase::Streaming);
        assert_eq!(c.binding.as_ref().unwrap().session, 19);
        si.join().unwrap();
        media.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }
    #[test]
    fn live_phone_rename_only_upserts_the_same_transport_and_session() {
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!("si-rename-{}.sock", std::process::id()));
        let _ = std::fs::remove_file(&path);
        let listener = UnixListener::bind(&path).unwrap();
        let mut control = SiReceiverControl::new(&path, 5000).unwrap();
        let mut peer = PeerIdentity::from_sdk_address([1, 2, 3, 4, 5, 6]);
        control.peer = Some(peer.clone());
        control.binding = Some(Binding {
            peer: peer.clone(),
            epoch: 42,
            link: 8,
            caller_link: 8,
            session: 19,
            device: 101,
            child: 200,
            draining: false,
            awaiting_restart_start: false,
            ready_at: Instant::now(),
        });
        let server = std::thread::spawn(move || {
            let (mut stream, _) = listener.accept().unwrap();
            stream
                .set_read_timeout(Some(Duration::from_secs(2)))
                .unwrap();
            let mut request = [0; SIZE];
            stream.read_exact(&mut request).unwrap();
            assert_eq!(request[5], UPSERT);
            assert_eq!(&request[32..53], b"bt:01:02:03:04:05:06\0");
            assert_eq!(&request[64..78], b"Actual iPhone\0");
            assert_eq!(word(&request, 28), 8);
            assert_eq!(word(&request, 160), 19);
            let mut response = [0; SIZE];
            response[..4].copy_from_slice(b"SIR2");
            response[4] = 2;
            response[5] = UPSERT;
            put(&mut response, 8, 192);
            put(&mut response, 12, word(&request, 12));
            response[16..24].copy_from_slice(&42u64.to_le_bytes());
            put(&mut response, 36, 101);
            put(&mut response, 40, 19);
            stream.write_all(&response).unwrap();
            listener.set_nonblocking(true).unwrap();
            listener
        });
        peer.name = "Actual iPhone".into();
        control.set_peer(Some(peer.clone())).unwrap();
        let listener = server.join().unwrap();
        assert_eq!(control.binding.as_ref().unwrap().peer.name, peer.name);
        assert_eq!(control.binding.as_ref().unwrap().child, 200);
        control.set_peer(Some(peer)).unwrap(); // Duplicate name does not republish.
        control
            .set_peer(Some(PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 1])))
            .unwrap();
        assert_eq!(control.binding.as_ref().unwrap().device, 101);
        assert_eq!(
            listener.accept().unwrap_err().kind(),
            io::ErrorKind::WouldBlock
        );
        std::fs::remove_file(path).unwrap();
    }
    #[test]
    fn prepublish_shows_the_phone_once_per_generation_without_activate() {
        let path = std::env::temp_dir().join(format!("si-prepub-{}.sock", std::process::id()));
        let server = idle_si_mock(&path, vec![(HELLO, 0, -1, 0), (UPSERT, 101, -1, 0)]);
        let mut control = SiReceiverControl::new(&path, 5000).unwrap();
        let peer = PeerIdentity::from_sdk_address([1, 2, 3, 4, 5, 6]);
        assert!(control.prepublish(7, &peer).unwrap());
        server.join().unwrap(); // exactly HELLO then UPSERT: no ACTIVATE
        assert_eq!(control.next_si_link, 1);
        assert!(control.binding.is_none());
        // Same generation and phone: nothing more is sent (the mock is gone).
        assert!(!control.prepublish(7, &peer).unwrap());
        // Never for a zero generation, a placeholder address or a bound receiver.
        assert!(!control.prepublish(0, &peer).unwrap());
        let zero = PeerIdentity::from_sdk_address([0; 6]);
        assert!(!control.prepublish(8, &zero).unwrap());
        control.binding = Some(draining_live_pid_binding());
        assert!(!control.prepublish(9, &peer).unwrap());
        assert_eq!(control.next_si_link, 1);
        let _ = std::fs::remove_file(path);
    }
    #[test]
    fn wire_matches_c_layout_and_rejects_wrong_envelopes() {
        let p = PeerIdentity::from_sdk_address([1, 2, 3, 4, 5, 6]);
        let f = encode(UPSERT, 0, 9, 0x1122334455667788, 7, 3, 0, &p).unwrap();
        assert_eq!(&f[16..24], &0x1122334455667788u64.to_le_bytes());
        assert_eq!(&f[32..53], b"bt:01:02:03:04:05:06\0");
        let mut r = [0; SIZE];
        r[..4].copy_from_slice(b"SIR2");
        r[4] = 2;
        r[5] = UPSERT;
        put(&mut r, 8, 192);
        put(&mut r, 12, 9);
        put(&mut r, 36, 100);
        assert_eq!(decode(&r, UPSERT, 9).unwrap().device, 100);
        r[190] = 1;
        assert!(decode(&r, UPSERT, 9).is_err());
        r[190] = 0;
        assert!(decode(&r, ACTIVATE, 9).is_err());
    }
    #[test]
    fn unbound_watch_reports_each_wired_release_once_and_rebaselines_per_si_epoch() {
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!("si-wired-watch-{}.sock", std::process::id()));
        let _ = std::fs::remove_file(&path);
        let listener = UnixListener::bind(&path).unwrap();
        // (operation, reply epoch, result, word 60)
        let script: Vec<(u8, u64, u32, u32)> = vec![
            (HELLO, 42, 0, 3 << 8),           // Daemon start: baseline, no event.
            (SNAPSHOT, 42, 0, 3 << 8),
            (SNAPSHOT, 42, 0, (3 << 8) | 2),  // Wired became active.
            (SNAPSHOT, 42, 0, 4 << 8),        // Released.
            (SNAPSHOT, 42, 0, 4 << 8),
            (SNAPSHOT, 42, 0, 5 << 8),        // Second unplug: a new event.
            (SNAPSHOT, 99, 2, 0),             // SI restarted: stale epoch.
            (HELLO, 99, 0, 0),                // New baseline, counter restarted.
            (SNAPSHOT, 99, 0, 0),
            (SNAPSHOT, 99, 0, 1 << 8),
        ];
        let served = script.clone();
        let server = std::thread::spawn(move || {
            for (operation, epoch, result, flags) in served {
                let (mut stream, _) = listener.accept().unwrap();
                let mut request = [0; SIZE];
                stream.read_exact(&mut request).unwrap();
                assert_eq!(request[5], operation);
                assert_eq!(&request[32..52], b"wired-release-watch\0");
                assert_eq!(word(&request, 28), 1);
                let mut reply = [0; SIZE];
                reply[..4].copy_from_slice(b"SIR2");
                reply[4] = 2;
                reply[5] = operation;
                put(&mut reply, 8, SIZE as u32);
                put(&mut reply, 12, word(&request, 12));
                reply[16..24].copy_from_slice(&epoch.to_le_bytes());
                put(&mut reply, 32, result);
                put(&mut reply, 44, u32::MAX);
                put(&mut reply, 60, flags);
                stream.write_all(&reply).unwrap();
            }
        });
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        let poll = |c: &mut SiReceiverControl| {
            assert_eq!(c.poll().unwrap(), ReceiverPhase::Unknown);
            c.take_wired_release()
        };
        assert_eq!(poll(&mut c), None); // HELLO + SNAPSHOT
        assert_eq!(poll(&mut c), None);
        assert!(c.client.wired.lock().unwrap().wired_active);
        assert_eq!(poll(&mut c), Some(4));
        assert!(!c.client.wired.lock().unwrap().wired_active);
        assert_eq!(poll(&mut c), None);
        assert_eq!(poll(&mut c), Some(5));
        assert_eq!(poll(&mut c), None); // Restart detected, watch re-greets next.
        assert!(c.watch_failed && c.watch_epoch.is_none());
        assert_eq!(poll(&mut c), None); // HELLO + SNAPSHOT at the new epoch.
        assert!(!c.watch_failed);
        assert_eq!(poll(&mut c), Some(1));
        server.join().unwrap();
        std::fs::remove_file(&path).unwrap();
        // SI absent: quiet Unknown, never an error for the heartbeat to repeat.
        assert_eq!(poll(&mut c), None);
        assert!(c.watch_failed);
    }
    #[test]
    fn release_counter_shares_the_presence_word_and_old_si_reads_as_zero() {
        let mut r = [0; SIZE];
        r[..4].copy_from_slice(b"SIR2");
        r[4] = 2;
        r[5] = SNAPSHOT;
        put(&mut r, 8, 192);
        put(&mut r, 12, 9);
        r[16..24].copy_from_slice(&7u64.to_le_bytes());
        put(&mut r, 60, 1); // An SI without the counter: presence only.
        let old = decode(&r, SNAPSHOT, 9).unwrap();
        assert_eq!((old.wired_active, old.wired_release), (false, 0));
        put(&mut r, 60, 0x00AB_CD03);
        let new = decode(&r, SNAPSHOT, 9).unwrap();
        assert_eq!((new.wired_active, new.wired_release), (true, 0xABCD));
        let mut watch = WiredWatch::default();
        watch.observe(&old);
        assert_eq!(watch.pending, None);
        watch.observe(&old);
        assert_eq!(watch.pending, None); // A constant zero never fires.
        watch.observe(&new);
        assert_eq!(watch.pending, Some(0xABCD));
    }
    #[test]
    fn missing_peer_never_contacts_or_starts_si() {
        let mut c = SiReceiverControl::new("/tmp/nonexistent-si-test", 5000).unwrap();
        assert_eq!(c.start(1).unwrap_err().kind(), io::ErrorKind::InvalidData);
        assert!(c.binding.is_none());
    }
    #[test]
    fn lost_ack_and_pending_retry_exact_request_then_reject_restart() {
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!("si-rpc-{}.sock", std::process::id()));
        let _ = std::fs::remove_file(&path);
        let listener = UnixListener::bind(&path).unwrap();
        let client = Client::new(path.clone()).unwrap();
        let server = std::thread::spawn(move || {
            let mut original = None;
            for attempt in 0..4 {
                let (mut stream, _) = listener.accept().unwrap();
                stream
                    .set_read_timeout(Some(Duration::from_secs(2)))
                    .unwrap();
                let mut f = [0; SIZE];
                stream.read_exact(&mut f).unwrap();
                if attempt < 3 {
                    if let Some(old) = original {
                        assert_eq!(f, old);
                    } else {
                        original = Some(f);
                    }
                }
                if attempt == 0 {
                    continue;
                } // mutation may have applied; reply lost
                let mut response = [0; SIZE];
                response[..4].copy_from_slice(b"SIR2");
                response[4] = 2;
                response[5] = f[5];
                put(&mut response, 8, 192);
                put(&mut response, 12, word(&f, 12));
                response[16..24]
                    .copy_from_slice(&(if attempt == 3 { 99u64 } else { 42u64 }).to_le_bytes());
                put(&mut response, 32, if attempt == 1 { 6 } else { 0 });
                stream.write_all(&response).unwrap();
            }
        });
        let peer = PeerIdentity::from_sdk_address([1, 2, 3, 4, 5, 6]);
        assert_eq!(client.call(UPSERT, 42, 3, 0, &peer).unwrap().epoch, 42);
        assert_eq!(
            client.call(SNAPSHOT, 42, 3, 0, &peer).unwrap_err().kind(),
            io::ErrorKind::ConnectionAborted
        );
        server.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }
    #[test]
    fn stop_after_failed_start_still_cancels_and_removes_when_bridge_not_active() {
        use std::net::{SocketAddr, TcpListener};
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!("si-stop-inactive-{}.sock", std::process::id()));
        let _ = std::fs::remove_file(&path);
        let unix = UnixListener::bind(&path).unwrap();
        let tcp = TcpListener::bind("127.0.0.1:0").unwrap();
        let SocketAddr::V4(address) = tcp.local_addr().unwrap() else {
            unreachable!()
        };
        let si = std::thread::spawn(move || {
            for op in [SNAPSHOT, CANCEL, REMOVE] {
                let (mut stream, _) = unix.accept().unwrap();
                let mut req = [0; SIZE];
                stream.read_exact(&mut req).unwrap();
                assert_eq!(req[5], op);
                let mut rep = [0; SIZE];
                rep[..4].copy_from_slice(b"SIR2");
                rep[4] = 2;
                rep[5] = op;
                put(&mut rep, 8, SIZE as u32);
                put(&mut rep, 12, word(&req, 12));
                rep[16..24].copy_from_slice(&42u64.to_le_bytes());
                for (o, v) in [(36, 101), (40, 19), (44, 0), (48, 5), (52, 101), (56, 200)] {
                    put(&mut rep, o, v);
                }
                stream.write_all(&rep).unwrap();
            }
        });
        let media = std::thread::spawn(move || {
            let (mut stream, _) = tcp.accept().unwrap();
            let mut req = [0; 32];
            stream.read_exact(&mut req).unwrap();
            assert_eq!(req[5], 2);
            // Bridge returns BAD_REQUEST (2) because START never became active.
            stream.write_all(b"CPRA\x02\x02\0\0").unwrap();
        });
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        c.receiver.test_endpoint(address);
        c.receiver.bind_si(42, 19);
        c.binding = Some(Binding {
            peer: PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 1]),
            epoch: 42,
            link: 8,
            caller_link: 8,
            session: 19,
            device: 101,
            child: 200,
            draining: false,
            awaiting_restart_start: false,
            ready_at: Instant::now(),
        });
        assert_eq!(c.stop(8).unwrap_err().kind(), io::ErrorKind::WouldBlock);
        assert!(c.binding.as_ref().unwrap().draining);
        si.join().unwrap();
        media.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }

    #[test]
    fn draining_stop_escalates_cancel_and_remove_if_si_respawns_child() {
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!("si-drain-respawn-{}.sock", std::process::id()));
        let _ = std::fs::remove_file(&path);
        let unix = UnixListener::bind(&path).unwrap();
        let si = std::thread::spawn(move || {
            for (op, app, child) in [
                (SNAPSHOT, 0i32, 300u32), // SI watchdog respawned child 300 != 200
                (CANCEL, 0, 300),
                (REMOVE, 0, 300),
                (SNAPSHOT, -1, 0),        // Now cleanly drained!
            ] {
                let (mut stream, _) = unix.accept().unwrap();
                let mut req = [0; SIZE];
                stream.read_exact(&mut req).unwrap();
                assert_eq!(req[5], op);
                let mut rep = [0; SIZE];
                rep[..4].copy_from_slice(b"SIR2");
                rep[4] = 2;
                rep[5] = op;
                put(&mut rep, 8, SIZE as u32);
                put(&mut rep, 12, word(&req, 12));
                rep[16..24].copy_from_slice(&42u64.to_le_bytes());
                for (o, v) in [
                    (36, 101),
                    (40, 19),
                    (44, app as u32),
                    (48, 5),
                    (52, if app == 0 { 101 } else { 0 }),
                    (56, child),
                ] {
                    put(&mut rep, o, v);
                }
                stream.write_all(&rep).unwrap();
            }
        });
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        c.binding = Some(Binding {
            peer: PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 1]),
            epoch: 42,
            link: 8,
            caller_link: 8,
            session: 19,
            device: 101,
            child: 200,
            draining: true,
            awaiting_restart_start: false,
            ready_at: Instant::now(),
        });
        assert_eq!(c.stop(8).unwrap_err().kind(), io::ErrorKind::WouldBlock);
        assert_eq!(c.binding.as_ref().unwrap().child, 300);
        c.stop(8).unwrap();
        assert!(c.binding.is_none());
        si.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }

    #[test]
    fn synthetic_high_generation_never_poisons_subsequent_rfcomm_si_link() {
        use std::net::{SocketAddr, TcpListener};
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!("si-monotonic-link-{}.sock", std::process::id()));
        let _ = std::fs::remove_file(&path);
        let unix = UnixListener::bind(&path).unwrap();
        let tcp = TcpListener::bind("127.0.0.1:0").unwrap();
        let SocketAddr::V4(address) = tcp.local_addr().unwrap() else {
            unreachable!()
        };
        let si = std::thread::spawn(move || {
            let mut max_seen_link = 0u32;
            let mut seen_links = Vec::new();
            // 1) Synthetic 0x8000_0001: HELLO, UPSERT, ACTIVATE (returns SI_BUSY=3 -> stops)
            // 2) RFCOMM 1: activate, then check the child before and after START.
            for (op, result, child, session) in [
                (HELLO, 0u32, 0u32, 0u32),
                (UPSERT, 0, 0, 0),
                (ACTIVATE, 3, 0, 0),
                (HELLO, 0, 0, 0),
                (UPSERT, 0, 0, 0),
                (ACTIVATE, 0, 0, 21),
                (SNAPSHOT, 0, 305, 21),
                (SNAPSHOT, 0, 305, 21),
            ] {
                let (mut stream, _) = unix.accept().unwrap();
                let mut req = [0; SIZE];
                stream.read_exact(&mut req).unwrap();
                assert_eq!(req[5], op);
                let req_link = word(&req, 28);
                if op == UPSERT {
                    // Mimic si_controller.c:351: reject any lower link within same daemon epoch!
                    assert!(
                        req_link >= max_seen_link,
                        "SI_STALE poison: req_link={req_link} < max_seen_link={max_seen_link}"
                    );
                    max_seen_link = req_link;
                    seen_links.push(req_link);
                }
                let mut rep = [0; SIZE];
                rep[..4].copy_from_slice(b"SIR2");
                rep[4] = 2;
                rep[5] = op;
                put(&mut rep, 8, SIZE as u32);
                put(&mut rep, 12, word(&req, 12));
                rep[16..24].copy_from_slice(&77u64.to_le_bytes());
                put(&mut rep, 32, result);
                put(&mut rep, 36, 101);
                put(&mut rep, 40, session);
                put(&mut rep, 44, if session != 0 { 0 } else { u32::MAX });
                put(&mut rep, 48, 5);
                put(&mut rep, 52, if session != 0 { 101 } else { 0 });
                put(&mut rep, 56, child);
                stream.write_all(&rep).unwrap();
            }
            assert_eq!(seen_links, vec![1, 2]);
        });
        let media = std::thread::spawn(move || {
            let (mut stream, _) = tcp.accept().unwrap();
            let mut req = [0; 32];
            stream.read_exact(&mut req).unwrap();
            assert_eq!(req[5], 1);
            assert_eq!(word(&req, 8), 2);
            stream.write_all(b"CPRA\x02\0\0\0").unwrap();
        });
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        c.receiver.test_endpoint(address);
        c.set_peer(Some(PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 1]))).unwrap();
        // Synthetic high generation fails ACTIVATE after UPSERT:
        assert!(c.start(0x8000_0001).is_err());
        // Subsequent genuine RFCOMM gen=1 must get strictly higher SI link (2 > 1) and succeed!
        c.start(1).unwrap();
        assert_eq!(c.binding.as_ref().unwrap().link, 2);
        assert_eq!(c.binding.as_ref().unwrap().caller_link, 1);
        si.join().unwrap();
        media.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }

    #[test]
    fn same_caller_restarted_reuses_si_link_without_si_busy() {
        use std::net::{SocketAddr, TcpListener};
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!("si-reuse-link-{}.sock", std::process::id()));
        let _ = std::fs::remove_file(&path);
        let unix = UnixListener::bind(&path).unwrap();
        let tcp = TcpListener::bind("127.0.0.1:0").unwrap();
        let SocketAddr::V4(address) = tcp.local_addr().unwrap() else {
            unreachable!()
        };
        let si = std::thread::spawn(move || {
            for op in [HELLO, UPSERT, ACTIVATE, SNAPSHOT, SNAPSHOT] {
                let (mut stream, _) = unix.accept().unwrap();
                let mut req = [0; SIZE];
                stream.read_exact(&mut req).unwrap();
                assert_eq!(req[5], op);
                if matches!(op, UPSERT | ACTIVATE | SNAPSHOT) {
                    // Must reuse existing binding.link=8, never allocate a new link that hits SI_BUSY!
                    assert_eq!(word(&req, 28), 8);
                }
                let mut rep = [0; SIZE];
                rep[..4].copy_from_slice(b"SIR2");
                rep[4] = 2;
                rep[5] = op;
                put(&mut rep, 8, SIZE as u32);
                put(&mut rep, 12, word(&req, 12));
                rep[16..24].copy_from_slice(&42u64.to_le_bytes());
                for (o, v) in [(36, 101), (40, 19), (44, 0), (48, 5), (52, 101), (56, 201)] {
                    put(&mut rep, o, v);
                }
                stream.write_all(&rep).unwrap();
            }
        });
        let media = std::thread::spawn(move || {
            let (mut stream, _) = tcp.accept().unwrap();
            let mut req = [0; 32];
            stream.read_exact(&mut req).unwrap();
            assert_eq!(req[5], 1);
            assert_eq!(word(&req, 8), 8);
            stream.write_all(b"CPRA\x02\0\0\0").unwrap();
        });
        let peer = PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 1]);
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        c.receiver.test_endpoint(address);
        c.peer = Some(peer.clone());
        c.next_si_link = 8;
        c.binding = Some(Binding {
            peer,
            epoch: 42,
            link: 8,
            caller_link: 5,
            session: 19,
            device: 101,
            child: 200,
            draining: false,
            awaiting_restart_start: false,
            ready_at: Instant::now(),
        });
        c.start(5).unwrap();
        assert_eq!(c.binding.as_ref().unwrap().link, 8);
        assert_eq!(c.binding.as_ref().unwrap().caller_link, 5);
        assert_eq!(c.binding.as_ref().unwrap().child, 201);
        si.join().unwrap();
        media.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }

    #[test]
    fn update_peer_name_renames_active_binding_in_place_without_rfcomm_peer() {
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!("si-wifi-rename-{}.sock", std::process::id()));
        let _ = std::fs::remove_file(&path);
        let listener = UnixListener::bind(&path).unwrap();
        let mut control = SiReceiverControl::new(&path, 5000).unwrap();
        let peer = PeerIdentity::from_sdk_address([1, 2, 3, 4, 5, 6]);
        // Simulate Wi-Fi iAPChannel after disableBluetooth: RFCOMM peer is None, binding is live!
        control.peer = None;
        control.binding = Some(Binding {
            peer,
            epoch: 42,
            link: 8,
            caller_link: 8,
            session: 19,
            device: 101,
            child: 200,
            draining: false,
            awaiting_restart_start: false,
            ready_at: Instant::now(),
        });
        let server = std::thread::spawn(move || {
            let (mut stream, _) = listener.accept().unwrap();
            stream
                .set_read_timeout(Some(Duration::from_secs(2)))
                .unwrap();
            let mut request = [0; SIZE];
            stream.read_exact(&mut request).unwrap();
            assert_eq!(request[5], UPSERT);
            assert_eq!(&request[32..53], b"bt:01:02:03:04:05:06\0");
            assert_eq!(&request[64..76], b"Luka iPhone\0");
            assert_eq!(word(&request, 28), 8);
            let mut reply = [0; SIZE];
            reply[..4].copy_from_slice(b"SIR2");
            reply[4] = 2;
            reply[5] = UPSERT;
            put(&mut reply, 8, SIZE as u32);
            put(&mut reply, 12, word(&request, 12));
            reply[16..24].copy_from_slice(&42u64.to_le_bytes());
            for (o, v) in [(36, 101), (40, 19), (44, 0), (48, 5), (52, 101), (56, 200)] {
                put(&mut reply, o, v);
            }
            stream.write_all(&reply).unwrap();
        });
        let key = control.update_peer_name("Luka iPhone").unwrap();
        assert_eq!(key.as_deref(), Some("bt:01:02:03:04:05:06"));
        assert_eq!(control.binding.as_ref().unwrap().peer.name, "Luka iPhone");
        server.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }

    #[test]
    fn restarted_same_peer_new_rfcomm_generation_reuses_si_link_and_starts() {
        use std::net::{SocketAddr, TcpListener};
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!(
            "si-restarted-new-gen-{}.sock",
            std::process::id()
        ));
        let _ = std::fs::remove_file(&path);
        let unix = UnixListener::bind(&path).unwrap();
        let tcp = TcpListener::bind("127.0.0.1:0").unwrap();
        let SocketAddr::V4(address) = tcp.local_addr().unwrap() else {
            unreachable!()
        };
        let si = std::thread::spawn(move || {
            // 1) poll() sees watchdog child 201 != 200 -> Restarted
            // 2) start(3) sends HELLO, UPSERT, ACTIVATE, SNAPSHOT all reusing si_link=8
            for op in [SNAPSHOT, HELLO, UPSERT, ACTIVATE, SNAPSHOT, SNAPSHOT] {
                let (mut stream, _) = unix.accept().unwrap();
                let mut req = [0; SIZE];
                stream.read_exact(&mut req).unwrap();
                assert_eq!(req[5], op);
                if matches!(op, UPSERT | ACTIVATE | SNAPSHOT) {
                    assert_eq!(
                        word(&req, 28),
                        8,
                        "must reuse active si_link=8 instead of hitting SI_BUSY"
                    );
                }
                let mut rep = [0; SIZE];
                rep[..4].copy_from_slice(b"SIR2");
                rep[4] = 2;
                rep[5] = op;
                put(&mut rep, 8, SIZE as u32);
                put(&mut rep, 12, word(&req, 12));
                rep[16..24].copy_from_slice(&42u64.to_le_bytes());
                for (o, v) in [(36, 101), (40, 19), (44, 0), (48, 5), (52, 101), (56, 201)] {
                    put(&mut rep, o, v);
                }
                stream.write_all(&rep).unwrap();
            }
        });
        let media = std::thread::spawn(move || {
            // Semantic before start(3) must NOT reach bridge; only OP_START(link=8) arrives.
            let (mut stream, _) = tcp.accept().unwrap();
            let mut req = [0; 32];
            stream.read_exact(&mut req).unwrap();
            assert_eq!(req[5], 1);
            assert_eq!(word(&req, 8), 8);
            stream.write_all(b"CPRA\x02\0\0\0").unwrap();
        });
        let peer = PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 1]);
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        c.receiver.test_endpoint(address);
        c.peer = Some(peer.clone());
        c.next_si_link = 8;
        c.binding = Some(Binding {
            peer,
            epoch: 42,
            link: 8,
            caller_link: 1,
            session: 19,
            device: 101,
            child: 200,
            draining: false,
            awaiting_restart_start: false,
            ready_at: Instant::now(),
        });
        assert_eq!(c.poll().unwrap(), ReceiverPhase::Restarted);
        assert!(c.binding.as_ref().unwrap().awaiting_restart_start);
        assert_eq!(
            c.semantic(3, 0, b"@@\0\x06\x1d\x01").unwrap_err().kind(),
            io::ErrorKind::InvalidData
        );
        // Phone reconnects on brand new RFCOMM generation 3 (caller_link 1 -> 3).
        c.start(3).unwrap();
        let b = c.binding.as_ref().unwrap();
        assert_eq!(b.link, 8);
        assert_eq!(b.caller_link, 3);
        assert_eq!(b.child, 201);
        assert!(!b.awaiting_restart_start);
        si.join().unwrap();
        media.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }

    #[test]
    fn restarted_unstarted_child_skips_health_and_cancels_after_grace() {
        use std::net::{SocketAddr, TcpListener};
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!(
            "si-restarted-idle-cancel-{}.sock",
            std::process::id()
        ));
        let _ = std::fs::remove_file(&path);
        let unix = UnixListener::bind(&path).unwrap();
        let tcp = TcpListener::bind("127.0.0.1:0").unwrap();
        tcp.set_nonblocking(true).unwrap();
        let SocketAddr::V4(address) = tcp.local_addr().unwrap() else {
            unreachable!()
        };
        let si = std::thread::spawn(move || {
            for (op, app, child) in [
                (SNAPSHOT, 0i32, 201u32), // Restarted (200 -> 201)
                (SNAPSHOT, 0, 201),       // Inside grace -> Unknown (no OP_HEALTH!)
                (SNAPSHOT, 0, 201),       // After grace -> CANCEL + REMOVE -> Draining
                (CANCEL, 0, 201),
                (REMOVE, 0, 201),
                (SNAPSHOT, -1, 0),        // Cleanly drained -> Ended, binding cleared
            ] {
                let (mut stream, _) = unix.accept().unwrap();
                let mut req = [0; SIZE];
                stream.read_exact(&mut req).unwrap();
                assert_eq!(req[5], op);
                let mut rep = [0; SIZE];
                rep[..4].copy_from_slice(b"SIR2");
                rep[4] = 2;
                rep[5] = op;
                put(&mut rep, 8, SIZE as u32);
                put(&mut rep, 12, word(&req, 12));
                rep[16..24].copy_from_slice(&42u64.to_le_bytes());
                for (o, v) in [
                    (36, 101),
                    (40, 19),
                    (44, app as u32),
                    (48, 5),
                    (52, if app == 0 { 101 } else { 0 }),
                    (56, child),
                ] {
                    put(&mut rep, o, v);
                }
                stream.write_all(&rep).unwrap();
            }
        });
        let peer = PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 1]);
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        c.receiver.test_endpoint(address);
        c.restart_idle_wait = Duration::from_millis(60);
        c.binding = Some(Binding {
            peer,
            epoch: 42,
            link: 8,
            caller_link: 1,
            session: 19,
            device: 101,
            child: 200,
            draining: false,
            awaiting_restart_start: false,
            ready_at: Instant::now(),
        });
        assert_eq!(c.poll().unwrap(), ReceiverPhase::Restarted);
        assert_eq!(c.poll().unwrap(), ReceiverPhase::Unknown);
        // Must NEVER hit the unstarted TCP bridge with OP_HEALTH!
        assert_eq!(tcp.accept().unwrap_err().kind(), io::ErrorKind::WouldBlock);
        std::thread::sleep(Duration::from_millis(75));
        assert_eq!(c.poll().unwrap(), ReceiverPhase::Draining);
        assert!(c.binding.as_ref().unwrap().draining);
        assert!(!c.binding.as_ref().unwrap().awaiting_restart_start);
        assert_eq!(c.poll().unwrap(), ReceiverPhase::Ended);
        assert!(c.binding.is_none());
        si.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }

    #[test]
    fn different_peer_start_cancels_unstarted_restarted_binding() {
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!(
            "si-restarted-other-peer-{}.sock",
            std::process::id()
        ));
        let _ = std::fs::remove_file(&path);
        let unix = UnixListener::bind(&path).unwrap();
        let si = std::thread::spawn(move || {
            for op in [CANCEL, REMOVE] {
                let (mut stream, _) = unix.accept().unwrap();
                let mut req = [0; SIZE];
                stream.read_exact(&mut req).unwrap();
                assert_eq!(req[5], op);
                assert_eq!(&req[32..53], b"bt:06:05:04:03:02:01\0");
                let mut rep = [0; SIZE];
                rep[..4].copy_from_slice(b"SIR2");
                rep[4] = 2;
                rep[5] = op;
                put(&mut rep, 8, SIZE as u32);
                put(&mut rep, 12, word(&req, 12));
                rep[16..24].copy_from_slice(&42u64.to_le_bytes());
                for (o, v) in [(36, 101), (40, 19), (44, 0), (48, 5), (52, 101), (56, 201)] {
                    put(&mut rep, o, v);
                }
                stream.write_all(&rep).unwrap();
            }
        });
        let peer_a = PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 1]);
        let peer_b = PeerIdentity::from_sdk_address([1, 2, 3, 4, 5, 6]);
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        c.binding = Some(Binding {
            peer: peer_a,
            epoch: 42,
            link: 8,
            caller_link: 1,
            session: 19,
            device: 101,
            child: 201,
            draining: false,
            awaiting_restart_start: true,
            ready_at: Instant::now(),
        });
        c.peer = Some(peer_b);
        let err = c.start(2).unwrap_err();
        assert_eq!(err.kind(), io::ErrorKind::WouldBlock);
        assert!(c.binding.as_ref().unwrap().draining);
        assert!(!c.binding.as_ref().unwrap().awaiting_restart_start);
        si.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }

    #[test]
    fn forget_peer_sends_op12_and_clears_matching_binding() {
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!(
            "si-forget-peer-{}.sock",
            std::process::id()
        ));
        let _ = std::fs::remove_file(&path);
        let unix = UnixListener::bind(&path).unwrap();
        let si = std::thread::spawn(move || {
            let (mut stream, _) = unix.accept().unwrap();
            let mut req = [0; SIZE];
            stream.read_exact(&mut req).unwrap();
            assert_eq!(req[5], FORGET_PEER);
            assert_eq!(&req[32..53], b"bt:06:05:04:03:02:01\0");
            let mut rep = [0; SIZE];
            rep[..4].copy_from_slice(b"SIR2");
            rep[4] = 2;
            rep[5] = FORGET_PEER;
            put(&mut rep, 8, SIZE as u32);
            put(&mut rep, 12, word(&req, 12));
            rep[16..24].copy_from_slice(&42u64.to_le_bytes());
            for (o, v) in [(36, 0), (40, 0), (44, 0), (48, 0), (52, 0), (56, 0)] {
                put(&mut rep, o, v);
            }
            rep[44..48].copy_from_slice(&(-1i32).to_le_bytes());
            stream.write_all(&rep).unwrap();
        });
        let peer_a = PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 1]);
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        c.binding = Some(Binding {
            peer: peer_a,
            epoch: 42,
            link: 8,
            caller_link: 1,
            session: 19,
            device: 101,
            child: 0,
            draining: false,
            awaiting_restart_start: false,
            ready_at: Instant::now(),
        });
        c.forget_peer("bt:06:05:04:03:02:01").unwrap();
        assert!(c.binding.is_none());
        si.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }

    #[test]
    fn clear_refusal_sends_op11_for_the_phone() {
        use std::os::unix::net::UnixListener;
        let path = std::env::temp_dir().join(format!(
            "si-clear-refusal-{}.sock",
            std::process::id()
        ));
        let _ = std::fs::remove_file(&path);
        let unix = UnixListener::bind(&path).unwrap();
        let si = std::thread::spawn(move || {
            let (mut stream, _) = unix.accept().unwrap();
            let mut req = [0; SIZE];
            stream.read_exact(&mut req).unwrap();
            assert_eq!(req[5], CLEAR_REFUSAL);
            assert_eq!(&req[32..53], b"bt:06:05:04:03:02:01\0");
            let mut rep = [0; SIZE];
            rep[..4].copy_from_slice(b"SIR2");
            rep[4] = 2;
            rep[5] = CLEAR_REFUSAL;
            put(&mut rep, 8, SIZE as u32);
            put(&mut rep, 12, word(&req, 12));
            rep[16..24].copy_from_slice(&42u64.to_le_bytes());
            for (o, v) in [(36, 0), (40, 0), (44, 0), (48, 0), (52, 0), (56, 0)] {
                put(&mut rep, o, v);
            }
            rep[44..48].copy_from_slice(&(-1i32).to_le_bytes());
            stream.write_all(&rep).unwrap();
        });
        let mut c = SiReceiverControl::new(&path, 5000).unwrap();
        // As in the forget test: a live binding supplies the SI epoch (no HELLO).
        c.binding = Some(Binding {
            peer: PeerIdentity::from_sdk_address([6, 5, 4, 3, 2, 1]),
            epoch: 42,
            link: 8,
            caller_link: 1,
            session: 19,
            device: 101,
            child: 0,
            draining: false,
            awaiting_restart_start: false,
            ready_at: Instant::now(),
        });
        c.clear_refusal("bt:06:05:04:03:02:01").unwrap();
        si.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }
}
