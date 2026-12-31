#[cfg(not(target_os = "nto"))]
use wireless_daemon::control::UnavailableAuth;
#[cfg(all(target_os = "nto", not(feature = "native-api-lab")))]
use wireless_daemon::mfi::{MfiChip, SharedCertCache, qnx::QnxBus};
#[cfg(not(unix))]
use wireless_daemon::receiver_control::LoopbackReceiverControl;
#[cfg(unix)]
use wireless_daemon::si_control::ConfiguredReceiverControl;
#[cfg(target_os = "nto")]
use wireless_daemon::{net_diag, wifi_ie};
#[cfg(not(target_os = "nto"))]
use wireless_daemon::serve_stream_with_tunnel_server;
use wireless_daemon::{
    control::Config, iap_tunnel::TUNNEL_ADDR, receiver_control::ReceiverWorker,
};
use std::net::TcpListener;
#[cfg(target_os = "nto")]
use std::sync::{
    Arc,
    atomic::{AtomicBool, Ordering},
};
use std::time::{Duration, Instant};

#[cfg(target_os = "nto")]
struct WifiIeGuard {
    bt_mac: [u8; 6],
    device_id: [u8; 6],
    active: Arc<AtomicBool>,
    bss_ready: Arc<AtomicBool>,
    monitor: Option<std::thread::JoinHandle<()>>,
}

#[cfg(target_os = "nto")]
impl WifiIeGuard {
    fn start(bt_mac: [u8; 6], device_id: [u8; 6]) -> std::io::Result<Self> {
        let (started, applied_internet) =
            match wifi_ie::install_on_qnx_with_bss_and_internet(bt_mac, device_id) {
                Ok(state) => state,
                Err(error) => {
                    let _ = wifi_ie::remove_on_qnx(bt_mac, device_id);
                    return Err(std::io::Error::other(error));
                }
            };
        let active = Arc::new(AtomicBool::new(true));
        let bss_ready = Arc::new(AtomicBool::new(started));
        let monitor_active = Arc::clone(&active);
        let monitor_bss = Arc::clone(&bss_ready);
        let monitor = match std::thread::Builder::new()
            .name("mhi2q-wifi-ie".into())
            .spawn(move || {
                struct FailOpenOnExit<'a>(&'a AtomicBool, bool);
                impl Drop for FailOpenOnExit<'_> {
                    fn drop(&mut self) {
                        if self.1 {
                            self.0.store(true, Ordering::Release);
                        }
                    }
                }
                let mut guard = FailOpenOnExit(&monitor_bss, true);
                match wifi_ie::monitor_on_qnx_with_bss_and_internet(
                    bt_mac,
                    device_id,
                    &monitor_active,
                    Some(&monitor_bss),
                    applied_internet,
                ) {
                    Ok(()) => {
                        // Clean shutdown requested via monitor_active=false.
                        guard.1 = false;
                    }
                    Err(error) => {
                        eprintln!("[wifi-ie] monitor stopped: {error}");
                        // Guard fails monitor_bss open on error or panic so reconnect never freezes.
                    }
                }
            }) {
            Ok(monitor) => monitor,
            Err(error) => {
                let _ = wifi_ie::remove_on_qnx(bt_mac, device_id);
                return Err(error);
            }
        };
        if net_diag::diag_enabled(std::env::var("CP_NET_DIAG").ok().as_deref()) {
            let diag_active = Arc::clone(&active);
            if let Err(error) = std::thread::Builder::new()
                .name("mhi2q-net-diag".into())
                .spawn(move || net_diag::monitor_on_qnx(&diag_active))
            {
                eprintln!("[wifi-net] net_diag thread skipped: {error}");
            }
        }
        Ok(Self {
            bt_mac,
            device_id,
            active,
            bss_ready,
            monitor: Some(monitor),
        })
    }
}

#[cfg(target_os = "nto")]
impl Drop for WifiIeGuard {
    fn drop(&mut self) {
        self.active.store(false, Ordering::Release);
        if let Some(monitor) = self.monitor.take() {
            if monitor.join().is_err() {
                eprintln!("[wifi-ie] monitor panicked");
            }
        }
        match wifi_ie::remove_on_qnx(self.bt_mac, self.device_id) {
            Ok(()) => {}
            Err(error) => eprintln!("[wifi-ie] cleanup error: {error}"),
        }
    }
}

/// r6: every stderr line gets the uptime ("[  123.456] "), the clock the hook
/// trace, the HMI probe and slog already use, so the logs can be lined up.
/// The lines pass through a pipe to a thread that writes to the original
/// stderr. If the pipe cannot be set up, stderr stays as it is.
#[cfg(unix)]
mod stamp {
    use std::io::{BufRead, BufReader, Write};
    use std::os::fd::FromRawFd;

    unsafe extern "C" {
        fn pipe(fds: *mut i32) -> i32;
        fn dup(fd: i32) -> i32;
        fn dup2(from: i32, to: i32) -> i32;
        fn close(fd: i32) -> i32;
    }

    #[cfg(target_os = "nto")]
    pub fn uptime_ms() -> u64 {
        // QNX 6.5 ARM: time_t is unsigned 32-bit, long is 32-bit; CLOCK_MONOTONIC is 2.
        #[repr(C)]
        struct Timespec {
            sec: u32,
            nsec: i32,
        }
        unsafe extern "C" {
            fn clock_gettime(clock: i32, out: *mut Timespec) -> i32;
        }
        let mut now = Timespec { sec: 0, nsec: 0 };
        // SAFETY: `now` is a valid, writable timespec of the target's layout.
        if unsafe { clock_gettime(2, &mut now) } != 0 {
            return 0;
        }
        u64::from(now.sec) * 1000 + (now.nsec.max(0) as u64) / 1_000_000
    }

    #[cfg(not(target_os = "nto"))]
    pub fn uptime_ms() -> u64 {
        static START: std::sync::OnceLock<std::time::Instant> = std::sync::OnceLock::new();
        START.get_or_init(std::time::Instant::now).elapsed().as_millis() as u64
    }

    pub fn prefix(ms: u64) -> String {
        format!("[{:5}.{:03}] ", ms / 1000, ms % 1000)
    }

    pub fn install() {
        let mut fds = [0i32; 2];
        // SAFETY: plain descriptor calls on descriptors this function owns;
        // each File takes sole ownership of one descriptor.
        unsafe {
            if pipe(fds.as_mut_ptr()) != 0 {
                return;
            }
            let original = dup(2);
            if original < 0 || dup2(fds[1], 2) < 0 {
                if original >= 0 {
                    dup2(original, 2);
                    close(original);
                }
                close(fds[0]);
                close(fds[1]);
                return;
            }
            close(fds[1]);
            // 0.8.3: a stop signal is logged straight to the real log.
            super::death::LOG_FD.store(original, std::sync::atomic::Ordering::Relaxed);
            let reader = std::fs::File::from_raw_fd(fds[0]);
            let mut out = std::fs::File::from_raw_fd(original);
            let spawned = std::thread::Builder::new().name("log-stamp".into()).spawn(move || {
                let mut reader = BufReader::new(reader);
                let mut line = Vec::with_capacity(512);
                loop {
                    line.clear();
                    match reader.read_until(b'\n', &mut line) {
                        Ok(0) | Err(_) => break,
                        Ok(_) => {
                            // Keep draining even if the log cannot be written.
                            let _ = out.write_all(prefix(uptime_ms()).as_bytes());
                            let _ = out.write_all(&line);
                            if line.last() != Some(&b'\n') {
                                let _ = out.write_all(b"\n");
                            }
                        }
                    }
                }
            });
            if spawned.is_err() {
                // Nobody reads the pipe: put the real stderr back.
                super::death::LOG_FD.store(2, std::sync::atomic::Ordering::Relaxed);
                dup2(original, 2);
            }
        }
    }

    /// Give the thread time to copy the last lines before the process ends.
    pub fn settle() {
        std::thread::sleep(std::time::Duration::from_millis(150));
    }
}

/// 0.8.3: the daemon never dies silently. A broken pipe or socket is an error
/// (SIGPIPE ignored), and a stop signal (HUP, INT, TERM) is logged with the
/// sender before the process ends with that signal, as before: on MU1101
/// 0.8.2 the daemon vanished after a wired release with no line and no core.
#[cfg(unix)]
mod death {
    use std::sync::atomic::AtomicI32;

    /// Where the handler writes: the real log behind the stamp pipe.
    pub static LOG_FD: AtomicI32 = AtomicI32::new(2);

    fn push(out: &mut [u8], at: &mut usize, bytes: &[u8]) {
        for &b in bytes {
            if *at < out.len() {
                out[*at] = b;
                *at += 1;
            }
        }
    }

    fn push_num(out: &mut [u8], at: &mut usize, value: u64, width: usize) {
        let mut digits = [b'0'; 20];
        let mut n = value;
        let mut len = 0;
        loop {
            digits[19 - len] = b'0' + (n % 10) as u8;
            len += 1;
            n /= 10;
            if n == 0 {
                break;
            }
        }
        for _ in len..width {
            push(out, at, b" ");
        }
        push(out, at, &digits[20 - len..]);
    }

    /// The log line, built without allocating (it runs in a signal handler).
    /// `code <= 0` is a signal another process sent (kill/sigqueue); then
    /// `pid` and `name` say who.
    #[cfg_attr(not(target_os = "nto"), allow(dead_code))]
    pub fn line(out: &mut [u8], uptime_ms: u64, signo: i32, code: i32, pid: i32, name: &[u8]) -> usize {
        let mut at = 0;
        push(out, &mut at, b"[");
        push_num(out, &mut at, uptime_ms / 1000, 5);
        push(out, &mut at, b".");
        let ms = uptime_ms % 1000;
        push_num(out, &mut at, ms / 100, 1);
        push_num(out, &mut at, ms / 10 % 10, 1);
        push_num(out, &mut at, ms % 10, 1);
        push(out, &mut at, b"] [wireless-daemon] stopped by signal ");
        push_num(out, &mut at, signo.max(0) as u64, 0);
        if code <= 0 && pid > 0 {
            push(out, &mut at, b" from pid ");
            push_num(out, &mut at, pid as u64, 0);
            push(out, &mut at, b" (");
            push(out, &mut at, if name.is_empty() { b"name unknown" } else { name });
            push(out, &mut at, b")");
        } else {
            push(out, &mut at, b" (not sent by a process, code ");
            if code < 0 {
                push(out, &mut at, b"-");
            }
            push_num(out, &mut at, code.unsigned_abs() as u64, 0);
            push(out, &mut at, b")");
        }
        if at == out.len() {
            at -= 1;
        }
        out[at] = b'\n';
        at + 1
    }

    /// "/proc/<pid>/exefile" as a C string.
    #[cfg_attr(not(target_os = "nto"), allow(dead_code))]
    pub fn exefile_path(out: &mut [u8; 40], pid: i32) -> usize {
        let mut at = 0;
        push(out, &mut at, b"/proc/");
        push_num(out, &mut at, pid.max(0) as u64, 0);
        push(out, &mut at, b"/exefile\0");
        at
    }

    #[cfg(target_os = "nto")]
    mod qnx {
        use std::sync::atomic::Ordering;

        // QNX 6.5 <signal.h>, <sys/siginfo.h> (ARM, 32-bit).
        const SIGHUP: i32 = 1;
        const SIGINT: i32 = 2;
        const SIGPIPE: i32 = 13;
        const SIGTERM: i32 = 15;
        const SA_SIGINFO: i32 = 0x0002;
        const SIG_DFL: usize = 0;
        const SIG_IGN: usize = 1;

        #[repr(C)]
        struct SigInfo {
            signo: i32,
            code: i32,
            errno: i32,
            pid: i32,
            pad: [i32; 6],
        }
        #[repr(C)]
        struct SigAction {
            handler: usize,
            flags: i32,
            mask: [u32; 2],
        }
        #[repr(C)]
        struct Timespec {
            sec: u32,
            nsec: i32,
        }
        unsafe extern "C" {
            fn sigaction(signo: i32, act: *const SigAction, old: *mut SigAction) -> i32;
            fn signal(signo: i32, handler: usize) -> usize;
            fn raise(signo: i32) -> i32;
            fn write(fd: i32, data: *const u8, len: usize) -> isize;
            fn open(path: *const u8, flags: i32, ...) -> i32;
            fn read(fd: i32, data: *mut u8, len: usize) -> isize;
            fn close(fd: i32) -> i32;
            fn nanosleep(wait: *const Timespec, left: *mut Timespec) -> i32;
        }

        extern "C" fn on_stop(signo: i32, info: *mut SigInfo, _context: *mut core::ffi::c_void) {
            // Only async-signal-safe calls from here on. First let the
            // log-stamp thread copy the lines already written.
            let wait = Timespec { sec: 0, nsec: 200_000_000 };
            // SAFETY: valid timespec; the remainder pointer may be null.
            unsafe { nanosleep(&wait, core::ptr::null_mut()) };
            let (code, pid) = if info.is_null() {
                (127, 0)
            } else {
                // SAFETY: the kernel passes a valid siginfo with SA_SIGINFO.
                unsafe { ((*info).code, (*info).pid) }
            };
            let mut name = [0u8; 96];
            let mut name_len = 0usize;
            if code <= 0 && pid > 0 {
                let mut path = [0u8; 40];
                super::exefile_path(&mut path, pid);
                // SAFETY: NUL-terminated path; buffer and length match.
                unsafe {
                    let fd = open(path.as_ptr(), 0);
                    if fd >= 0 {
                        let got = read(fd, name.as_mut_ptr(), name.len());
                        if got > 0 {
                            name_len = got as usize;
                        }
                        close(fd);
                    }
                }
                while name_len > 0 && matches!(name[name_len - 1], 0 | b'\n' | b'\r') {
                    name_len -= 1;
                }
            }
            let mut text = [0u8; 256];
            let len = super::line(&mut text, crate::stamp::uptime_ms(), signo, code, pid, &name[..name_len]);
            // SAFETY: plain write of an initialised buffer; then the default
            // action, delivered when this handler returns (the signal is
            // blocked while it runs), ends the process with the same signal.
            unsafe {
                let _ = write(super::LOG_FD.load(Ordering::Relaxed), text.as_ptr(), len);
                signal(signo, SIG_DFL);
                raise(signo);
            }
        }

        pub fn install() {
            let action = SigAction {
                handler: on_stop as extern "C" fn(i32, *mut SigInfo, *mut core::ffi::c_void) as usize,
                flags: SA_SIGINFO,
                mask: [0; 2],
            };
            // SAFETY: valid action of the target's layout; old action unused.
            unsafe {
                signal(SIGPIPE, SIG_IGN);
                for signo in [SIGHUP, SIGINT, SIGTERM] {
                    sigaction(signo, &action, core::ptr::null_mut());
                }
            }
        }
    }

    #[cfg(target_os = "nto")]
    pub use qnx::install;

    /// Host builds (tests) keep the default signal handling.
    #[cfg(not(target_os = "nto"))]
    pub fn install() {}
}

fn main() -> std::io::Result<()> {
    #[cfg(unix)]
    let stamped = std::env::var_os("CP_LOG_UPTIME").as_deref() != Some(std::ffi::OsStr::new("0"))
        && std::env::args().nth(1).is_none();
    #[cfg(unix)]
    if stamped {
        stamp::install();
        death::install();
        let hook = std::panic::take_hook();
        std::panic::set_hook(Box::new(move |info| {
            hook(info);
            stamp::settle();
        }));
    }
    let result = run();
    #[cfg(unix)]
    if stamped {
        if let Err(error) = &result {
            eprintln!("[wireless-daemon] exiting: {error}");
        }
        stamp::settle();
    }
    result
}

fn run() -> std::io::Result<()> {
    let argument = std::env::args().nth(1);
    #[cfg(target_os = "nto")]
    if argument.as_deref() == Some("--clear-ie") {
        let bt = std::env::var("CP_BT_MAC").map_err(std::io::Error::other)?;
        let device_id = std::env::var("CP_DEVICE_ID").map_err(std::io::Error::other)?;
        return wifi_ie::remove_on_qnx(
            wifi_ie::parse_mac(&bt).map_err(std::io::Error::other)?,
            wifi_ie::parse_mac(&device_id).map_err(std::io::Error::other)?,
        )
        .map_err(std::io::Error::other);
    }
    if argument.as_deref() == Some("--check-config") {
        let config = Config::from_env().map_err(std::io::Error::other)?;
        #[cfg(unix)]
        let _ = ConfiguredReceiverControl::from_env(config.airplay_port)?;
        #[cfg(target_os = "nto")]
        {
            #[cfg(not(feature = "native-api-lab"))]
            QnxBus::from_env().map_err(std::io::Error::other)?;
            wifi_ie::monitor_seconds_from_env().map_err(std::io::Error::other)?;
            wifi_ie::parse_mac(&config.device_id).map_err(std::io::Error::other)?;
            wifi_ie::WifiIeConfig::from_env().map_err(std::io::Error::other)?;
        }
        #[cfg(not(target_os = "nto"))]
        let _ = config;
        return Ok(());
    }
    if argument.is_some() {
        return Err(std::io::Error::new(
            std::io::ErrorKind::InvalidInput,
            "unknown daemon argument",
        ));
    }
    let config = Config::from_env().map_err(std::io::Error::other)?;
    #[cfg(target_os = "nto")]
    wifi_ie::monitor_seconds_from_env().map_err(std::io::Error::other)?;
    #[cfg(unix)]
    let receiver_control = ConfiguredReceiverControl::from_env(config.airplay_port)?;
    #[cfg(not(unix))]
    let receiver_control = LoopbackReceiverControl::new(config.airplay_port)?;
    #[cfg(all(target_os = "nto", not(feature = "native-api-lab")))]
    let (mfi_bus, mfi_cert_cache) = (
        QnxBus::from_env().map_err(std::io::Error::other)?,
        SharedCertCache::default(),
    );
    let receiver = ReceiverWorker::new(receiver_control);
    if std::env::var_os("CP_SETTINGS_DISABLED").as_deref() == Some(std::ffi::OsStr::new("1")) {
        eprintln!("[settings-client] PCM has no Audi Java settings server; using SI policy");
    } else {
        wireless_daemon::settings_client::start(receiver.policy_sender());
    }
    // Reserve the transport before advertising wireless CarPlay. If another
    // daemon owns the port, startup fails without leaving a fresh Wi-Fi IE.
    let listener = TcpListener::bind("127.0.0.1:57342")?;
    let _ = listener.set_nonblocking(true);
    eprintln!("[bridge] listening on 127.0.0.1:57342");
    let tunnel_listener = match TcpListener::bind(TUNNEL_ADDR) {
        Ok(l) => {
            let _ = l.set_nonblocking(true);
            eprintln!("[iap-tunnel] listening on {TUNNEL_ADDR}");
            Some(l)
        }
        Err(error) => {
            eprintln!("[iap-tunnel] bind {TUNNEL_ADDR} failed (continuing without Wi-Fi iAPChannel): {error}");
            None
        }
    };
    let daemon_start = Instant::now();
    let policy_path = std::path::PathBuf::from(
        std::env::var("CARPLAY_SI_POLICY_PATH")
            .unwrap_or_else(|_| "/mnt/persist/carplay/wireless_policy.conf".into()),
    );
    #[cfg(all(target_os = "nto", not(feature = "native-api-lab")))]
    let mut tunnel = wireless_daemon::iap_tunnel::TunnelServer::<MfiChip<QnxBus>>::default();
    #[cfg(all(target_os = "nto", feature = "native-api-lab"))]
    let mut tunnel = wireless_daemon::iap_tunnel::TunnelServer::<wireless_daemon::native_api_mfi::NativeApiMfi>::default();
    #[cfg(not(target_os = "nto"))]
    let mut tunnel = wireless_daemon::iap_tunnel::TunnelServer::<UnavailableAuth>::default();
    // Keep Wi-Fi IE + WMM/TX power tuning daemon-lifetime (once per process, never
    // torn down and re-applied mid-stream when btstack reconnects after iAP2 link dead).
    #[cfg(target_os = "nto")]
    let mut wifi_ie_guard: Option<WifiIeGuard> = None;
    loop {
        let mut stream = match listener.accept() {
            Ok((stream, _)) => {
                let _ = stream.set_nonblocking(false);
                stream
            }
            Err(error) if error.kind() == std::io::ErrorKind::WouldBlock => {
                // Keep Wi-Fi iAPChannel tunnel alive even while no BT graft is connected!
                let now_ms = daemon_start.elapsed().as_millis() as u64;
                #[cfg(all(target_os = "nto", not(feature = "native-api-lab")))]
                let mut auth_factory = || MfiChip::with_shared_cache(mfi_bus.clone(), mfi_cert_cache.clone());
                #[cfg(all(target_os = "nto", feature = "native-api-lab"))]
                let mut auth_factory = || wireless_daemon::native_api_mfi::NativeApiMfi;
                #[cfg(not(target_os = "nto"))]
                let mut auth_factory = || UnavailableAuth;
                tunnel.poll(tunnel_listener.as_ref(), now_ms, &config, &mut auth_factory, &receiver);
                while let Some((key, name)) = receiver.try_renamed_peer() {
                    wireless_daemon::save_peer_name(&policy_path, &key, &name);
                }
                while let Some(key) = receiver.try_forgotten_peer() {
                    eprintln!("[wireless] forgetting peer while idle: {key}");
                    wireless_daemon::remove_peer_name(&policy_path, &key);
                }
                while receiver.try_wake() {}
                while let Some((gen_id, frame)) = receiver.try_outgoing() {
                    let _ = tunnel.send_control(gen_id, frame, now_ms);
                }
                std::thread::sleep(Duration::from_millis(20));
                continue;
            }
            Err(error) => {
                eprintln!("[bridge] accept error: {error}");
                if error.kind() != std::io::ErrorKind::Interrupted {
                    std::thread::sleep(Duration::from_millis(50));
                }
                continue;
            }
        };
        let _ = stream.set_nodelay(true);
        if let Err(error) = stream
            .set_read_timeout(Some(Duration::from_millis(20)))
            .and_then(|()| stream.set_write_timeout(Some(Duration::from_secs(2))))
        {
            eprintln!("[bridge] stream timeout setup failed: {error}");
            continue;
        }
        #[cfg(target_os = "nto")]
        if wifi_ie_guard.is_none() {
            #[cfg(not(feature = "native-api-lab"))]
            if !(config.ip_address == "127.0.0.1"
                && std::env::var("MHI2Q_PHONE_QEMU_FACTORY_FIXTURE").as_deref() == Ok("1"))
            {
                wireless_daemon::verify_wireless_ap(&config)?;
            }
            let device_id =
                wifi_ie::parse_mac(&config.device_id).map_err(std::io::Error::other)?;
            wifi_ie_guard = Some(WifiIeGuard::start(config.bt_mac, device_id)?);
        }
        #[cfg(all(target_os = "nto", not(feature = "native-api-lab")))]
        let auth_factory = || MfiChip::with_shared_cache(mfi_bus.clone(), mfi_cert_cache.clone());
        #[cfg(all(target_os = "nto", feature = "native-api-lab"))]
        let auth_factory = || wireless_daemon::native_api_mfi::NativeApiMfi;
        #[cfg(target_os = "nto")]
        let result = wireless_daemon::serve_stream_with_tunnel_and_bss(
            &mut stream,
            || daemon_start.elapsed().as_millis() as u64,
            &config,
            auth_factory,
            &receiver,
            tunnel_listener.as_ref(),
            &mut tunnel,
            wifi_ie_guard.as_ref().map(|guard| guard.bss_ready.as_ref()),
        );
        #[cfg(not(target_os = "nto"))]
        let result = serve_stream_with_tunnel_server(
            &mut stream,
            || daemon_start.elapsed().as_millis() as u64,
            &config,
            || UnavailableAuth,
            &receiver,
            tunnel_listener.as_ref(),
            &mut tunnel,
        );
        let reset_err = receiver.reset().err();
        let peer_err = receiver.set_peer(None).err();
        if let Some(error) = reset_err {
            return Err(error);
        }
        if let Some(error) = peer_err {
            return Err(error);
        }
        if let Err(error) = result {
            eprintln!("[bridge] session ended: {error}");
        }
    }
}

#[cfg(all(test, unix))]
mod stamp_tests {
    #[test]
    fn uptime_prefix_is_fixed_width_seconds_and_millis() {
        assert_eq!(super::stamp::prefix(0), "[    0.000] ");
        assert_eq!(super::stamp::prefix(123_456), "[  123.456] ");
        assert_eq!(super::stamp::prefix(100_000_007), "[100000.007] ");
    }
}

#[cfg(all(test, unix))]
mod death_tests {
    use super::death::{exefile_path, line};

    #[test]
    fn stop_line_names_the_sender() {
        let mut out = [0u8; 256];
        let n = line(&mut out, 61_163, 15, 0, 4_513_917, b"/mnt/app/root/pcm4-wireless/wireless_runtime");
        assert_eq!(
            std::str::from_utf8(&out[..n]).unwrap(),
            "[   61.163] [wireless-daemon] stopped by signal 15 from pid 4513917 (/mnt/app/root/pcm4-wireless/wireless_runtime)\n"
        );
        let n = line(&mut out, 5, 1, 0, 77, b"");
        assert_eq!(
            std::str::from_utf8(&out[..n]).unwrap(),
            "[    0.005] [wireless-daemon] stopped by signal 1 from pid 77 (name unknown)\n"
        );
    }

    #[test]
    fn stop_line_without_a_sender() {
        let mut out = [0u8; 256];
        let n = line(&mut out, 100_000_007, 15, 127, 0, b"x");
        assert_eq!(
            std::str::from_utf8(&out[..n]).unwrap(),
            "[100000.007] [wireless-daemon] stopped by signal 15 (not sent by a process, code 127)\n"
        );
        let n = line(&mut out, 0, 2, -2, 0, b"");
        assert!(std::str::from_utf8(&out[..n]).unwrap().ends_with("(not sent by a process, code -2)\n"));
    }

    #[test]
    fn stop_line_fits_and_ends_with_newline() {
        let mut out = [0u8; 64];
        let n = line(&mut out, 1, 15, 0, 1, &[b'a'; 200]);
        assert_eq!(n, 64);
        assert_eq!(out[63], b'\n');
    }

    #[test]
    fn exefile_path_is_nul_terminated() {
        let mut out = [0u8; 40];
        let n = exefile_path(&mut out, 4_493_425);
        assert_eq!(&out[..n], b"/proc/4493425/exefile\0");
    }
}
