# PCM4 vehicle data to the iPhone: survey, protocol and plan

Status: design, 2026-12-16. Nothing here is built yet beyond A18 (range,
outside temperature, range warning and PASCD speed over standard iAP2).
Firmware basis: CN `MHI2_CN_POG11_K0816` / MU0815. Sources: the stock HMI
(`stock.jar` DSI interfaces), `efs-system` configuration, and
`/eso/bin/apps/libexlap_plugin.so`, `librdiserver_exlap_plugin.so`.

## 1. What the PCM can see

The HMI reaches the car through DSI services (`org.dsi.ifc.*`). The vehicle
ones, with the number of subscribable attributes:

| Service | Attrs | Highlights |
|---|---|---|
| `DSICarVehicleStates` | 15 | `DynamicVehicleInfoHighFrequent`, `DynamicVehicleInfoMidFrequent`, `SemiStaticVehicleData`, oil level, key data, VIN |
| `DSICarKombi` | 108 | trip computer: speeds, consumption, ranges, tank, oil/coolant temperature, outside temperature, max g-forces, total distance, service intervals, compass |
| `DSIGeneralVehicleStates` | 29 | reverse gear, standstill, parking brake, fuel warnings, day/night, start-stop, transmission mode |
| `DSICarDrivingCharacteristics` | 50 | suspension level/profile, spoiler, sound, roll and pitch angle (terrain display) |
| `DSICarEco` / `DSICarHybrid` | 47 / 27 | start-stop, range by road type, charge state and plug (hybrids) |
| `DSICarAirCondition`, `DSICarSeat`, `DSICarLight`, `DSICarComfort` | 142 / 68 / 48 / 73 | climate, seat heating/ventilation, lights, comfort settings (state and control) |
| `DSICarParkingSystem`, `DSICarDriverAssistance` | 91 / 81 | parking sensors, assistance systems |
| `DSICarStopWatch` | 7 | Sport Chrono stopwatch |

`DynamicVehicleInfoHighFrequent` fields:
- longitudinal and lateral acceleration;
- yaw rate;
- engine speed;
- current torque, output power and the power meter;
- absolute and relative boost pressure;
- brake pressure;
- accelerator position;
- steering wheel angle;
- vehicle speed and real speed;
- the four ESP wheel speeds;
- the four torque-distribution values and all-wheel-drive torque;
- over- and understeer;
- shift light.

`DynamicVehicleInfoMidFrequent` fields:
- current and recommended gear;
- clutch, kick-down and braking;
- ACC active and coasting;
- gearbox oil temperature;
- battery voltage;
- lights and indicators;
- ESP lamp;
- the four tyre pressures.

Each structure has a matching `...ViewOptions` record. It says which fields
this car actually supplies; that is only known on the car.

Not used, on purpose: VIN, key data, service-key data, and anything with
location. The iPhone has its own GPS.

## 2. Motion sensors (IMU)

- **Vehicle motion sensors: yes.** The ESC sensor cluster supplies longitudinal
  and lateral acceleration and yaw rate (`DynamicVehicleInfoHighFrequent`).
  It also supplies the wheel speeds and steering angle. The trip computer keeps the maximum g-forces (`BCMaxValues`).
- **The PCM's own gyro: likely, unconfirmed.** The Android Auto configuration
  declares `locationCharacterization: 147`, which is gyroscope fusion, wheel-speed
  fusion and dead reckoning. The navigation has a dead-reckoning library with a
  `GYRO` trace channel. I found no gyro device driver in the configuration, so
  check on the car: `ls /dev`, and the navigation sensor process.
- **Shared with the iPhone today: no.** A18 sends speed (PASCD) only. Apple's
  iAP2 location messages define two more NMEA sentences for exactly this:
  - `PAACD`: accelerometer, x/y/z in g, plus a gravity reference;
  - `PAGCD`: gyro, x/y/z in degrees per second.

  Both carry up to 50 timed samples per sentence. The stock wired driver
  accepts both types, and the vendored Accessory SDK has parsers for them
  (`AccessorySDK/Support/StringUtils.c`).

  Sending car acceleration and yaw rate this way improves CarPlay Maps in
  tunnels and car parks. No app is needed; it is plain CarPlay.

## 3. The existing VW Group interface: EXLAP

The PCM already runs the VW Group's phone data interface:
- **Server:** `rdiserver` with `librdiserver_exlap_plugin.so` and
  `libexlap_plugin.so`.
- **Data items:** 256, including the vehicle data above, tyre temperatures,
  navigation, media, radio, phone, sound, seat heating and ambient light.
  Many items can be written, not only read.
- **Transports:**
  - TCP 25010 plus UDP 28500 discovery on the hotspot (`uap0`), Wi‑Fi client
    (`mlan0`) and USB network (`ncm0`). The stock firewall closes them
    (`anchor EXLAP`, "block quick all").
  - Over wired iAP2 EAP, as `com.porsche.pcm.carplay.exlap`,
    `com.volkswagen.exlap` and `com.vwag.infotainment.carplay.exlap`.
  - Over Android Auto, for whitelisted VW apps.
- **Authentication:**
  - Data groups (vehicle data "VD", navigation, rear-seat entertainment, "HP")
    can each require login (`_check_if_grp_should_be_auth`).
  - The login is a SHA-256 digest over user, password, server nonce and client
    `cnonce`, inside an authentication realm.
  - Secrets come from an internal "ASI secret server" (`requestSecret`). They
    are probably provisioned for the OEM's own apps.
  - Whether the vehicle-data group is open on this car is unknown.

There is no cross-brand phone data standard on iOS. BMW, Mercedes and others
use their own protocols and their apps check the car. The industry standard
for naming vehicle signals is COVESA VSS, and the protocol below uses it.

## 4. Protocol: PCM4 Vehicle Data (PVD), as built in A19

Code: `wireless-us/vdata/pcm4_vdata.{c,h}` (protocol core, no I/O; host test
`test_pcm4_vdata.c`), `pcm4_vdata_main.c` (the `pcm4-vdata` server),
`pcm4_vdata_http.{c,h}` and `dashboard.html` (A21 web dashboard). Host tests:
`test_vdata_transports.py` runs the same PAIR/HELLO/AUTH/data flow on TCP, the
Unix socket and a fake cable, plus the web API; `test_dashboard_js.py` checks
the page's SHA-256/HMAC against Python.

### Transport

One protocol, three transports (A21). The server treats them the same, except
for pairing (see Authentication).

- **TCP on the CarPlay Wi-Fi.** Port 28510, admitted by PF only on `uap0` and
  only from the hotspot network. A wireless-CarPlay iPhone is already on that
  network, so a plain socket in the app reaches the car.
  - The app uses no External Accessory framework, so it needs no MFi
    entitlement and could even be in the App Store.
  - iOS asks the user once for Local Network permission
    (`NSLocalNetworkUsageDescription`). The car's address is the hotspot
    gateway.
- **iAP2 External Accessory session on the cable.**
  - Protocol `local.pcm4.vdata`, declared by an `[eap]` line in the A18 wired
    overlay.
  - Served through the stock driver: `libiap2client` `iap2_eap_open("/dev/ipod0", protocol, 0)`
    claims a session the phone opened, then `iap2_eap_recv`, `_send` and
    `_close` (devctl 0x2401 to 0x2404). Readiness comes from
    `iap2_eap_event_arm`.
  - This is how stock `dio_manager` serves the EXLAP protocols.
  - The app uses `ExternalAccessory` with
    `UISupportedExternalAccessoryProtocols = local.pcm4.vdata`. Personal and
    TestFlight-internal builds need no MFi programme. An App Store app
    declaring an EA protocol would.
- **A21: iAP2 External Accessory session on the wireless CarPlay link.**
  Opt-in with `/mnt/persist/pcm4-wireless/iap2-eap-wireless.enabled` (CarPlay
  settings page: "Car data app channel (wireless)").
  - The wireless daemon then declares `local.pcm4.vdata` in its
    identification (Wi-Fi tunnel only, `CP_EAP_SOCKET`). For each
    StartExternalAccessoryProtocolSession it connects to `pcm4-vdata`'s Unix
    socket `/ramdisk/var/run/pcm4-wireless/vdata.sock` (mode 600) and relays
    bytes both ways (at most 2 sessions; a missing server closes the session).
  - Pairing follows the Wi-Fi rules on this transport. Log tag `wifi-ea`.
  - If the phone rejects the identification while this is offered,
    `iap2-eap-wireless.rejected` is written and the next start leaves it out.
- **A21: web dashboard on the TCP port.** A connection whose first bytes are
  `GET ` gets HTTP/1.0 instead of PVD. See "Web dashboard" below.

### Framing

Each frame is `'P' 'V' | version u8 (1) | type u8 | length u16 LE | payload`,
with at most 4096 payload bytes. Integers are little-endian and values are
IEEE f32.

| Type | Direction | Payload |
|---|---|---|
| 0x01 HELLO | app → car | version u8 (1), app nonce[16], optional app name |
| 0x02 HELLO_ACK | car → app | version u8, car nonce[16], key id[8] (first 8 bytes of SHA-256(key); zeros if no key), signal count u16, catalog hash u32 (FNV-1a over paths and units), flags u8 (1 pairing open, 2 key exists, 4 cable) |
| 0x03 AUTH | app → car | HMAC-SHA256(key, "PVD1" ‖ app nonce ‖ car nonce)[32] |
| 0x04 AUTH_RESULT | car → app | 0 ok, 1 wrong (3 strikes close the session), 2 no key |
| 0x05 PAIR_REQUEST / 0x06 PAIR | app → car / car → app | — / key[32] ‖ key id[8]; refused with ERROR 3 while pairing is closed |
| 0x10 CATALOG_REQUEST / 0x11 CATALOG | app → car / car → app | count u16, hash u32, then per signal: id u16, type u8 (1 = f32), unit length u8 + unit, path length u8 + VSS path |
| 0x20 SUBSCRIBE | app → car | n × (id u16, rate u8 Hz, at most 10; 0 = on change). Replaces the previous set |
| 0x21 DATA | car → app | car ms u32, then entries: id u16 + f32, or id with bit 0x8000 = invalid (no value) |
| 0x30 PING / 0x31 PONG | app → car / car → app | echoed bytes |
| 0x7F ERROR | car → app | code u8 (1 frame, 2 not authenticated, 3 pairing closed, 4 unknown type, 5 version, 6 sequence), text |

Before authentication only HELLO, PING, AUTH and PAIR_REQUEST are answered.
A bad header or version closes the session. A session that has not
authenticated within 15 s is closed. If the HMI stops updating the snapshot
for 2 s, every signal is sent as invalid.

### Signal set, version 1 (read-only)

The catalog order is the HMI's `Pcm4acVehicleData.S_*` order (ids 0 to 50). The
add-on writes it at 10 Hz to `/tmp/pcm4-vdata.bin` as
`"PVD2" | ver 1 | count | flags u16 | seq u32 | ms u32 | valid u64 | count × f32`.
High-frequency signals (ids 0 to 24) turn invalid when they are more than
1 s old.

| Id | VSS path | Unit | Source |
|---|---|---|---|
| 0 | `Vehicle.Speed` | km/h | HighFrequent `vehicleSpeed` |
| 1, 2 | `Vehicle.Acceleration.Longitudinal`, `.Lateral` | raw | HighFrequent |
| 3 | `Vehicle.AngularVelocity.Yaw` | raw | HighFrequent `yawRate` |
| 4 to 6 | `Vehicle.Powertrain.CombustionEngine.Speed`, `.Torque`, `.Power` | rpm, Nm, kW | `engineSpeed`, `currentTorque`, `currentOutputPower` |
| 7 to 9 | `Vehicle.Private.PCM4.BoostPressureAbsolute`, `…Relative`, `.BrakePressure` | raw | HighFrequent |
| 10, 11 | `Vehicle.Chassis.Accelerator.PedalPosition`, `.SteeringWheel.Angle` | percent, raw | `acceleratorPosition`, `wheelAngle` |
| 12 to 15 | `Vehicle.Chassis.Axle.Row{1,2}.Wheel.{Left,Right}.Speed` | raw | ESP wheel speeds |
| 16 to 24 | `Vehicle.Private.PCM4.TorqueDistribution.*`, `.AllWheelDriveTorque`, `.Oversteer`, `.Understeer`, `.PowerMeter`, `.ShiftLight` | raw | HighFrequent |
| 25 to 27 | `Vehicle.Powertrain.Transmission.CurrentGear`, `Vehicle.Private.PCM4.RecommendedGear`, `…Transmission.Temperature` | raw | MidFrequent |
| 28 | `Vehicle.LowVoltageBattery.CurrentVoltage` | V | MidFrequent |
| 29 to 32 | `Vehicle.Chassis.Axle.Row{1,2}.Wheel.{Left,Right}.Tire.Pressure` | raw | MidFrequent |
| 33, 34 | `Vehicle.Powertrain.CombustionEngine.EOT`, `.ECT` | °C | Kombi |
| 35, 36 | `Vehicle.Powertrain.FuelSystem.Level`, `Vehicle.Powertrain.Range` | raw, km | Kombi |
| 37, 38 | `Vehicle.Exterior.AirTemperature`, `Vehicle.TraveledDistance` | °C, km | Kombi |
| 39 to 43 | `Vehicle.Private.PCM4.MaxLateralAccelerationLeft`, `…Right`, `MaxLongitudinalAcceleration`, `…Deceleration`, `MaxSpeed` | raw, km/h | `BCMaxValues` |
| 44 to 50 | reverse, parking brake, driver braking, clutch, ACC active, standstill, fuel warning | bool or raw | General / MidFrequent |

"raw" is the DSI value as delivered. A19's probe lines (update rates,
ViewOptions, the motion check) settle the units, and version 2 of the catalog
converts them. Control commands are left out.

### Authentication

1. **Car to phone: Apple's, on the cable only.** On wired EAP the PCM's MFi
   coprocessor proves to iOS that the accessory is genuine, and iOS only lets
   apps that declare `local.pcm4.vdata` open the session. On TCP there is no
   Apple layer. The WPA2 hotspot key admits the phone, and our key does the
   rest.
2. **App to car: ours, on both transports.**
   - At first start `pcm4-vdata` makes a random 32-byte key in
     `/mnt/persist/pcm4-wireless/vdata.key` (mode 600). `vdata.reset` makes a
     new key, so every app must pair again.
   - `PAIR` hands the key out:
     - on the cable, always (plugging in shows physical access);
     - on Wi-Fi, only until the first app has paired (`vdata.paired`), or
       within 10 minutes of `vdata-pair.open` being touched. A phone on the
       hotspot already knows the WPA2 key.
   - The app keeps the key in its Keychain and answers each session's
     challenge (`HELLO`/`AUTH`). Three wrong answers close the session.
3. The key is never logged or collected as evidence. The data is read-only,
   with no location or VIN, which keeps the impact of a leaked key small.

### Web dashboard (A21)

`http://<hotspot gateway>:28510/` returns one static page embedded in the
binary. It needs no app. The page gets live values twice a second through a
JSON API that uses the same key and HMAC as PVD:

| Request | Answer |
|---|---|
| `GET /api/hello` | `nonce` (16 bytes hex, valid 30 s, single use), `pairing_open`, `key_id`, catalog count and hash |
| `GET /api/pair?c=NONCE` | `{"key"}`, only while Wi-Fi pairing is open (403 otherwise) |
| `GET /api/auth?c=NONCE&a=APP&m=HMAC` | HMAC = HMAC-SHA256(key, "PVD1" ‖ APP ‖ NONCE). Answers `{"token"}` (at most 4 tokens, each dropped after 60 s unused). 5 failures lock it for 60 s (429) |
| `GET /api/catalog?t=TOKEN`, `GET /api/data?t=TOKEN` | signal paths and units; `{"seq","stale","v":[[id,value],...]}` |

- Only the page itself and `/api/hello` are served without a token, so no
  vehicle data leaves the car unauthenticated.
- The browser keeps the key in `localStorage` and computes SHA-256/HMAC in
  plain JavaScript (`crypto.subtle` needs HTTPS).
- Responses carry `Cache-Control: no-store` and a strict CSP
  (`connect-src 'self'`). The key, nonces and tokens are never logged.

### Vehicle motion to CarPlay (A21)

- **On by default** on the wireless link. The daemon offers VehicleGyroData
  and VehicleAccelerometerData (ids 21 and 22); `CP_LOCATION_MOTION=0` turns
  that off.
- Off with `iap2-motion.disabled` (settings page: "Vehicle motion to
  CarPlay"), `vehicle-wireless.disabled` or `iap2-motion.rejected`. The wired
  overlay stays opt-in (`iap2-motion.enabled`).
- Data path:
  1. The HMI (`Pcm4acVehicleData`) integrates DSI's longitudinal and lateral
     acceleration and yaw rate (about 7-8 samples/s) into 200 ms window means
     (box integral).
  2. About once a second it writes them to `/tmp/pcm4-motion.bin` (PVM1: see
     `hook/vehicle/vehicle_hook.h`) in m/s² and deg/s.
  3. The hook sends at most one `$PAGCD` and one `$PAACD` per second, and only
     while the phone asked (0xFFFA params 5/6).
- **Self-calibration.** DSI does not name the units. While driving, the HMI
  fits `a_long` against dv/dt (k_long ≈ ±1 means m/s², ≈ ±0.102 means g) and
  `a_lat` against v·yaw, once with yaw in deg/s and once in rad/s; the
  matching hypothesis gives the yaw unit. Requirements:
  - at least 30 samples each;
  - k within 0.7 to 1.4 after scaling;
  - exactly one yaw hypothesis matching.

  Until then no motion values are written. The factors are kept in
  `/mnt/persist/pcm4-wireless/motion-calibration` (numbers only; the root
  keeper in `pcm4ac-iap2-align.sh` copies the HMI's
  `/tmp/pcm4-motion-calibration`). Evidence: `vehicle-data.txt`.

### Settings switches (A21)

The CarPlay page (CAR → CarPlay) shows "Vehicle data to iPhone", "Car data app
channel (wireless)" and "Vehicle motion to CarPlay".

- The HMI writes `/tmp/pcm4-flags-request` (`vehicle=0|1`, `eap=0|1`,
  `motion=0|1`).
- The keeper sets `vehicle-wireless.disabled`, `iap2-eap-wireless.enabled` and
  `iap2-motion.disabled`, then publishes `/tmp/pcm4-flags-state`.
- Changes apply at the next phone connection.

### What VSS does and does not do

COVESA VSS only names signals. It does not decide whether an app needs MFi:
- The transport decides. On TCP over the car's Wi-Fi there is no MFi on the
  app side.
- On the External Accessory transport, the car's MFi chip (already present)
  covers the car. The app needs the MFi programme only for App Store release.

The W3C/COVESA VISS protocol (JSON over WebSocket) would be the standard way
to put VSS on TCP. PVD keeps a binary framing so that the same byte stream also
fits the EA session.

## 5. Software plan and A19 status

| Step | Work | A19 |
|---|---|---|
| 1. Probe | `Pcm4acVehicleData` reads all section-1 attributes and logs ViewOptions, update rates and a motion check once a minute. `pcm4-exlap-probe`, 180 s after boot and read-only, fetches the EXLAP URL list, the auth challenge realm and 10 s of a few vehicle URLs from `127.0.0.1:25010`. It never reads identity or position URLs, and redacts VIN-like text and nonces. Evidence: `/dev` and process names (names only). | built, host-tested |
| 2. Apple-standard motion data | `$PAGCD`/`$PAACD` from yaw rate and acceleration (`pvd_format_*`). Wired: the helper uses `iap2_gps_data_send` and the overlay adds `PAGCD,PAACD` only with `iap2-motion.enabled`. A21 wireless: on by default, calibrated HMI window means, at most 1 Hz each (see "Vehicle motion to CarPlay"). A rejection writes `iap2-motion.rejected` / `iap2-a19.rejected`. | A21: wireless on by default, wired opt-in |
| 3. Data source v2 | `/tmp/pcm4-vdata.bin` (PVD2, 10 Hz). PVD1 is unchanged. | built |
| 4. Wireless channel | TCP 28510 (no MFi on the app side); A21 adds the opt-in EA session over the wireless CarPlay link and the web dashboard. | built; A21 EA and dashboard host-tested |
| 5. Wired EAP | `[eap] protocol=local.pcm4.vdata,match::0` in the overlay, served by `pcm4-vdata` through `iap2_eap_*`. | built; the EAP calls are reverse-engineered, not yet seen on a car |
| 6. iOS app | Swift: `Network.framework` TCP to the hotspot gateway on Wi-Fi, `ExternalAccessory` on the cable; Keychain key; gauges and logging. TestFlight internal. | to do |

Decision point after the A19 evidence: if the EXLAP vehicle-data group
answers without a secret, the app could also speak EXLAP. Either way, PVD
stays as the documented, authenticated path.
