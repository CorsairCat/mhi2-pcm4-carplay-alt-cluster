"""Firmware-agnostic on-device SI Stage-2 patcher (CPython + M.I.B. MicroPython).

Starts from the target unit's own stock smartphone_integrator, applies the
signature-based USB re-arm fix if needed, resolves all 5 hook sites and all 28
native symbols/globals via .dynsym, .rel.plt, .rel.dyn, and unique masked ARM
signatures, then builds the R+X 'SIHX' ABI-3 cave (CRC32-verified header + 5
trampolines) in place.

0.7.16: on the Porsche PCM4 images a sixth hook sits at the entry of the iAP1
launch trigger (CMediaConnectorHandler, "triggerIAP1"): adapter slot +32,
consumed result 0 = the stock "flags already exist" return. Its trampoline
also reads the adapter table size, so an adapter without that slot runs the
stock function.

Exit codes:
  0 - ready / patched
  4 - foreign/unsupported smartphone_integrator (fail-closed; skip wireless)
  1 - invalid arguments or I/O error
"""
import gc
import os
import sys

try:
    import struct
except ImportError:
    import ustruct as struct

try:
    import binascii
except ImportError:
    import ubinascii as binascii
try:
    import json
except ImportError:
    import ujson as json

try:
    import hashlib
except ImportError:
    import uhashlib as hashlib

SI_MAGIC = 0x58484953  # 'SIHX'
SI_ABI = 3
PAGE = 0x1000
PT_ARM_EXIDX = 0x70000001

REARM_PRE = binascii.unhexlify('3015d6e553ce86e23125d6e5d80084e2')
REARM_OLD = binascii.unhexlify('0030a0e3')
REARM_NEW = binascii.unhexlify('2e3309e0')
REARM_POST = binascii.unhexlify('08c08ce204e08de508b08de500c08de5')

# US MU1476 builds the same role request with flags in r10 instead of lr.
PCM4_MU1476_SI_SHA256 = '0d3377ccef509d96f206be1d22c4193f71b1a41af6b1cc0143cca8d67f625915'
PCM4_MU1476_REARM_PRE = binascii.unhexlify('030053e3b4329f15033095170030d31503a08a11b314d6e54bce86e2b424d6e5b80084e2')
PCM4_MU1476_REARM_POST = binascii.unhexlify('08c08ce2000c8de900c08de59fcbfeebf004c4e1f4d08de2')
PCM4_MU1476_REARM_NEW = binascii.unhexlify('2a3309e0')

# 0.7.16: entry of the iAP1 launch trigger, up to its first call (flagsExist).
# The same 44 bytes on all seven PCM4 images; r0 handler, r1 log, r2 device id.
PCM4_TRIGGER_IAP1_CODE = 'f04f2de91cd04de20190a0e10280a0e14070dde503a0a0e14450dde50060a0e10710a0e1ec419fe50520a0e1'
# Its three callers (device attach twice, deactivateDevice), MU1476 addresses.
PCM4_TRIGGER_IAP1_CALLERS = (0x17f1b0, 0x17f220, 0x180784)

# Exact Porsche signatures for the guarded lifecycle and connection profile.
PCM4_MU1476_SI_SIGNATURES = {
    'prepare': (0x181680, 'f04f2de9286090e50050a0e1c4d04de20170a0e10600a0e1881496e511a5ffeb383095e57c449fe5'),
    'cleanup': (0x1811e0, 'f04f2de9286090e50040a0e1f4d04de20190a0e10600a0e1881496e502a0a0e138a6ffeb383094e5'),
    'handler_event': (0x125edc, '70402de90040a0e10150a0e17e0500eb082094e5040bd4ed00c095e50010a0e3040bc0ed1cc080e5082080e57040bde8'),
    'connect': (0x1679cc, 'f0412de90070a0e108d04de20160a0e1420f80e20210a0e10280a0e1b10b00eba0509fe505508fe0000050e3'),
    'carplay_device': (0x16aa58, '000051e304402de50100a0131000001ad0c190e500005ce30c0000dad84190e5003094e5003093e5030052e1'),
    'listener_dispatch': (0x167b7c, 'dc0040e2ffffffea002092e58fffffea'),
    'get_state': (0x165da0, '203101e3033090e7080053e3113d83920000a0830a308392030190971eff2fe1'),
    'publish': (0x1851e8, 'f04f2de961df4de20c889fe5d8308de230308de50150a0e100389fe508808fe0fcc79fe50240a0e148008de5031098e7'),
    'record_ctor': (0x16ae90, '70402de9170bdfed0040a0e1020bc0ed0050a0e3200080e2b051c4e10560a0e1b251c4e11450c4e51550c4e51650c4e5185084e51c5084e5bcadfeeb480084e2baadfeeb700084e2b8adfeeb0030e0e39c5084e50400a0e1a050c4e5983084e57080bde8'),
    'upsert_commit': (0x1707a8, 'f0472de90180a0e1d01190e5c8d04de29ca29fe50040a0e1000051e30290a0e10aa08fe00d0000da'),
    'remove_phone': (0x16b0d0, 'd02190e5f0412de9000052e30060a0e1f081bdd8d80190e5003090e5003093e5030051e10040a0030040a013'),
    'upsert': (0x170e5c, 'f04f2de95fdf4de21c689fe5053d8de22c308de50170a0e110389fe506608fe00050a0e108c89fe544208de5'),
    'chk_app_ok': (0x16a834, 'b43390e5010053e30100000a0000a0e31eff2fe1030051e301f18f90faffffea110000ea0b0000ea050000eaffffffea'),
    'chk_dev_app': (0x16a328, 'd0c190e504402de500005ce30d00000a014082e20030a0e3000053e30c0000ba0c0053e10a0000aad82190e5'),
    'trigger_iap1': (0x17ecf8, PCM4_TRIGGER_IAP1_CODE),
}

# ER MU1394 (5.51.6 SR1) shares the MU1476 code layout from 0x165000 on:
# every Porsche signature, call site and the re-arm site sit at the MU1476
# addresses. handler_event moved (0x125edc -> 0x1267e8); record_ctor and the
# re-arm tail differ only in BL displacements. Derived by unique masked match.
PCM4_MU1394_SI_SHA256 = 'c2dc3966a408729ca06599c1030fd4e6f6468232b5dd0ae7808b048075c1da53'
# CN POG24 P1102 (MU1102, HW055). Exact MU1302 (+0x10) layout except
# handler_event (0x130050) and REARM_POST BL displacement at 0x18136c.
PCM4_CN_POG24_MU1102_SI_SHA256 = 'cbd88a4ca21723484a8a1ea7903437eb5018738741e5de30eefd3de10a30e667'
PCM4_CN_POG24_MU1102_REARM_POST = binascii.unhexlify('08c08ce2000c8de900c08de514bcfeebf004c4e1f4d08de2')
PCM4_MU1394_REARM_POST = binascii.unhexlify('08c08ce2000c8de900c08de565b9feebf004c4e1f4d08de2')
PCM4_MU1394_SI_SIGNATURES = dict(PCM4_MU1476_SI_SIGNATURES)
PCM4_MU1394_SI_SIGNATURES['handler_event'] = (0x1267e8, PCM4_MU1476_SI_SIGNATURES['handler_event'][1])
PCM4_MU1394_SI_SIGNATURES['record_ctor'] = (0x16ae90, '70402de9170bdfed0040a0e1020bc0ed0050a0e3200080e2b051c4e10560a0e1b251c4e11450c4e51550c4e51650c4e5185084e51c5084e5bfadfeeb480084e2bdadfeeb700084e2bbadfeeb0030e0e39c5084e50400a0e1a050c4e5983084e57080bde8')

PCM4_MU0815_SI_SHA256 = '33ec5439cd276fc6bc198d87b7a8f69164089be0d468ccab8f399b12fc597e31'
PCM4_MU0815_REARM_PRE = binascii.unhexlify('030053e3c0329f15033095170030d31503a08a11b314d6e54bce86e2b424d6e5b80084e2')
PCM4_MU0815_REARM_POST = binascii.unhexlify('08c08ce2000c8de900c08de5daa0feebf004c4e1f4d08de2')

PCM4_MU0815_SI_SIGNATURES = {
    'prepare': (0x180778, 'f04f2de9286090e50050a0e1c4d04de20170a0e10600a0e1881496e5bfa4ffeb383095e57c449fe5'),
    'cleanup': (0x1802d0, 'f04f2de9286090e50040a0e1f4d04de20190a0e10600a0e1881496e502a0a0e1e8a5ffeb383094e5'),
    'handler_event': (0x1302f4, '70402de90040a0e10150a0e1d50500eb082094e5040bd4ed00c095e50010a0e3040bc0ed1cc080e5082080e57040bde8'),
    'connect': (0x1669e8, 'f0412de90070a0e108d04de20160a0e1420f80e20210a0e10280a0e1960b00eba0509fe505508fe0000050e3'),
    'carplay_device': (0x169a08, '000051e304402de50100a0131000001ad0c190e500005ce30c0000dad84190e5003094e5003093e5030052e1'),
    'listener_dispatch': (0x166b98, 'dc0040e2ffffffea002092e58fffffea'),
    'get_state': (0x164e60, '203101e3033090e7080053e3113d83920000a0830a308392030190971eff2fe1'),
    'publish': (0x1842e0, 'f04f2de961df4de20c889fe5d8308de230308de50150a0e100389fe508808fe0fcc79fe50240a0e148008de5031098e7'),
    'record_ctor': (0x169e40, '70402de9170bdfed0040a0e1020bc0ed0050a0e3200080e2b051c4e10560a0e1b251c4e11450c4e51550c4e51650c4e5185084e51c5084e5b1acfeeb480084e2afacfeeb700084e2adacfeeb0030e0e39c5084e50400a0e1a050c4e5983084e57080bde8'),
    'upsert_commit': (0x16f810, 'f0472de90180a0e1d01190e5c8d04de29ca29fe50040a0e1000051e30290a0e10aa08fe00d0000da'),
    'remove_phone': (0x16a140, 'd02190e5f0412de9000052e30060a0e1f081bdd8d80190e5003090e5003093e5030051e10040a0030040a013'),
    'upsert': (0x16fec4, 'f04f2de95fdf4de21c689fe5053d8de22c308de50170a0e110389fe506608fe00050a0e108c89fe544208de5'),
    'chk_app_ok': (0x1697e4, 'b43390e5010053e30100000a0000a0e31eff2fe1030051e301f18f90faffffea110000ea0b0000ea050000eaffffffea'),
    'chk_dev_app': (0x1692d8, 'd0c190e504402de500005ce30d00000a014082e20030a0e3000053e30c0000ba0c0053e10a0000aad82190e5'),
    'enum_conv': (0x170e70, '1c309fe5060050e30000a08303308fe01eff2f810c209fe5023083e0000193e7'),
    'trigger_iap1': (0x17dd7c, PCM4_TRIGGER_IAP1_CODE),
}

PCM4_MU0815_SI_SITES = {
    0x181800: 0x1808f8,
    0x181274: 0x180368,
    0x1817bc: 0x1808b4,
    0x181388: 0x18047c,
    0x167a48: 0x166a64,
    0x167b10: 0x166b2c,
    0x170958: 0x16f9c0,
    0x170968: 0x16f9d0,
    0x17d9c8: 0x17cac0,
    0x17d68c: 0x17c784,
    0x1710b8: 0x170120,
    0x189f24: 0x188140,
    0x189f3c: 0x188158,
    0x1808e0: 0x17f960,
    0x17f1b0: 0x17e234,
    0x17f220: 0x17e2a4,
    0x180784: 0x17f800,
}

# MU0816 (seen on train P0816, JP-market car; rel/CLU8_ASIA, 5.49.12 SR3) smartphone_integrator
# 15e1fc29: the CN MU0815 code relinked. Every MU0815 signature and call site
# sits at its CN address + 8, except handler_event (0x1302f4 -> 0x132cfc,
# its first BL reaches the same ev_ctor at another address); record_ctor and
# the re-arm tail differ only in BL displacements. Same object layout as CN:
# job slot +0x14, kick at 0x17f968 with the CN byte test at +88.
PCM4_MU0816_SI_SHA256 = '15e1fc29d85f32710a2bbc8d257437a3d0de2fbc13f827c5f2f72d4414f4986e'
PCM4_MU0816_REARM_POST = binascii.unhexlify('08c08ce2000c8de900c08de521cefeebf004c4e1f4d08de2')
PCM4_MU0816_SI_SIGNATURES = {name: (va + 8, code) for name, (va, code) in PCM4_MU0815_SI_SIGNATURES.items()}
PCM4_MU0816_SI_SIGNATURES['handler_event'] = (0x132cfc, '70402de90040a0e10150a0e151f8ffeb082094e5040bd4ed00c095e50010a0e3040bc0ed1cc080e5082080e57040bde8')
PCM4_MU0816_SI_SIGNATURES['record_ctor'] = (0x169e48, '70402de9170bdfed0040a0e1020bc0ed0050a0e3200080e2b051c4e10560a0e1b251c4e11450c4e51550c4e51650c4e5185084e51c5084e5afacfeeb480084e2adacfeeb700084e2abacfeeb0030e0e39c5084e50400a0e1a050c4e5983084e57080bde8')
PCM4_MU0816_SI_SITES = {us: cn + 8 for us, cn in PCM4_MU0815_SI_SITES.items()}

# MU1101 (seen on train P1101, CN-market car; dev/main, 5.51.6 SR1) smartphone_integrator b33dd55b:
# the ER MU1394 code relinked. Every MU1394 signature and call site sits at
# its MU1476 address + 8, except handler_event (0x1267e8 -> 0x126cf8, same
# bytes); record_ctor and the re-arm tail differ only in BL displacements.
# Same object layout as ER/US: job slot +0x1c, kick at 0x1808e8 with the US
# word test at +88.
PCM4_MU1101_SI_SHA256 = 'b33dd55be332652ced99cfb8fec742ed79cff4462b6e59698184448477bc903b'
PCM4_MU1101_REARM_POST = binascii.unhexlify('08c08ce2000c8de900c08de5b5b1feebf004c4e1f4d08de2')
PCM4_MU1101_SI_SIGNATURES = {name: (va + 8, code) for name, (va, code) in PCM4_MU1394_SI_SIGNATURES.items()}
PCM4_MU1101_SI_SIGNATURES['handler_event'] = (0x126cf8, PCM4_MU1394_SI_SIGNATURES['handler_event'][1])
PCM4_MU1101_SI_SIGNATURES['record_ctor'] = (0x16ae98, '70402de9170bdfed0040a0e1020bc0ed0050a0e3200080e2b051c4e10560a0e1b251c4e11450c4e51550c4e51650c4e5185084e51c5084e5bdadfeeb480084e2bbadfeeb700084e2b9adfeeb0030e0e39c5084e50400a0e1a050c4e5983084e57080bde8')
PCM4_MU1101_SI_SITES = {us: us + 8 for us in PCM4_MU0815_SI_SITES}

# MU1022 (seen on a CN-market car; dev/main, 5.51.6 SR1) smartphone_integrator 06a118d9:
# the MU1101 file with one function rebuilt in place (0x365bc), branch
# displacements and build strings; same size, and every MU1101 signature, call
# site, cave and controller address resolves identically. Patched in MU1101
# mode; the image is MU1101's patched image with the MU1022 stock bytes.
PCM4_MU1022_SI_SHA256 = '06a118d9e128ae159c4fe4f5613d50b1c888aa06f39c4cd3524710a4e723edda'

# 2026-12-29: b33dd55b and 06a118d9 are not factory files. Both carry a common
# third-party FEC unlock: one word in CFecManager::notifyKey at 0x480fc,
# 0270a0e1 (mov r7, r2) -> 0120a0e3 (mov r2, #1), so every feature code reads
# as granted. The same word on the stock MU0818 and MU1502 files gives exactly
# the patched files seen on those cars. These are the files with the word
# restored: the factory files (MU1022 matches a stock car's reported "76..."
# prefix; MU1101 not yet seen on a car). Same MU1101 mode; no patch site is near
# 0x480fc, so the image differs from the old one only in that word.
PCM4_MU1101_STOCK_SI_SHA256 = '448b63764e21ff6c4ba4335f70bda4929121f8f824f6796843e7691f38ef8930'
PCM4_MU1022_STOCK_SI_SHA256 = '76242328d700710a8c63cbf1d53e383358878319839f6ede39afb6dfb3667440'

# MU1302 (seen on train P1302, CN-market car; 5.51.6 SR1) smartphone_integrator
# b829f359 (the car's file d0e0e923 with the third-party FEC word at 0x48104
# restored; predicted, not yet seen on a car): the MU1101 code relinked. Every
# MU1101 signature, call site and the re-arm site sit at the MU1101 address + 8
# (MU1476 + 16), except handler_event (0x126cf8 -> 0x1292f8, same bytes);
# record_ctor and the re-arm tail differ only in BL displacements. Same object
# layout as MU1101: job slot +0x1c, kick at 0x1808f0 with the US word test.
PCM4_MU1302_STOCK_SI_SHA256 = 'b829f3595fcfca30f147c43482306c46c5b1a03e2acce30f0fa80b3157939fa7'
PCM4_MU1302_REARM_POST = binascii.unhexlify('08c08ce2000c8de900c08de55ec8feebf004c4e1f4d08de2')
PCM4_MU1302_SI_SIGNATURES = {name: (va + 8, code) for name, (va, code) in PCM4_MU1101_SI_SIGNATURES.items()}
PCM4_MU1302_SI_SIGNATURES['handler_event'] = (0x1292f8, PCM4_MU1394_SI_SIGNATURES['handler_event'][1])
PCM4_MU1302_SI_SIGNATURES['record_ctor'] = (0x16aea0, '70402de9170bdfed0040a0e1020bc0ed0050a0e3200080e2b051c4e10560a0e1b251c4e11450c4e51550c4e51650c4e5185084e51c5084e5bbadfeeb480084e2b9adfeeb700084e2b7adfeeb0030e0e39c5084e50400a0e1a050c4e5983084e57080bde8')
PCM4_MU1302_SI_SITES = {us: us + 16 for us in PCM4_MU0815_SI_SITES}
PCM4_CN_POG24_MU1102_SI_SIGNATURES = dict(PCM4_MU1302_SI_SIGNATURES)
PCM4_CN_POG24_MU1102_SI_SIGNATURES['handler_event'] = (
    0x130050,
    '70402de90040a0e10150a0e1a6faffeb082094e5040bd4ed00c095e50010a0e3040bc0ed1cc080e5082080e57040bde8',
)

# MU0818 (seen on train P0818, CN-market car; rel/CLU8_ASIA, 5.49.12 SR3) smartphone_integrator
# 9d4f4be3: the MU0815 code with functions reordered in the low text. Every
# MU0815 signature and call site sits at its MU0815 address, except
# handler_event (0x1302f4 -> 0x128534, same bytes); the two handler calls and
# the re-arm tail differ only in BL displacements. Same object layout as
# MU0815: job slot +0x14, kick at 0x17f960 with the MU0815 byte test at +88.
PCM4_MU0818_SI_SHA256 = '9d4f4be34dd39bc5f336e3d90f7e404e1ce2fb8104c3c73321bd3b7c1f1151af'
PCM4_MU0818_REARM_POST = binascii.unhexlify('08c08ce2000c8de900c08de5c5c5feebf004c4e1f4d08de2')
PCM4_MU0818_SI_SIGNATURES = dict(PCM4_MU0815_SI_SIGNATURES)
PCM4_MU0818_SI_SIGNATURES['handler_event'] = (0x128534, PCM4_MU0815_SI_SIGNATURES['handler_event'][1])
PCM4_MU0818_SI_SITES = dict(PCM4_MU0815_SI_SITES)

JOB_PROLOGUE = binascii.unhexlify('10402de90040a0e1080090e5')

SI_SIGS = (
    ('prepare', 'f04f2de9286090e50050a0e16cd04de20170a0e10600a0e1d81496e535a5ffeb303095e5b0439fe5'),
    ('cleanup', 'f04f2de9286090e50040a0e1f4d04de20190a0e10600a0e1d81496e502a0a0e14ea6ffeb303094e5'),
    ('connect', '030052e370402de90240a0e10150a0e17080bd887bffffeb0510a0e10420a0e1003090e51c3093e5'),
    ('carplay_device', '000051e304402de50100a0131000001ab8c190e500005ce30c0000dac04190e5003094e5003093e5'),
    ('publish', 'f04f2de961df4de24ca89fe5d8308de22c308de50160a0e140389fe50aa08fe03cc89fe50240a0e1'),
    ('record_ctor', '70402de91b0bdfed0040a0e1020bc0ed0050a0e3240080e2b051c4e10560a0e1b251c4e11450c4e5'),
    ('upsert', 'f04f2de955df4de294279fe5133e8de21c308de50170a0e188379fe502208fe018208de50050a0e1'),
    ('upsert_commit', 'f0472de90180a0e1b81190e5c8d04de22ca29fe50040a0e1000051e30290a0e10aa08fe00d0000da'),
    ('remove_phone', 'b82190e5f0412de9000052e30060a0e1f081bdd8c00190e5003090e5003093e5030051e10040a003'),
    ('get_state', 'd03101e3033090e7080053e3473e83920000a08306308392030190971eff2fe1fc0040e2ffffffea'),
    ('enum_conv', '1c309fe5060050e30000a08303308fe0'),
    ('handler_event', '70402de90040a0e10150a0e1140700eb082094e5040bd4ed00c095e50010a0e3040bc0ed1cc080e5082080e57040bde8476800ea24309fe524209fe503308fe0'),
    ('chk_app_dev', '50319fe504402de503308fe0030051e301f18f90070000ea230000ea010000ea1a0000ea060000ea'),
    ('chk_app_ok', '043490e5010053e30100000a0000a0e31eff2fe1030051e301f18f90faffffea110000ea0b0000ea'),
    ('chk_dev_app', 'b8c190e504402de500005ce30d00000a014082e20030a0e3000053e30c0000ba0c0053e10a0000aa'),
    ('job_enqueue', '70402de9003050e2a0409fe508d04de20150a0e104408fe00800000a082093e5011042e2040051e3'),
    ('listener_dispatch', 'dc0040e2ffffffea002092e5efffffea14309fe514209fe503308fe0022093e7082082e2002080e5'),
)

MASK_R0R3_R12_LR = 0xF | (1 << 12) | (1 << 14)


def stat_reg(path):
    try:
        st = os.stat(path)
    except OSError as err:
        if err.args and err.args[0] == 2:
            return None
        raise
    if st[0] & 0xf000 != 0x8000:
        raise ValueError('not a regular file: ' + path)
    return st


def align(val, boundary):
    return (val + boundary - 1) & ~(boundary - 1)


def ieee_crc32(data):
    crc = 0xFFFFFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            if crc & 1:
                crc = (crc >> 1) ^ 0xEDB88320
            else:
                crc >>= 1
    return (~crc) & 0xFFFFFFFF


def mask_arm_word(w):
    if ((w >> 25) & 7) == 5:
        return (w & 0xFF000000, 0xFF000000)
    if ((w >> 26) & 3) == 1 and ((w >> 16) & 0xF) == 0xF:
        return (w & 0xFFFFF000, 0xFFFFF000)
    return (w, 0xFFFFFFFF)


def decode_bl(pc_va, word):
    imm24 = word & 0xFFFFFF
    if imm24 & 0x800000:
        imm24 -= 0x1000000
    return (pc_va + 8 + (imm24 << 2)) & 0xFFFFFFFF


def enc_b(addr, target, cond=0xE):
    off = (target - (addr + 8)) >> 2
    if off < -(1 << 23) or off >= (1 << 23):
        raise ValueError('branch out of range')
    return (cond << 28) | (0xA << 24) | (off & 0xFFFFFF)


def enc_ldr_pc(rt, addr, lit_addr):
    off = lit_addr - (addr + 8)
    if off < 0 or off >= 0x1000:
        raise ValueError('literal pool out of range')
    return 0xE59F0000 | (rt << 12) | off


def build_hook_trampoline(slot_off, entry_va, hook_va, root_va, displaced, consumed_result, sized=False):
    # A branch to 'orig' is kept as its condition code until the label is known.
    ins = [
        0xE92D0000 | MASK_R0R3_R12_LR,        # stmfd sp!, {r0-r3,r12,lr}
        None,                                 # ldr r12, [pc, #lit]
        0xE5900000 | (12 << 16) | (12 << 12), # ldr r12, [r12, #0]
        0xE3500000 | (12 << 16) | 0,          # cmp r12, #0
        (0,),                                 # beq orig
    ]
    if sized:
        # 0.7.16: the slot must lie inside the adapter's table (table_size at
        # +8). An older adapter has other data behind its shorter table.
        ins.extend((
            0xE59CE008,                       # ldr lr, [r12, #8]
            0xE35E0000 | (slot_off + 4),      # cmp lr, #slot_off + 4
            (3,),                             # bcc orig
        ))
    ins.extend((
        0xE5900000 | (12 << 16) | (12 << 12) | slot_off,  # ldr r12, [r12, #slot_off]
        0xE3500000 | (12 << 16) | 0,          # cmp r12, #0
        (0,),                                 # beq orig
        0xE12FFF3C,                           # blx r12
        0xE3500000,                           # cmp r0, #0
        (0,),                                 # beq orig
        0xE8BD0000 | MASK_R0R3_R12_LR,        # ldmfd sp!, {r0-r3,r12,lr}
        0xE3A00000 | (consumed_result & 0xFF),# mov r0, #consumed_result
        0xE12FFF1E,                           # bx lr
    ))
    orig_idx = len(ins)
    ins.append(0xE8BD0000 | MASK_R0R3_R12_LR) # orig: ldmfd sp!, {r0-r3,r12,lr}
    w0, w1, w2 = struct.unpack_from('<3I', displaced, 0)
    ins.extend((w0, w1, w2))
    ins.append(enc_b(hook_va + len(ins) * 4, entry_va + 12))
    lit_idx = len(ins)
    ins.append(root_va)

    ins[1] = enc_ldr_pc(12, hook_va + 4, hook_va + lit_idx * 4)
    for i in range(orig_idx):
        if isinstance(ins[i], tuple):
            ins[i] = enc_b(hook_va + i * 4, hook_va + orig_idx * 4, cond=ins[i][0])
    return b''.join(struct.pack('<I', w & 0xFFFFFFFF) for w in ins)


def find_masked_once(data, hexstr, start, end):
    raw_sig = binascii.unhexlify(hexstr)
    n = len(raw_sig) >> 2
    sig = []
    exact_idx = -1
    for i in range(n):
        w = struct.unpack_from('<I', raw_sig, i * 4)[0]
        v, m = mask_arm_word(w)
        sig.append((v, m))
        if exact_idx < 0 and m == 0xFFFFFFFF:
            exact_idx = i
    if exact_idx < 0:
        return -1
    needle = struct.pack('<I', sig[exact_idx][0])
    pos = start
    found = -1
    while True:
        idx = data.find(needle, pos, end)
        if idx < 0:
            break
        base = idx - exact_idx * 4
        if base >= start and (base & 3) == 0 and base + n * 4 <= end:
            ok = True
            for j in range(n):
                v, m = sig[j]
                if (struct.unpack_from('<I', data, base + j * 4)[0] & m) != v:
                    ok = False
                    break
            if ok:
                if found >= 0:
                    return -2
                found = base
        pos = idx + 1
    return found


def find_once_bytes(data, needle):
    first = data.find(needle)
    if first < 0 or data.find(needle, first + 1) >= 0:
        return -1
    return first


def parse_elf32(raw):
    if len(raw) < 52 or raw[:4] != b'\x7fELF' or raw[4] != 1 or raw[5] != 1:
        raise ValueError('not a 32-bit LE ELF')
    e_type, e_machine = struct.unpack_from('<HH', raw, 16)
    if e_type != 2 or e_machine != 40:
        raise ValueError('not an ARM32 ET_EXEC')
    e_phoff, e_shoff = struct.unpack_from('<II', raw, 28)
    e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx = struct.unpack_from('<HHHHH', raw, 42)
    if e_phentsize != 32 or e_phnum < 4:
        raise ValueError('unexpected PHDR layout')
    phdrs = [list(struct.unpack_from('<8I', raw, e_phoff + i * 32)) for i in range(e_phnum)]
    secs = {}
    shdrs = []
    if e_shoff and e_shnum and e_shentsize == 40:
        shdrs = [struct.unpack_from('<10I', raw, e_shoff + i * 40) for i in range(e_shnum)]
        shstr = raw[shdrs[e_shstrndx][4]:shdrs[e_shstrndx][4] + shdrs[e_shstrndx][5]]
        for sh in shdrs:
            end = shstr.find(b'\x00', sh[0])
            nm = shstr[sh[0]:end].decode('ascii') if end >= sh[0] else ''
            if nm:
                secs[nm] = sh
    return e_phoff, phdrs, shdrs, secs


def v2f(loads, va):
    for p in loads:
        if p[2] <= va < p[2] + p[4]:
            return p[1] + (va - p[2])
    return None


def check_safe_prologue(raw, fo):
    pro = raw[fo:fo + 12]
    for i in range(3):
        w = struct.unpack_from('<I', pro, i * 4)[0]
        if (w >> 24) in (0xEA, 0xEB, 0xFA, 0xFB, 0x0A, 0x0B):
            return None
        if (w & 0x0F7F0000) in (0x051F0000, 0x059F0000):
            return None
    return pro


def resolve_si(raw):
    try:
        e_phoff, phdrs, shdrs, secs = parse_elf32(raw)
    except ValueError as err:
        return None, str(err)
    loads = [p for p in phdrs if p[0] == 1]
    if len(loads) != 2 or phdrs[0][0] != PT_ARM_EXIDX or e_phoff != 0x34:
        return None, 'unexpected stock SI PHDR layout'
    rx, rw = loads[0], loads[1]
    if rx[2] != 0x100000 or not (rx[6] & 1) or (rw[6] & 1):
        return None, 'unexpected SI segment base/flags'
    if '.dynsym' not in secs or '.rel.plt' not in secs or '.plt' not in secs or '.rel.dyn' not in secs or '.got' not in secs:
        return None, 'missing dynamic ELF sections'

    # 1. USB re-arm site (optional-already-patched check; must match stock OR patched once)
    rearm_pre, rearm_new, rearm_post = REARM_PRE, REARM_NEW, REARM_POST
    stock_sha256 = hashlib.sha256(raw).hexdigest()
    is_pcm4_mu1476 = stock_sha256 == PCM4_MU1476_SI_SHA256
    is_pcm4_mu0815 = stock_sha256 == PCM4_MU0815_SI_SHA256
    is_pcm4_mu1394 = stock_sha256 == PCM4_MU1394_SI_SHA256
    is_pcm4_mu0816 = stock_sha256 == PCM4_MU0816_SI_SHA256
    is_pcm4_mu1101 = stock_sha256 in (PCM4_MU1101_SI_SHA256, PCM4_MU1022_SI_SHA256,
                                      PCM4_MU1101_STOCK_SI_SHA256, PCM4_MU1022_STOCK_SI_SHA256)
    is_pcm4_mu0818 = stock_sha256 == PCM4_MU0818_SI_SHA256
    is_pcm4_mu1302 = stock_sha256 == PCM4_MU1302_STOCK_SI_SHA256
    is_pcm4_cn_pog24_mu1102 = stock_sha256 == PCM4_CN_POG24_MU1102_SI_SHA256
    if is_pcm4_mu0818:
        rearm_pre, rearm_new, rearm_post = (
            PCM4_MU0815_REARM_PRE, PCM4_MU1476_REARM_NEW, PCM4_MU0818_REARM_POST,
        )
    elif is_pcm4_cn_pog24_mu1102:
        rearm_pre, rearm_new, rearm_post = (
            PCM4_MU1476_REARM_PRE, PCM4_MU1476_REARM_NEW, PCM4_CN_POG24_MU1102_REARM_POST,
        )
    elif is_pcm4_mu1302:
        rearm_pre, rearm_new, rearm_post = (
            PCM4_MU1476_REARM_PRE, PCM4_MU1476_REARM_NEW, PCM4_MU1302_REARM_POST,
        )
    elif is_pcm4_mu1101:
        rearm_pre, rearm_new, rearm_post = (
            PCM4_MU1476_REARM_PRE, PCM4_MU1476_REARM_NEW, PCM4_MU1101_REARM_POST,
        )
    elif is_pcm4_mu0816:
        rearm_pre, rearm_new, rearm_post = (
            PCM4_MU0815_REARM_PRE, PCM4_MU1476_REARM_NEW, PCM4_MU0816_REARM_POST,
        )
    elif is_pcm4_mu1394:
        rearm_pre, rearm_new, rearm_post = (
            PCM4_MU1476_REARM_PRE, PCM4_MU1476_REARM_NEW, PCM4_MU1394_REARM_POST,
        )
    elif is_pcm4_mu0815:
        rearm_pre, rearm_new, rearm_post = (
            PCM4_MU0815_REARM_PRE, PCM4_MU1476_REARM_NEW, PCM4_MU0815_REARM_POST,
        )
    elif is_pcm4_mu1476:
        rearm_pre, rearm_new, rearm_post = (
            PCM4_MU1476_REARM_PRE, PCM4_MU1476_REARM_NEW, PCM4_MU1476_REARM_POST,
        )
    rearm_off = find_once_bytes(raw, rearm_pre + REARM_OLD + rearm_post)
    rearm_needed = True
    if rearm_off >= 0:
        rearm_off += len(rearm_pre)
    else:
        rearm_done = find_once_bytes(raw, rearm_pre + rearm_new + rearm_post)
        if rearm_done < 0:
            return None, 'USB re-arm signature not found'
        rearm_off = rearm_done + len(rearm_pre)
        rearm_needed = False

    # 2. .dynsym lookups
    ds = secs['.dynsym']
    st = shdrs[ds[6]]
    strtab = raw[st[4]:st[4] + st[5]]
    want_dyn = {
        '_ZN10smartphone31CSmartphoneIntegratorController11s_pInstanceE': 'controller_ptr',
        '_ZN10smartphone30CControllerInternalJobListener15s_listenerArrayE': 'registration_array',
        '_ZTVN10smartphone40CControllerInternalJob_FakeConnectDeviceE': 'job_ztv',
    }
    dyn_vals = {}
    for off in range(ds[4], ds[4] + ds[5], ds[9]):
        ni, val, sz, info, other, shndx = struct.unpack_from('<IIIBBH', raw, off)
        if not val:
            continue
        end = strtab.find(b'\x00', ni)
        nm = strtab[ni:end].decode('ascii') if end >= ni else ''
        if nm in want_dyn:
            dyn_vals[want_dyn[nm]] = val
    if len(dyn_vals) != len(want_dyn):
        return None, 'missing required .dynsym symbols'

    job_vtable = dyn_vals['job_ztv'] + 8
    vt_fo = v2f(loads, job_vtable)
    if vt_fo is None or vt_fo + 16 > len(raw):
        return None, 'job_vtable not file-backed'
    job_dtor0 = struct.unpack_from('<I', raw, vt_fo)[0]
    job_delete = struct.unpack_from('<I', raw, vt_fo + 4)[0]
    job_exec = struct.unpack_from('<I', raw, vt_fo + 8)[0]
    job_exec_fo = v2f(loads, job_exec)
    if job_exec_fo is None or raw[job_exec_fo:job_exec_fo + 12] != JOB_PROLOGUE:
        return None, 'unexpected FakeConnectJob::execute prologue'

    # 3. .rel.plt -> string_set_plt, string_dtor_plt
    rp = secs['.rel.plt']
    plt_va = secs['.plt'][3]
    want_plt = {
        '_ZN4util14UnicodeString89setStringEPKcNS_20UnicodeString_common8EncodingEjb': 'string_set_plt',
        '_ZN4util14UnicodeString8D1Ev': 'string_dtor_plt',
    }
    plt_vals = {}
    idx = 0
    for off in range(rp[4], rp[4] + rp[5], 8):
        r_off, r_info = struct.unpack_from('<II', raw, off)
        sym_idx = r_info >> 8
        ni = struct.unpack_from('<I', raw, ds[4] + sym_idx * ds[9])[0]
        end = strtab.find(b'\x00', ni)
        nm = strtab[ni:end].decode('ascii') if end >= ni else ''
        if nm in want_plt:
            plt_vals[want_plt[nm]] = plt_va + 20 + 12 * idx
        idx += 1
    if len(plt_vals) != len(want_plt):
        return None, 'missing UnicodeString8 PLT symbols'

    # 4. Resolve job_alloc via .rel.dyn GOT slot of FakeConnectJob vtable
    rd = secs['.rel.dyn']
    got_va = secs['.got'][3]
    ztv_got = None
    for off in range(rd[4], rd[4] + rd[5], 8):
        r_off, r_info = struct.unpack_from('<II', raw, off)
        if (r_info & 0xFF) != 21:  # R_ARM_GLOB_DAT
            continue
        sym_idx = r_info >> 8
        ni = struct.unpack_from('<I', raw, ds[4] + sym_idx * ds[9])[0]
        end = strtab.find(b'\x00', ni)
        nm = strtab[ni:end].decode('ascii') if end >= ni else ''
        if nm == '_ZTVN10smartphone40CControllerInternalJob_FakeConnectDeviceE':
            ztv_got = r_off
            break
    if ztv_got is None:
        return None, 'missing FakeConnectJob vtable GOT entry'

    # Find FakeConnectJob::ctor by locating GOT offset (ztv_got - got_va) in literal pool
    # of a function that sets vtable+8 and is NOT job_dtor0 / job_delete.
    rx_start, rx_end, rx_va = rx[1], rx[1] + rx[4], rx[2]
    got_diff = ztv_got - got_va
    lit_needle = struct.pack('<I', got_diff)
    ctor_vas = []
    pos = rx_start
    while True:
        i = raw.find(lit_needle, pos, rx_end)
        if i < 0:
            break
        if (i & 3) == 0 and i >= rx_start + 64:
            # Verify preceding word is a GOT base delta (got_va - (add_pc + 8))
            got_delta = struct.unpack_from('<I', raw, i - 4)[0]
            # Scan backwards up to 64B for ADD rX, PC, rX where (add_va + 8 + got_delta) == got_va
            for back in range(8, 68, 4):
                w = struct.unpack_from('<I', raw, i - back)[0]
                if (w & 0xFFFF0FF0) == 0xE08F0000:
                    add_va = rx_va + (i - back - rx_start)
                    if ((add_va + 8 + got_delta) & 0xFFFFFFFF) == got_va:
                        # Scan backwards from add_va for PUSH {r4-r6, lr} (0xe92d4070)
                        for pback in range(4, 36, 4):
                            if struct.unpack_from('<I', raw, i - back - pback)[0] == 0xE92D4070:
                                cva = rx_va + (i - back - pback - rx_start)
                                if cva != job_dtor0 and cva != job_delete and cva not in ctor_vas:
                                    ctor_vas.append(cva)
                                break
                        break
        pos = i + 1
    if len(ctor_vas) != 1:
        return None, 'FakeConnectJob::ctor hits=%d' % len(ctor_vas)
    ctor_va = ctor_vas[0]

    # Find unique caller of ctor_va with MOV R0, #0x28 -> job_alloc
    alloc_vas = []
    mov28 = struct.pack('<I', 0xE3A00028)
    pos = rx_start
    while True:
        i = raw.find(mov28, pos, rx_end - 24)
        if i < 0:
            break
        if (i & 3) == 0:
            w_bl = struct.unpack_from('<I', raw, i + 16)[0]
            w_mov = struct.unpack_from('<I', raw, i + 12)[0]
            if w_mov == 0xE1A04000 and (w_bl >> 24) == 0xEB:
                bl_va = rx_va + (i + 16 - rx_start)
                if decode_bl(bl_va, w_bl) == ctor_va:
                    alloc_vas.append(rx_va + (i - 16 - rx_start))
        pos = i + 4
    if len(alloc_vas) != 1:
        return None, 'job_alloc hits=%d' % len(alloc_vas)
    job_alloc = alloc_vas[0]

    # 5. Resolve all 17 masked ARM signatures
    sigs = {}
    if (is_pcm4_mu1476 or is_pcm4_mu0815 or is_pcm4_mu1394 or is_pcm4_mu0816 or is_pcm4_mu1101 or
            is_pcm4_mu0818 or is_pcm4_mu1302 or is_pcm4_cn_pog24_mu1102):
        signatures = (PCM4_MU0815_SI_SIGNATURES if is_pcm4_mu0815 else
                      PCM4_MU0818_SI_SIGNATURES if is_pcm4_mu0818 else
                      PCM4_MU0816_SI_SIGNATURES if is_pcm4_mu0816 else
                      PCM4_MU1101_SI_SIGNATURES if is_pcm4_mu1101 else
                      PCM4_CN_POG24_MU1102_SI_SIGNATURES if is_pcm4_cn_pog24_mu1102 else
                      PCM4_MU1302_SI_SIGNATURES if is_pcm4_mu1302 else
                      PCM4_MU1394_SI_SIGNATURES if is_pcm4_mu1394 else PCM4_MU1476_SI_SIGNATURES)
        sites = (PCM4_MU0815_SI_SITES if is_pcm4_mu0815 else
                 PCM4_MU0818_SI_SITES if is_pcm4_mu0818 else
                 PCM4_MU0816_SI_SITES if is_pcm4_mu0816 else
                 PCM4_MU1101_SI_SITES if is_pcm4_mu1101 else
                 PCM4_MU1302_SI_SITES if (is_pcm4_mu1302 or is_pcm4_cn_pog24_mu1102) else {})
        def site_at(us_address):
            return sites.get(us_address, us_address)

        for name, (va, hexstr) in signatures.items():
            code = binascii.unhexlify(hexstr)
            off = v2f(loads, va)
            if off is None or off + len(code) > rx_end or raw[off:off + len(code)] != code:
                return None, 'Porsche %s fingerprint mismatch' % name
            sigs[name] = va
        for site, target in ((site_at(0x181800), sigs['handler_event']), (site_at(0x181274), sigs['handler_event']),
                             (site_at(0x1817bc), site_at(0x1808e0)), (site_at(0x181388), site_at(0x1808e0))):
            off = v2f(loads, site)
            if off is None:
                return None, 'Porsche lifecycle callsite out of range'
            insn = struct.unpack_from('<I', raw, off)[0]
            if insn >> 24 != 0xeb or decode_bl(site, insn) != target:
                return None, 'Porsche lifecycle callsite mismatch'

        # The FakeConnect job calls slot +0x1c in Porsche. Its listener thunk
        # dereferences the app argument and tail-calls the controller.
        job_dispatch_off = v2f(loads, job_exec + 0x28)
        if job_dispatch_off is None or struct.unpack_from('<I', raw, job_dispatch_off)[0] != (0xe5933014 if (is_pcm4_mu0815 or is_pcm4_mu0816 or is_pcm4_mu0818) else 0xe593301c):
            return None, 'Porsche FakeConnect job slot mismatch'
        thunk_branch = sigs['listener_dispatch'] + 0xc
        thunk_off = v2f(loads, thunk_branch)
        if thunk_off is None:
            return None, 'Porsche connection thunk out of range'
        insn = struct.unpack_from('<I', raw, thunk_off)[0]
        if insn >> 24 != 0xea or decode_bl(thunk_branch, insn) != sigs['connect']:
            return None, 'Porsche connection thunk target mismatch'
        state_call = site_at(0x167a48)
        state_off = v2f(loads, state_call)
        if state_off is None:
            return None, 'Porsche state lookup callsite out of range'
        insn = struct.unpack_from('<I', raw, state_off)[0]
        if insn >> 24 != 0xeb or decode_bl(state_call, insn) != sigs['get_state']:
            return None, 'Porsche connection state lookup mismatch'

        # Stock connect publishes discovered devices from the controller's
        # DSI implementation pointer and inline device list.
        publish_call = site_at(0x167b10)
        publish_off = v2f(loads, publish_call - 12)
        if publish_off is None:
            return None, 'Porsche device publication callsite out of range'
        impl, devices, mode, insn = struct.unpack_from('<4I', raw, publish_off)
        if (impl, devices, mode) != (0xe5940c44, 0xe2841e23, 0xe3a02001) or (
                insn >> 24 != 0xeb or decode_bl(publish_call, insn) != sigs['publish']):
            return None, 'Porsche device publication callsite mismatch'

        # The commit path allocates a 168-byte record before inserting it.
        # Verify this call chain as well as the constructor byte signature.
        allocation_off = v2f(loads, site_at(0x170958))
        commit_off = v2f(loads, site_at(0x17d9c8))
        if allocation_off is None or commit_off is None:
            return None, 'Porsche record callsite out of range'
        size_insn, _, _, _, ctor_branch = struct.unpack_from('<5I', raw, allocation_off)
        commit_branch = struct.unpack_from('<I', raw, commit_off)[0]
        if (size_insn != 0xe3a000a8 or
                ctor_branch >> 24 != 0xeb or decode_bl(site_at(0x170968), ctor_branch) != sigs['record_ctor'] or
                commit_branch >> 24 != 0xeb or decode_bl(site_at(0x17d9c8), commit_branch) != sigs['upsert_commit']):
            return None, 'Porsche record allocation or commit callsite mismatch'

        # addUniqueID takes a third argument pointing at a native string.
        # Confirm the firmware's call and the callee's use of that argument.
        upsert_off = v2f(loads, site_at(0x17d68c))
        string_off = v2f(loads, site_at(0x1710b8))
        if upsert_off is None or string_off is None:
            return None, 'Porsche ID assignment callsite out of range'
        insn = struct.unpack_from('<I', raw, upsert_off)[0]
        string_arg = struct.unpack_from('<2I', raw, string_off)
        if insn >> 24 != 0xeb or decode_bl(site_at(0x17d68c), insn) != sigs['upsert'] or (
                string_arg != (0xe59d1044, 0xe284002c)):
            return None, 'Porsche ID assignment callsite mismatch'

        # Porsche keeps the same four app cases but stores their eligibility
        # words at different offsets from Audi.
        for site, name in ((site_at(0x189f24), 'chk_app_ok'), (site_at(0x189f3c), 'chk_dev_app')):
            eligibility_off = v2f(loads, site)
            if eligibility_off is None:
                return None, 'Porsche app eligibility callsite out of range'
            insn = struct.unpack_from('<I', raw, eligibility_off)[0]
            if insn >> 24 != 0xeb or decode_bl(site, insn) != sigs[name]:
                return None, 'Porsche app eligibility callsite mismatch'

        # 0.7.16: the three callers of the iAP1 launch trigger.
        for caller in PCM4_TRIGGER_IAP1_CALLERS:
            site = site_at(caller)
            caller_off = v2f(loads, site)
            if caller_off is None:
                return None, 'Porsche iAP1 trigger callsite out of range'
            insn = struct.unpack_from('<I', raw, caller_off)[0]
            if insn >> 24 != 0xeb or decode_bl(site, insn) != sigs['trigger_iap1']:
                return None, 'Porsche iAP1 trigger callsite mismatch'
    for name, hexstr in SI_SIGS:
        if name in sigs:
            continue
        found = find_masked_once(raw, hexstr, rx_start, rx_end)
        if found < 0:
            return None, 'sig %s %s' % (name, 'ambiguous' if found == -2 else 'not found')
        sigs[name] = rx_va + (found - rx_start)

    # 6. Resolve handler_kick & cross-verify handler_event via prepare & cleanup BL calls
    prep_va = sigs['prepare']
    cln_va = sigs['cleanup']
    he_va = sigs['handler_event']

    def scan_bls(fn_va, reg_mov, span):
        fo = rx_start + (fn_va - rx_va)
        saw_he = False
        kicks = set()
        for k in range(8, span, 4):
            w = struct.unpack_from('<I', raw, fo + k)[0]
            if (w >> 24) == 0xEB:
                t = decode_bl(fn_va + k, w)
                if t == he_va:
                    saw_he = True
                w1 = struct.unpack_from('<I', raw, fo + k - 4)[0]
                w2 = struct.unpack_from('<I', raw, fo + k - 8)[0]
                if (w1 == 0xE3A01001 and w2 == reg_mov) or (w2 == 0xE3A01001 and w1 == reg_mov):
                    kicks.add(t)
        return saw_he, kicks

    saw_he_p, kicks_p = scan_bls(prep_va, 0xE1A00005, 0x240)
    saw_he_c, kicks_c = scan_bls(cln_va, 0xE1A00004, 0x240)
    if not (saw_he_p and saw_he_c):
        return None, 'prepare/cleanup do not both call handler_event'
    common_kicks = [x for x in kicks_p if x in kicks_c]
    if len(common_kicks) != 1:
        return None, 'handler_kick ambiguous (%d)' % len(common_kicks)
    handler_kick = common_kicks[0]

    # 7. Resolve ev_ctors[0..4] from handler_event relative BL offsets
    ev_ctors = []
    for rel in (0x0c, -0x2c, -0x60, -0x8c, -0xb4):
        va = he_va + rel
        fo = v2f(loads, va)
        if fo is None:
            return None, 'ev_ctor callsite out of range'
        w = struct.unpack_from('<I', raw, fo)[0]
        if (w >> 24) != 0xEB:
            return None, 'ev_ctor callsite not BL'
        t = decode_bl(va, w)
        if t < rx_va or t >= rx_va + rx[4]:
            return None, 'ev_ctor target outside RX'
        ev_ctors.append(t)

    # 8. Verify all hook prologues are PC-relative-free and branch-free
    # (name, entry, adapter slot, consumed result, trampoline checks table size)
    hooks = (
        ('prepare',        prep_va,               12, 0, False),
        ('cleanup',        cln_va,                16, 0, False),
        ('job',            job_exec,              20, 0, False),
        ('connect',        sigs['connect'],       24, 0, False),
        ('carplay_device', sigs['carplay_device'],28, 1, False),
    )
    if 'trigger_iap1' in sigs:
        # 0.7.16 (PCM4 only): returns 0, the stock "flags already exist" result.
        hooks = hooks + (('iap1', sigs['trigger_iap1'], 32, 0, True),)
    displaced = {}
    for hname, hva, _, _, _ in hooks:
        fo = rx_start + (hva - rx_va)
        pro = check_safe_prologue(raw, fo)
        if pro is None:
            return None, 'unsafe displaced prologue for ' + hname
        displaced[hname] = pro

    return {
        'e_phoff': e_phoff,
        'phdrs': phdrs,
        'rx': rx,
        'rw': rw,
        'rearm_off': rearm_off,
        'rearm_needed': rearm_needed,
        'rearm_new': rearm_new,
        'hooks': hooks,
        'displaced': displaced,
        'addrs': {
            'controller_ptr': dyn_vals['controller_ptr'],
            'registration_array': dyn_vals['registration_array'],
            'listener_dispatch': sigs['listener_dispatch'],
            'job_alloc': job_alloc,
            'job_enqueue': sigs['job_enqueue'],
            'job_vtable': job_vtable,
            'job_delete': job_delete,
            'publish': sigs['publish'],
            'string_set_plt': plt_vals['string_set_plt'],
            'string_dtor_plt': plt_vals['string_dtor_plt'],
            'record_ctor': sigs['record_ctor'],
            'upsert': sigs['upsert'],
            'upsert_commit': sigs['upsert_commit'],
            'remove_phone': sigs['remove_phone'],
            'connect_fn': sigs['connect'],
            'get_state': sigs['get_state'],
            'ev_ctors': ev_ctors,
            'enum_conv': sigs['enum_conv'],
            'handler_event': he_va,
            'handler_kick': handler_kick,
            'chk_app_dev': sigs['chk_app_dev'],
            'chk_app_ok': sigs['chk_app_ok'],
            'chk_dev_app': sigs['chk_dev_app'],
        },
    }, None


def apply_si_stage2(stock_path, out_path):
    with open(stock_path, 'rb') as fp:
        raw = fp.read()
    info, err = resolve_si(raw)
    if info is None:
        return 4, {'status': 'skipped', 'reason': err}

    rx = info['rx']
    rw = info['rw']
    rw_phdr_idx = -1
    for idx, p in enumerate(info['phdrs']):
        if p[0] == 1 and (p[6] & 2) and not (p[6] & 1):
            rw_phdr_idx = idx
            break
    if rw_phdr_idx < 0:
        return 4, {'status': 'skipped', 'reason': 'no RW PT_LOAD found'}

    # Reserve 4-byte RW root in BSS tail and place 1-page R+X cave right after
    root_va = align(rw[2] + rw[5], 16)
    cave_va = align(root_va + 4, PAGE)
    # Keep page congruence: (cave_off - cave_va) % 0x1000 == 0
    cave_off = align(len(raw), PAGE)
    rw_memsz_new = (root_va + 4) - rw[2]

    a = info['addrs']
    header_words = [
        SI_MAGIC, SI_ABI, 33 * 4, 0,  # magic, abi, header_size, crc32 placeholder
        cave_va, root_va,
        a['controller_ptr'], a['registration_array'], a['listener_dispatch'],
        a['job_alloc'], a['job_enqueue'], a['job_vtable'], a['job_delete'],
        a['publish'], a['string_set_plt'], a['string_dtor_plt'],
        a['record_ctor'], a['upsert'], a['upsert_commit'], a['remove_phone'],
        a['connect_fn'], a['get_state'],
        a['ev_ctors'][0], a['ev_ctors'][1], a['ev_ctors'][2], a['ev_ctors'][3], a['ev_ctors'][4],
        a['enum_conv'], a['handler_event'], a['handler_kick'],
        a['chk_app_dev'], a['chk_app_ok'], a['chk_dev_app'],
    ]
    hdr_bytes = bytearray(struct.pack('<33I', *header_words))
    crc = ieee_crc32(hdr_bytes)
    struct.pack_into('<I', hdr_bytes, 12, crc)

    cave = bytearray(PAGE)
    cave[0:len(hdr_bytes)] = hdr_bytes

    cursor = 0x100
    edits = []
    if info['rearm_needed']:
        edits.append((info['rearm_off'], info['rearm_new']))

    hook_vas = {}
    for hname, hva, slot_off, consumed_res, sized in info['hooks']:
        code = build_hook_trampoline(
            slot_off, hva, cave_va + cursor, root_va,
            info['displaced'][hname], consumed_res, sized,
        )
        cave[cursor:cursor + len(code)] = code
        hook_vas[hname] = cave_va + cursor
        b_word = enc_b(hva, cave_va + cursor)
        fo = rx[1] + (hva - rx[2])
        edits.append((fo, struct.pack('<3I', b_word, b_word, b_word)))
        cursor = align(cursor + len(code), 16)
    if cursor > PAGE:
        raise ValueError('SI cave overflow')

    # Replace PHDR[0] (PT_ARM_EXIDX) in place with R+X cave PT_LOAD and update RW p_memsz
    hook_phdr = struct.pack('<8I', 1, cave_off, cave_va, cave_va, PAGE, PAGE, 5, PAGE)
    edits.append((info['e_phoff'], hook_phdr))
    edits.append((info['e_phoff'] + rw_phdr_idx * 32 + 20, struct.pack('<I', rw_memsz_new)))
    edits.sort()

    for i in range(len(edits) - 1):
        if edits[i][0] + len(edits[i][1]) > edits[i + 1][0]:
            raise ValueError('overlapping SI edits')

    view = memoryview(raw)
    pos = 0
    with open(out_path, 'wb') as out:
        for at, data in edits:
            if at > pos:
                out.write(view[pos:at])
            out.write(data)
            pos = at + len(data)
        if pos < len(raw):
            out.write(view[pos:])
        pad = cave_off - len(raw)
        if pad:
            out.write(b'\x00' * pad)
        out.write(cave)

    del view, raw
    gc.collect()
    return 0, {
        'status': 'patched',
        'abi': SI_ABI,
        'hooks': len(info['hooks']),
        'cave_va': hex(cave_va),
        'root_va': hex(root_va),
        'crc32': hex(crc),
        'controller_ptr': hex(a['controller_ptr']),
        'job_alloc': hex(a['job_alloc']),
    }


def check_si(si_path):
    if stat_reg(si_path) is None:
        return 4, {'status': 'skipped', 'reason': 'missing smartphone_integrator'}
    bak = si_path + '.carplay-stock'
    src = bak if stat_reg(bak) is not None else si_path
    with open(src, 'rb') as fp:
        raw = fp.read()
    info, err = resolve_si(raw)
    del raw
    gc.collect()
    if info is None:
        return 4, {'status': 'skipped', 'reason': err}
    return 0, {
        'status': 'ready',
        'source': src,
        'controller_ptr': hex(info['addrs']['controller_ptr']),
        'job_alloc': hex(info['addrs']['job_alloc']),
    }


def main(argv):
    try:
        if len(argv) == 3 and argv[1] == 'check':
            rc, res = check_si(argv[2])
        elif len(argv) == 4 and argv[1] == 'patch':
            rc, res = apply_si_stage2(argv[2], argv[3])
        else:
            print('usage: si_wireless_patcher.py check SI_BIN | patch STOCK_SI OUT_SI')
            return 1
        print(json.dumps(res))
        return rc
    except Exception as err:
        print('si_wireless_patcher error: ' + str(err))
        return 1


if __name__ == '__main__':
    sys.exit(main(sys.argv))
