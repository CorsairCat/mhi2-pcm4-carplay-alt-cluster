#!/usr/bin/env python3
"""Offline, exact-firmware validation of current hook declarations. No execution."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct

from compare_audi_interfaces import file_offset, symbols

ROOT = Path(__file__).resolve().parents[1]
REVIEWED = {(0xe92d41f0, 0xe28050bc), (0xe92d4ff0, 0xe24dde4d),
            (0xe92d4ff0, 0xed2d8b02), (0xe92d4ff0, 0xed2d8b04),
            (0xe92d4ff0, 0xe1a06002)}
TARGETS = ['AirPlayReceiverSessionSetSecurityInfo', 'AirPlayCopyServerInfo',
           'AirPlayReceiverSessionSetup', 'AirPlayReceiverSessionStart',
           'AirPlayReceiverSessionTearDown', 'AirPlayReceiverSessionPlatformControl',
           'AirPlayReceiverSessionControl']


def receiver_profile(source, digest):
    table = re.search(r'airplay_profiles\[\]\s*=\s*\{(.*?)\n\};', source, re.S)
    if table is None:
        raise ValueError('Missing receiver profile table')
    rows = re.findall(r'\{"([^"]+)",\s*"([a-f0-9]{64})",\s*\{([^{}]+)\},\s*\{([^{}]+)\}\}', table[1])
    if len(rows) != len({row[1] for row in rows}):
        raise ValueError('Duplicate receiver profile identity')
    for label, sha256, entries, crypto in rows:
        if sha256 == digest:
            return label, entries.split(','), crypto.split(',')
    raise ValueError('Receiver identity absent from profile table')


def audit(source, library, expected_hash):
    data = library.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    if digest != expected_hash:
        raise ValueError('Receiver identity mismatch')
    exports = symbols(library)
    names = re.findall(r'"([^"]+)"', re.search(
        r'const char \*names\[\]=\{(.*?)\};', source).group(1))
    guards = re.findall(r'\{(0x[0-9a-f]+),(0x[0-9a-f]+)\}', re.search(
        r'const uint32_t words\[7\]\[2\]=\{(.*?)\};', source).group(1))
    firmware, offsets, crypto = receiver_profile(source, digest)
    if names != TARGETS or len(guards) != 7 or len(offsets) != 7:
        raise ValueError('Hook inventory changed; instruction review required')
    checks = []
    for name, pair, offset in zip(names, guards, offsets):
        expected = tuple(int(x, 16) for x in pair)
        if expected not in REVIEWED:
            raise ValueError('Unreviewed displaced instructions: ' + name)
        if exports.get(name) != int(offset, 16):
            raise ValueError('Hook symbol/image offset mismatch: ' + name)
        at = file_offset(data, exports[name])
        if struct.unpack_from('<2I', data, at) != expected:
            raise ValueError('Hook entry guard mismatch: ' + name)
        checks.append(dict(name=name, address=offset, words=[hex(x) for x in expected]))
    required = re.findall(r'LOAD\([^,]+,"([^"]+)"\)', source)
    if not required or any(name not in exports for name in required):
        raise ValueError('Missing hook API export')
    crypto_names = ('AirPlay_DeriveAESKeySHA512ForScreen', 'AES_CTR_Init',
                    'AES_CTR_Update', 'AES_CTR_Final')
    if len(crypto) != len(crypto_names):
        raise ValueError('Crypto image-offset inventory changed')
    for name, offset in zip(crypto_names, crypto):
        if exports.get(name) != int(offset, 16):
            raise ValueError('Crypto symbol/image offset mismatch: ' + name)
    return dict(firmware=firmware, receiver_sha256=digest, hooks=checks, required_api_count=len(required),
                crypto_offsets_checked=len(crypto), static_gate_passes=True,
                limitations=['No ARM instruction execution or complete C ABI proof.',
                             'No proof of thread quiescence or QNX memory permissions.',
                             'No iPhone, J9, graphics or vehicle runtime validation.'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--library', type=Path, default=ROOT / 'private/analysis/mu1476-aio-app50/files/eso/lib/libairplay.so')
    parser.add_argument('--source', type=Path, default=ROOT / 'native/pcm4_airplay_hook.c')
    parser.add_argument('--expected-hash', help='SHA-256 from the reviewed firmware reference')
    parser.add_argument('--report', type=Path)
    args = parser.parse_args()
    expected = args.expected_hash or json.loads((ROOT / 'profiles/pcm4-mu1476-display.json').read_text())['airplay_sha256']
    try:
        result = audit(args.source.read_text(), args.library, expected)
    except (ValueError, AttributeError, OSError, struct.error) as error:
        result = dict(static_gate_passes=False, error=str(error))
    if args.report:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps(result, indent=2))
    return 0 if result['static_gate_passes'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
