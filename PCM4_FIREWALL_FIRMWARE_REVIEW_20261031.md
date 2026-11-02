# MU1476 saved firmware firewall review

Inspected locally on2026-10-31. No firmware, release, source or SD payload was
modified. The saved50 and70 efs-system images contain the same CarPlay inbound
TCP destination-port allowance. Neither menu19's65502 nor menu20's6031 is in it.

## Evidence

Inputs:
`private/firmware/mu1476-aio/MMX2/efs-sys/{50,70}/default/efs-system.img`.
These identify themselves as QSSL_F3S flash images, not standard QNX6 disks.
The existing QNX6 extractor correctly rejected the format. For this review,
contiguous ASCII file payloads were recovered without mounting or executing
anything. Adjacent filename records identify pf.conf, pf.ppp0.conf,
pf.mlan0.conf and pf.ecm0.conf. This is byte-range recovery, not a complete F3S
directory or active-version reconstruction.

Private evidence directory:
`private/analysis/mu1476-firewall-review/`.
`manifest.json` records image SHA256, byte offsets, lengths and recovered text
SHA256; `port-checks.json` records allowance checks for all eight rule texts.
All recovered text was verified byte-for-byte against the original images.

| Text | Variant50 offset | Variant70 offset | Length |
| --- | --- | --- | --- |
| pf.ppp0.conf |0x484|0x700|10119|
| pf.mlan0.conf |0x35e8|0x39c0|11129|
| pf.ecm0.conf |0x10b50|0x11200|10487|
| pf.conf |0x16f24|0x17780|10144|

All eight contain:

```pf
pass in quick on carplay0 proto tcp from any to any port { 5000:5001, 5010, 6000:6001, 6030, 6100, 6200, 7000:7001, 7100 } allow-opts
pass in quick on carplay0 proto udp from any to any port { 67:68, 5001, 6000:6002, 6010:6011, 6020:6021, 7010:7011, 7070:7071, 5353 } allow-opts
pass in quick on carplay0 inet6 proto ipv6-icmp all keep state allow-opts
pass in quick on carplay0 proto tcp from any port 5001 to any allow-opts
block drop in quick on carplay0 all
pass out quick on carplay0 proto {udp,tcp} from any to any port 5001 keep state allow-opts
pass out quick on carplay0 all allow-opts
```

The source-port5001 exception matters: this is not a blanket statement that
every packet to6031/65502 must be dropped. It permits those with TCP source5001;
existing states or live rule changes may also alter behavior. For a fresh inbound
connection with a different source port on carplay0, both destination ports
miss the explicit allow list and encounter the quick drop rule. These TCP
rules have no inet/inet6 qualifier, so changing to IPv4 alone does not avoid
this destination-port policy.

## Startup

Variant50 recovered startup text at0xd7e2c contains:

```sh
move_etc_to_ramdisk()
{
    waitfor_quick /ramdisk $TIMEOUT
    cp -r /mnt/system/etc /ramdisk/etc
    ln -Ps /ramdisk/etc /etc
}
```

Its normal_startup function invokes start_network. start_network includes:

```sh
/armle/sbin/pfctl -ef /etc/pf.conf
echo "block quick all" | /armle/sbin/pfctl -a EXLAP -f -
ifconfig pflog0 up
```

The separate low-power network function comments out firewall activation;
that does not establish normal CarPlay operation has filtering disabled.
The recovered70 startup span also contains the active normal network command,
but its contiguous ASCII run ends earlier; it is not presented as a complete
reconstruction of that script.

## Consequence for testing

| Build/port | Listed inbound destination on carplay0? | Meaning |
| --- | --- | --- |
| menu19 TCP65502 |No|Strong explanation for listener-ready but no accepted phone connection, conditional on live rules/interface/source port.|
| menu20 TCP6031 |No|The current package does not resolve this firewall mismatch by copying the pinned Audi default.|
| TCP6000 /7001 |Yes|Candidates only; existing listeners, stock usage and actual interface must be checked before choosing one.|
| Local renderer TCP19820 |Not in CarPlay list|Local lo0 traffic has `set skip on lo0`; this policy does not block that loopback path.|

This materially strengthens the firewall hypothesis. It does not prove the
running unit uses the saved rules, that the phone attempted a SYN, or that
firewall reachability is the only remaining fault. It applies to traffic on
carplay0; a different wireless interface needs its own rule analysis.

Next use read-only live rule/status and socket/interface collection (checking
available target tools first), then choose an allowed unused auxiliary port.
Do not disable the firewall or overwrite system rules. A candidate should fail
clearly on a bind conflict rather than silently fall back to a blocked ephemeral
port. Verify the final advertised SETUP port and phone connection on-car.

The earlier inference that choosing6031 would solve the port problem was not
validated. This firmware evidence shows6031 is also outside the saved allowance.
