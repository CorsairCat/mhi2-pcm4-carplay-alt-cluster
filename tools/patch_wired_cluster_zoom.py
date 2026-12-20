#!/usr/bin/env python3
"""A21 r3 cluster map zoom for a region's wired v0.4.2 hook tree.

    patch_wired_cluster_zoom.py native/pcm4_airplay_hook.c WIRED_HOOK.c LABEL OUT.c

Copies the zoom block (dispatch_zoom, zoom_read, zoom_firmware[],
zoom_configure) from the unified hook into the region's wired
pcm4_airplay_hook.c, includes pcm4_zoom.h and <sys/stat.h>, zeroes the
command ops and calls zoom_configure(&commands, PCM4_CFG_AIRPLAY_HASH, LABEL)
before pcm4_command_start. Nothing else changes. Copy native/pcm4_zoom.h,
pcm4_command.c and pcm4_command.h next to OUT.c (the wired trees' command
worker is HEAD's, so these only add the zoom worker). Used for the US
(pcm4-stage6-project, 3375cb6a -> 78b7174f) and CN (cn-k0816-native, 8634c088
-> a8b05d77) wired libraries; see docs/REGION_PORTING.md.
"""
import sys, re
uni = open(sys.argv[1]).read()
src = open(sys.argv[2]).read()
label = sys.argv[3]
start = uni.index("/* Cluster map zoom: one changeMapZoomLevel")
end = uni.index("static void request_projection(void *session)")
block = uni[start:end]
assert src.count('#include "pcm4_command.h"\n') == 1
src = src.replace('#include "pcm4_command.h"\n', '#include "pcm4_command.h"\n#include "pcm4_zoom.h"\n')
assert "#include <sys/stat.h>" not in src
src = src.replace("#include <sys/socket.h>\n", "#include <sys/socket.h>\n#include <sys/stat.h>\n")
anchor = "static void request_projection(void *session)"
assert src.count(anchor) == 1
src = src.replace(anchor, block + anchor)
old = "    {struct pcm4_command_ops commands;\n     commands.retain=command_retain;"
assert src.count(old) == 1
src = src.replace(old, "    {struct pcm4_command_ops commands;\n     memset(&commands,0,sizeof(commands));\n     commands.retain=command_retain;")
old = "     if(pcm4_command_start(&commands,1500))"
assert src.count(old) == 1
src = src.replace(old, f'     zoom_configure(&commands,PCM4_CFG_AIRPLAY_HASH,"{label}");\n' + old)
open(sys.argv[4], "w").write(src)
