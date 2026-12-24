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
    fn uptime_ms() -> u64 {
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
    fn uptime_ms() -> u64 {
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
                dup2(original, 2);
            }
        }
    }

    /// Give the thread time to copy the last lines before the process ends.
    pub fn settle() {
        std::thread::sleep(std::time::Duration::from_millis(150));
    }
}

fn main() -> std::io::Result<()> {
    #[cfg(unix)]
    let stamped = std::env::var_os("CP_LOG_UPTIME").as_deref() != Some(std::ffi::OsStr::new("0"))
        && std::env::args().nth(1).is_none();
    #[cfg(unix)]
    if stamped {
        stamp::install();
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
