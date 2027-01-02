// JP CAR page. This mailbox lives in the runtime RAM directory. Never
// enumerate phones from here: the HMI starts from DSIBluetooth.TrustedDevices.
use crate::{bt_reconnect::sdk_address, recovery};
use std::{fs, io::Read, path::{Path, PathBuf}, time::{SystemTime, UNIX_EPOCH}};

// These are observations, never permission to connect. Synthetic generations
// are unique for the lifetime of this process, including graft reconnects.
pub(crate) static JP20_HTTP: std::sync::atomic::AtomicU32 = std::sync::atomic::AtomicU32::new(0);
pub(crate) static JP20_OWNER: std::sync::atomic::AtomicU32 = std::sync::atomic::AtomicU32::new(0);
pub(crate) static SI_WAIT: std::sync::atomic::AtomicBool = std::sync::atomic::AtomicBool::new(false);
pub(crate) const RAM: &str = "/ramdisk/var/run/pcm4-wireless";
pub(crate) const ENABLED: bool = option_env!("PCM4_JP_DEVICES").is_some();

fn read(path: &Path, max: u64) -> Option<String> {
    let mut body = String::new();
    let f = fs::File::open(path).ok()?;
    if !f.metadata().ok()?.is_file() {return None;}
    f.take(max+1).read_to_string(&mut body).ok()?;
    (body.len() <= max as usize).then(||body.trim().to_string())
}

// Same-boot fallback disconnect. The HMI writes this only under the
// supervisor gate. Never treat a malformed refusal as permission to dial.
#[cfg(any(target_os = "nto",test))]
pub(crate) fn inherit_pause(dir: &Path, rejects: &mut crate::coordinator::Rejects) -> std::io::Result<bool> {
    let file=dir.join("jp191-hold");
    let meta=match fs::symlink_metadata(&file) {
        Err(e) if e.kind()==std::io::ErrorKind::NotFound => return Ok(false),
        other => other?,
    };
    let invalid=||std::io::Error::new(std::io::ErrorKind::InvalidData,"JP191 invalid manual hold");
    if !meta.is_file() || meta.len()!=21 {return Err(invalid());}
    let mut body=String::new();
    fs::File::open(&file)?.take(22).read_to_string(&mut body)?;
    let key=body.strip_suffix('\n').filter(|s|s.len()==20).ok_or_else(invalid)?;
    // Rust's unsigned radix parser also accepts "+1". Require the exact
    // shape written by the CAR page, including all five separators.
    if !key.starts_with("bt:") || !key.as_bytes()[3..].iter().enumerate()
        .all(|(i,b)| if i%3==2 {*b==b':'} else {b.is_ascii_hexdigit()}) {
        return Err(invalid());
    }
    let addr=sdk_address(key).ok_or_else(invalid)?;
    rejects.reject(addr,crate::coordinator::RejectReason::PopupThisDrive,"JP191");
    fs::remove_file(file)?;
    Ok(true)
}

pub(crate) fn preferred(policy: &Path) -> Option<String> {
    if !ENABLED && !cfg!(test) {return None;}
    // Including the filename also isolates host tests with different policies.
    let key = read(&policy.with_extension("jp-priority"), 24)?;
    sdk_address(&key)?;
    Some(key)
}

pub(crate) fn forget(policy: &Path, key: &str) {
    if preferred(policy).is_some_and(|p| p.eq_ignore_ascii_case(key)) {
        let _ = fs::remove_file(policy.with_extension("jp-priority"));
    }
}

#[derive(Debug,PartialEq)]
pub(crate) enum Action { Dial(String), Pause(String) }

#[derive(Default)]
pub(crate) struct Mailbox {
    next: u64,
    issued: u64,
    token: String,
    previous: String,
    owner: String,
    serial: u64,
    pause_grace: Option<(String,String,u64)>,
}

pub(crate) fn media_owner(peer: Option<&str>, streaming: bool, draining: bool) -> &str {
    if draining { return "closing"; }
    if !streaming { return "starting"; }
    peer.filter(|k| sdk_address(k).is_some()).unwrap_or("busy")
}

impl Mailbox {
    pub(crate) fn poll(&mut self, now: u64, policy: &Path, owner: &str) -> Option<Action> {
        if !ENABLED || now < self.next {return None;}
        self.next = now.saturating_add(250);
        self.exchange(now, policy, Path::new(RAM), owner)
    }

    fn exchange(&mut self, now: u64, policy: &Path, dir: &Path, owner: &str) -> Option<Action> {
        let path:PathBuf = dir.join("jp-request");
        let request = read(&path, 128);
        if request.is_some() && fs::remove_file(path).is_err() {return None;}
        let elapsed = now.saturating_sub(self.issued);
        if request.is_none() && self.owner==owner && !self.token.is_empty() && elapsed<2000 {return None;}
        let peers = recovery::read_eligible_peers(policy);
        let mut result = None;
        if let Some(line) = &request {
            let mut fields = line.split_ascii_whitespace();
            if let (Some(token), Some(op), Some(key), None) =
                (fields.next(),fields.next(),fields.next(),fields.next())
                && (token==self.token || (token==self.previous && elapsed<1200)
                    || (op=="pause" && self.pause_grace.as_ref().is_some_and(|(t,k,end)| t==token && k==key && now<=*end)))
                && elapsed<4000 && sdk_address(key).is_some() {
                // A tap never preempts an active receiver, a USB phone or a
                // pending pairing. Recheck live policy even with a fresh token.
                if op=="connect" && owner=="idle" && self.owner=="idle"
                    && peers.iter().any(|p|p.key==key) {
                    result = Some(Action::Dial(key.to_owned()));
                } else if op=="pause" && (owner==key || !owner.starts_with("bt:"))
                    && ((key==self.owner && (token==self.token || token==self.previous))
                        || self.pause_grace.as_ref().is_some_and(|(t,k,end)| t==token && k==key && now<=*end)) {
                    // The native TMDeviceControl already handled the disconnect.
                    // This only suppresses redial of that one phone.
                    result = Some(Action::Pause(key.to_owned()));
                }
            }
        }
        if request.is_some() || owner.starts_with("bt:") { self.pause_grace=None; }
        else if self.owner.starts_with("bt:") && !self.token.is_empty() && elapsed<4000 {
            self.pause_grace=Some((self.token.clone(),self.owner.clone(),now.saturating_add(1200).min(self.issued+4000)));
        }
        self.previous.clear();
        if self.owner==owner && request.is_none() && elapsed<=3000 {
            self.previous=std::mem::take(&mut self.token);
        }
        self.token.clear();
        if self.owner != owner {
            let state = match owner { "usb"=>1,"starting"=>2,"closing"=>3,"idle"=>4,
                k if sdk_address(k).is_some()=>5,_=>0 };
            eprintln!("[JP14] page state={state}");
        }
        self.owner=owner.to_string();
        self.issued=now;
        self.serial=self.serial.wrapping_add(1);
        let stamp=SystemTime::now().duration_since(UNIX_EPOCH).ok()?.as_millis();
        let token=format!("{stamp}-{}-{}",std::process::id(),self.serial);
        let mut state=format!("{token} {owner}");
        for p in peers.iter().take(64) {
            state.push(' ');
            state.push_str(&p.key);
        }
        let tmp=dir.join("jp-state.tmp");
        if fs::write(&tmp, state).and_then(|_|fs::rename(tmp,dir.join("jp-state"))).is_ok() {
            self.token=token;
        }
        result
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    const A:&str="bt:01:23:45:67:89:AB";
    const B:&str="bt:10:20:30:40:50:60";
    fn fixture(name:&str)->(PathBuf,PathBuf){
        let dir=std::env::temp_dir().join(format!("jp-devices-{}-{name}",std::process::id()));
        fs::create_dir_all(&dir).unwrap();
        let policy=dir.join("wireless_policy.conf");
        fs::write(&policy,format!("auto=1\nwireless=1\nlast_used={A}\nknown={B}\n")).unwrap();
        (dir,policy)
    }
    #[test]
    fn jp191_manual_hold_is_private_and_one_shot() {
        let (d,_)=fixture("hold");
        let f=d.join("jp191-hold");
        let mut r=crate::coordinator::Rejects::default();
        assert!(!inherit_pause(&d,&mut r).unwrap());
        for data in [format!("{A} {B}"),format!("{A} "),format!("{A}\\n"),format!("{}\n",A.replace("AB","XZ")),format!("{}\n",A.replace("01","+1")),format!("{}\n",A.replace("AB","+B"))] {
            fs::write(&f,data).unwrap();
            assert!(inherit_pause(&d,&mut r).is_err() && !r.contains(sdk_address(A).unwrap()));
        }
        fs::write(&f,format!("{A}\n")).unwrap();
        assert!(inherit_pause(&d,&mut r).unwrap());
        assert!(r.contains(sdk_address(A).unwrap()) && !r.contains(sdk_address(B).unwrap()));
        assert!(!inherit_pause(&d,&mut r).unwrap());
        #[cfg(unix)] {
            let other=d.join("old");
            fs::write(&other,format!("{B}\n")).unwrap();
            std::os::unix::fs::symlink(&other,&f).unwrap();
            assert!(inherit_pause(&d,&mut r).is_err());
        }
        fs::remove_dir_all(d).unwrap();
    }
    #[test]
    fn jp14_streaming_and_pause_order(){
        assert_eq!(media_owner(Some(A),false,false),"starting");
        assert_eq!(media_owner(Some(A),true,true),"closing");
        assert_eq!(media_owner(Some(A),true,false),A);
        assert_eq!(media_owner(None,true,false),"busy");
        let (d,p)=fixture("ordering");
        let mut m=Mailbox::default();
        m.exchange(0,&p,&d,A);
        let pause=format!("{} pause {A}",m.token);
        m.exchange(100,&p,&d,"closing");
        fs::write(d.join("jp-request"),&pause).unwrap();
        assert_eq!(m.exchange(400,&p,&d,"idle"),Some(Action::Pause(A.into())));
        fs::write(d.join("jp-request"),&pause).unwrap();
        assert_eq!(m.exchange(450,&p,&d,"idle"),None);
        fs::remove_dir_all(d).unwrap();
    }
    #[test]
    fn jp_preference_never_adds_or_unlocks_a_peer(){
        let (d,p)=fixture("pref");
        fs::write(p.with_extension("jp-priority"),B).unwrap();
        assert_eq!(recovery::read_eligible_peers(&p)[0].key,B);
        forget(&p,A);
        assert_eq!(preferred(&p).as_deref(),Some(B));
        fs::write(&p,format!("last_used={A}\nknown={B}\ndenied={B}\n")).unwrap();
        assert_eq!(recovery::read_eligible_peers(&p)[0].key,A);
        fs::write(&p,format!("auto=0\nknown={B}\n")).unwrap();
        assert!(recovery::read_eligible_peers(&p).is_empty());
        forget(&p,B);
        assert_eq!(preferred(&p),None);
        fs::remove_dir_all(d).unwrap();
    }
    #[test]
    fn jp_commands_are_one_shot_and_bound_to_owner(){
        let (d,p)=fixture("owner");
        let mut m=Mailbox::default();
        let req=d.join("jp-request");
        m.exchange(0,&p,&d,"idle");
        let tap=format!("{} connect {B}",m.token);
        fs::write(&req,&tap).unwrap();
        assert_eq!(m.exchange(200,&p,&d,"idle"),Some(Action::Dial(B.into())));
        fs::write(&req,&tap).unwrap();
        assert_eq!(m.exchange(300,&p,&d,"idle"),None);
        fs::write(&req,format!("{} connect {B}",m.token)).unwrap();
        assert_eq!(m.exchange(400,&p,&d,"usb"),None);
        m.exchange(500,&p,&d,A);
        fs::write(&req,format!("{} pause {B}",m.token)).unwrap();
        assert_eq!(m.exchange(600,&p,&d,A),None);
        fs::write(&req,format!("{} pause {A}",m.token)).unwrap();
        assert_eq!(m.exchange(700,&p,&d,"busy"),Some(Action::Pause(A.into())));
        fs::remove_dir_all(d).unwrap();
    }
    #[test]
    fn jp_stale_disabled_and_unknown_taps_are_dropped(){
        let (d,p)=fixture("stale");
        let mut m=Mailbox::default();
        let req=d.join("jp-request");
        m.exchange(0,&p,&d,"idle");
        for (t,key) in [(5000,A),(5100,"bt:10:20:30:40:50:61"),(5200,B)] {
            if t==5200 {fs::write(&p,format!("wireless=0\nknown={B}\n")).unwrap();}
            fs::write(&req,format!("{} connect {key}",m.token)).unwrap();
            assert_eq!(m.exchange(t,&p,&d,"idle"),None);
        }
        fs::remove_dir_all(d).unwrap();
    }
}

// Bounded wait, so duplicate DSI updates cannot keep pushing back a dial.
// The caller must still tick while occupied, to cancel any stale queued call.
#[derive(Default)]
pub(crate) struct PairSettle(Option<u64>);
impl PairSettle {
    pub(crate) fn arm(&mut self, now: u64) {
        self.0.get_or_insert(now.saturating_add(5_000));
    }
    pub(crate) fn may_tick(&mut self, now: u64, cancel: bool) -> bool {
        if !cancel && self.0.is_some_and(|deadline| now < deadline) {return false;}
        self.0 = None;
        true
    }
}
pub(crate) fn bt_failed() -> bool {
    Path::new(RAM).join("jp-bt-failed").exists()
}
#[test]
fn jp_pair_prefer_incoming_no_starvation() {
    let mut gate = PairSettle::default();
    assert!(gate.may_tick(0,false));
    gate.arm(10); gate.arm(4_900);
    assert!(!gate.may_tick(5_009,false));
    assert!(gate.may_tick(5_010,false));
    gate.arm(6_000);
    assert!(gate.may_tick(6_100,true));
    assert!(gate.may_tick(6_105,false));
}

fn ap_channel(text: &str, ssid: &str) -> Result<u8, &'static str> {
    let (mut current, mut channel) = (None, None);
    for raw in text.lines() {
        let Some((k, v)) = raw.trim().split_once('=') else { continue };
        let v = v.trim();
        let v = v.strip_prefix('"').and_then(|s|s.strip_suffix('"'))
            .or_else(|| v.strip_prefix('\'').and_then(|s|s.strip_suffix('\''))).unwrap_or(v);
        match k.trim() {
            "SSID" if current.replace(v).is_some() => return Err("ambiguous"),
            "Channel" => {
                // Auto-channel (0) must not hide a later SSID mismatch.
                let n = v.parse::<u8>().ok().filter(|n| (1..=13).contains(n));
                if channel.replace(n).is_some() { return Err("ambiguous"); }
            }
            "BroadcastSSID" if v=="0" => return Err("hidden"),
            _ => {}
        }
    }
    match current {
        Some(s) if s==ssid => channel.flatten().ok_or("unknown"),
        Some(_) => Err("changed"),
        None => Err("unknown"),
    }
}

pub(crate) fn current_channel(ssid: &str, fallback: u8) -> Option<u8> {
    if !crate::wifi_ie::jp_monitor() { return Some(fallback); }
    let text=read(Path::new("/tmp/uaputl.cfg"), 65536);
    match text.as_deref().map(|t| ap_channel(t,ssid)) {
        Some(Ok(n)) => {
            eprintln!("[JP8] AP config match channel={n} refreshed={}", n != fallback);
            Some(n)
        }
        None | Some(Err("unknown")) => {
            eprintln!("[JP8] AP config unknown, using validated boot profile");
            Some(fallback)
        }
        Some(Err(status)) => {
            eprintln!("[JP8] AP config refused reason={status}, restart with current profile");
            None
        }
    }
}

#[test]
fn jp8_ap_profile_is_bound_to_validated_network() {
    assert_eq!(ap_channel("SSID = \"test ssid\"\nChannel=11\n", "test ssid"), Ok(11));
    assert_eq!(ap_channel("SSID=test\nChannel=6", "test"), Ok(6));
    assert_eq!(ap_channel("SSID=test\nChannel=6", "old"), Err("changed"));
    assert_eq!(ap_channel("SSID=test\nBroadcastSSID=0\nChannel=1","test"), Err("hidden"));
    assert!(ap_channel("SSID=test\nChannel=1\nSSID=test","test").is_err());
    assert!(ap_channel("SSID=test\nChannel=0","test").is_err());
    assert_eq!(ap_channel("Channel=0\nSSID=other","test"),Err("changed"));
    assert_eq!(ap_channel("Channel=0\nSSID=test\nBroadcastSSID=0","test"),Err("hidden"));
    assert_eq!(ap_channel("SSID=test\nChannel=0\nChannel=1","test"),Err("ambiguous"));
}

#[test]
fn jp8_one_retry_per_peer() {
    let mut r=JoinRetry::default();
    assert!(r.once([1;6]));
    assert!(!r.once([1;6]));
    assert!(r.once([2;6]));
    assert!(!r.once([1;6]));
}

// One automatic retry per phone per daemon lifetime. Never persist peer identifiers.
#[derive(Default)]
pub(crate) struct JoinRetry(Vec<[u8; 6]>);
impl JoinRetry {
    pub(crate) fn once(&mut self, peer: [u8; 6]) -> bool {
        if self.0.len() >= 8 || self.0.contains(&peer) { return false; }
        self.0.push(peer);
        true
    }
}
