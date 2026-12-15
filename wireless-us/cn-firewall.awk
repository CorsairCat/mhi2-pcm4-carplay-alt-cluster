# Attach only between the stock hotspot safeguards and the local-host block.
BEGIN {
    hook = "anchor \"PCM4WirelessCarPlay\" in on uap0 inet from (uap0:network) to any"
}
/^block drop in quick on uap0 from <blacklist> to any$/ { blacklist++ }
/^block drop in quick on uap0 inet from ! \(uap0:network\) to any$/ { subnet++ }
/^block drop in quick on uap0 from any to \(uap0\)$/ {
    fences++
    await_fence = 0
    if (mode == "attach") print hook
    if (blacklist != 1 || subnet != 1) bad = 1
}
index($0, "PCM4WirelessCarPlay") {
    if (mode != "strip" || $0 != hook || fences || blacklist != 1 || subnet != 1) bad = 1
    hooks++
    await_fence = 1
    next
}
{ if (await_fence) bad = 1; print }
END { if (bad || fences != 1 || hooks != (mode == "strip" ? 1 : 0)) exit 1 }
