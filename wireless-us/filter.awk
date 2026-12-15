# Insert the Wireless CarPlay rules after the existing hotspot ingress fences.
$0 == "block drop in quick on uap0 from any to (uap0)" {
    anchors++
    print "pass in quick on uap0 inet proto tcp from (uap0:network) to (uap0) port { 5000:5001, 5010, 6000:6001, 6030:6032, 6100, 6200, 7000:7001, 7100 } keep state (if-bound) label \"PCM4 wireless TCP\""
    print "pass in quick on uap0 inet proto udp from (uap0:network) to (uap0) port { 5001, 5353, 6000:6002, 6010:6011, 6020:6021, 7010:7011, 7070:7071 } keep state (if-bound) label \"PCM4 wireless UDP\""
    print "pass in quick on uap0 inet proto udp from (uap0:network) to 224.0.0.251 port 5353 allow-opts label \"PCM4 wireless mDNS\""
}
/label "PCM4 wireless / { already = 1 }
{ print }
END { if (anchors != 1 || already) exit 1 }
