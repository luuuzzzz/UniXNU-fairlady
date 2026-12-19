#!/usr/bin/env python3
"""Fetch and verify the iPhone18,3 iOS 26.6.2 (23G90) IPSW members used by the fairlady desktop-target resource checklist.

Two different digests are checked and kept distinct:
  * BuildManifest.plist Digest: 48-byte SHA-384 of the extracted member bytes.
  * board.toml [ipsw.sha256] pins and resource extracted_sha256: SHA-256 of the same
    extracted member bytes (what unixnu.ipsw.Ipsw.extract() compares).

The remote IPSW is read with HTTP Range requests and never downloaded as one blob.
"""
import argparse
import hashlib
import io
import json
import plistlib
import struct
import subprocess
import sys
import time
import urllib.error
import urllib.request
import zipfile
from pathlib import Path

CHUNK = 8 << 20
DEFAULT_COMPONENTS = [
    'KernelCache', 'OS', 'Cryptex1,SystemOS', 'StaticTrustCache',
    'Cryptex1,SystemTrustCache', 'Cryptex1,AppOS', 'Cryptex1,AppTrustCache',
    'Cryptex1,AppVolume', 'SystemVolume', 'Cryptex1,SystemVolume', 'DeviceTree',
]


class RangeFile(io.RawIOBase):
    def __init__(self, url, block=32 << 20, retries=6):
        self.url, self.block, self.retries = url, block, retries
        self.position = 0
        self.cache = {}
        request = urllib.request.Request(url, method='HEAD')
        with urllib.request.urlopen(request, timeout=60) as response:
            self.size = int(response.headers['Content-Length'])
        probe = urllib.request.Request(url, headers={'Range': 'bytes=0-0'})
        with urllib.request.urlopen(probe, timeout=60) as response:
            if response.status != 206:
                raise RuntimeError(f'{url} does not support range requests')

    def readable(self):
        return True

    def seekable(self):
        return True

    def tell(self):
        return self.position

    def seek(self, offset, whence=0):
        self.position = {0: offset, 1: self.position + offset, 2: self.size + offset}[whence]
        return self.position

    def _block(self, index):
        if index not in self.cache:
            if len(self.cache) >= 4:
                self.cache.pop(next(iter(self.cache)))
            start = index * self.block
            end = min(start + self.block, self.size) - 1
            for attempt in range(self.retries):
                try:
                    request = urllib.request.Request(self.url, headers={'Range': f'bytes={start}-{end}'})
                    with urllib.request.urlopen(request, timeout=180) as response:
                        data = response.read()
                    if len(data) != end - start + 1:
                        raise OSError(f'short range response: {len(data)} != {end - start + 1}')
                    self.cache[index] = data
                    return data
                except (OSError, urllib.error.URLError) as error:
                    if attempt == self.retries - 1:
                        raise RuntimeError(f'range fetch failed at {start}-{end}: {error}') from error
                    time.sleep(2 ** attempt)
        return self.cache[index]

    def readinto(self, buffer):
        want = min(len(buffer), self.size - self.position)
        done = 0
        while done < want:
            index, inside = divmod(self.position, self.block)
            data = self._block(index)[inside:inside + want - done]
            buffer[done:done + len(data)] = data
            done += len(data)
            self.position += len(data)
        return done


def sha256_file(path):
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        while chunk := stream.read(CHUNK):
            digest.update(chunk)
    return digest.hexdigest()


def sha384_file(path):
    digest = hashlib.sha384()
    with path.open('rb') as stream:
        while chunk := stream.read(CHUNK):
            digest.update(chunk)
    return digest.hexdigest()


def load_manifest(path):
    return json.loads(Path(path).read_text(encoding='utf-8'))


def save_manifest(path, manifest):
    Path(path).write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')


def download_stored_resumable(url, stream, info, partial, name, expected_size, expected_sha384):
    """Resume an uncompressed IPSW member directly by HTTP Range (for multi-GB OS/SystemOS)."""
    if info.compress_type != 0 or info.flag_bits & 0x08:
        raise RuntimeError('resumable path requires stored member with known local header')
    stream.seek(info.header_offset)
    lh = stream.read(30)
    if len(lh) != 30 or struct.unpack_from('<I', lh, 0)[0] != 0x04034b50:
        raise RuntimeError('bad local file header')
    fname_len, extra_len = struct.unpack_from('<HH', lh, 26)
    data_offset = info.header_offset + 30 + fname_len + extra_len
    have = partial.stat().st_size if partial.is_file() else 0
    if have > expected_size:
        partial.unlink()
        have = 0
    if have == expected_size:
        print(f'[{name}] resuming complete partial {have} bytes; verifying', flush=True)
    else:
        print(f'[{name}] resumable download from {have}/{expected_size} bytes', flush=True)
        last_report = time.time(); started_at = time.time(); started_have = have
        failures = 0
        while have < expected_size:
            request = urllib.request.Request(url, headers={'Range': f'bytes={data_offset + have}-{data_offset + expected_size - 1}'})
            try:
                with urllib.request.urlopen(request, timeout=180) as response:
                    if response.status not in (200, 206):
                        raise OSError(f'HTTP {response.status}')
                    if response.status == 200 and have:
                        raise OSError('server ignored Range on resume')
                    with partial.open('ab' if have else 'wb') as target:
                        while True:
                            chunk = response.read(CHUNK)
                            if not chunk:
                                break
                            target.write(chunk); have += len(chunk)
                            now = time.time()
                            if now - last_report >= 20:
                                rate = (have - started_have) / max(now - started_at, 1) / (1 << 20)
                                print(f'[{name}] {have / (1 << 20):.1f}/{expected_size / (1 << 20):.1f} MiB ({rate:.1f} MiB/s, resumed={started_have > 0})', flush=True)
                                last_report = now
                if have < expected_size:
                    raise OSError(f'short stream {have}/{expected_size}')
            except Exception as error:
                failures += 1
                if failures > 12:
                    raise RuntimeError(f'{name}: range download failed after retries at {have}: {error}') from error
                print(f'[{name}] retry {failures} at {have}: {error}', flush=True)
                time.sleep(min(2 ** failures, 30))
    size = partial.stat().st_size
    if size != expected_size:
        partial.unlink(); raise SystemExit(f'{name}: extracted size {size} != manifest {expected_size}')
    sha256 = hashlib.sha256(); sha384 = hashlib.sha384()
    with partial.open('rb') as source:
        while chunk := source.read(CHUNK):
            sha256.update(chunk); sha384.update(chunk)
    if sha384.hexdigest() != expected_sha384:
        partial.unlink(); raise SystemExit(f'{name}: extracted SHA-384 {sha384.hexdigest()} != BuildManifest {expected_sha384}')
    destination = Path(str(partial)[:-len('.partial')])
    partial.rename(destination)
    return destination, sha256.hexdigest(), sha384.hexdigest(), size

def main():
    repo = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo', type=Path, default=repo)
    parser.add_argument('--cache-dir', type=Path, default=None,
                        help='default: <repo>/.cache/ipsw/<board ipsw build>')
    parser.add_argument('--components', nargs='+', default=None,
                        help='component names from the IPSW manifest (default: formal-root asset list)')
    parser.add_argument('--verify-only', action='store_true',
                        help='do not use the network; verify files already present in --cache-dir')
    parser.add_argument('--update-manifest', action='store_true',
                        help='write verified SHA-256/size/status back to resources/fairlady-userland-resources.json')
    parser.add_argument('--write-report', action='store_true',
                        help='write resources/fairlady-ipsw-verification.json')
    parser.add_argument('--block-mib', type=int, default=32)
    args = parser.parse_args()

    repo = args.repo.resolve()
    board = __import__('tomllib').loads((repo / 'board.toml').read_text(encoding='utf-8'))
    manifest_path = repo / 'resources/fairlady-userland-resources.json'
    resources = load_manifest(manifest_path)
    ipsw_cfg = board['ipsw']
    if resources['ipsw']['url'] != ipsw_cfg['url']:
        raise SystemExit('board.toml [ipsw].url disagrees with resources manifest')
    cache = args.cache_dir or (repo / '.cache/ipsw' / ipsw_cfg['build'])
    cache.mkdir(parents=True, exist_ok=True)
    components = args.components or DEFAULT_COMPONENTS
    by_component = {item['component']: item for item in resources['resources']}

    remote_manifest = None
    zip_info = {}
    if not args.verify_only:
        stream = RangeFile(ipsw_cfg['url'], block=args.block_mib << 20)
        print(f'IPSW remote size={stream.size} bytes cache={cache}', flush=True)
        archive = zipfile.ZipFile(stream)
        remote_manifest = plistlib.loads(archive.read('BuildManifest.plist'))
        m = remote_manifest
        if (m['ProductVersion'], m['ProductBuildVersion']) != (ipsw_cfg['version'], ipsw_cfg['build']):
            raise SystemExit('remote IPSW version/build disagrees with board.toml')
        if ipsw_cfg['product'] not in m['SupportedProductTypes']:
            raise SystemExit('remote IPSW does not support the board product')
        identity = next((item for item in m['BuildIdentities']
                         if item['Info']['DeviceClass'] == ipsw_cfg['device_class']
                         and item['Info']['RestoreBehavior'] == 'Erase'
                         and int(item['ApChipID'], 16) == ipsw_cfg['chip_id']
                         and int(item['ApBoardID'], 16) == ipsw_cfg['board_id']), None)
        if identity is None:
            raise SystemExit('remote IPSW has no matching Erase build identity')
        (cache / 'manifest-identity.json').write_text(json.dumps({
            'version': m['ProductVersion'], 'build': m['ProductBuildVersion'],
            'product': ipsw_cfg['product'], 'device_class': ipsw_cfg['device_class'],
            'chip_id': ipsw_cfg['chip_id'], 'board_id': ipsw_cfg['board_id'],
        }, indent=2) + '\n')
        for name in components:
            if name not in identity['Manifest']:
                raise SystemExit(f'{name} is not in the remote build identity')
            entry = identity['Manifest'][name]
            member = entry['Info']['Path']
            info = archive.getinfo(member)
            digest = entry.get('Digest')
            if not isinstance(digest, bytes) or len(digest) != 48:
                raise SystemExit(f'{name} manifest Digest is not 48-byte SHA-384')
            zip_info[name] = (member, info.file_size, info.compress_size, info.compress_type, digest.hex())
    else:
        identity = None

    results = []
    failures = []
    board_pins = ipsw_cfg.get('sha256', {})
    for name in components:
        resource = by_component.get(name)
        if resource is None:
            raise SystemExit(f'{name} missing from resources manifest')
        if args.verify_only:
            member = resource['path']
            expected_sha384 = resource.get('manifest_digest_sha384')
            expected_size = resource.get('extracted_bytes')
        else:
            member, expected_size, compressed, ctype, expected_sha384 = zip_info[name]
            if member != resource['path']:
                raise SystemExit(f'{name} path mismatch: {member} != {resource["path"]}')
            if expected_sha384 != resource.get('manifest_digest_sha384'):
                raise SystemExit(f'{name} SHA-384 manifest digest disagrees with resources manifest')
        destination = cache / Path(member).name
        sidecar = {}
        raw_sha384 = None
        if not args.verify_only and not destination.is_file() and expected_size and expected_size > 512 * 1024 * 1024:
            print(f'[{name}] using parallel range downloader', flush=True)
            subprocess.run([sys.executable, str(repo / 'tools' / 'parallel_fetch_fairlady_aea.py'), name, '--repo', str(repo)], check=True)
        if args.verify_only and not destination.is_file():
            failures.append(f'{name}: missing {destination}')
            continue
        if destination.is_file() and not args.verify_only:
            size = destination.stat().st_size
            if expected_size is not None and size != expected_size:
                destination.unlink()
        if not destination.is_file():
            partial = destination.with_suffix(destination.suffix + '.partial')
            print(f'[{name}] downloading {member} ({expected_size} bytes) -> {destination.name}', flush=True)
            if expected_size is not None and expected_size > 512 * 1024 * 1024 and not args.verify_only:
                _, extracted_sha256, extracted_sha384, extracted_bytes = download_stored_resumable(
                    ipsw_cfg['url'], stream, archive.getinfo(member), partial, name, expected_size, expected_sha384)
            else:
                sha256, sha384, size = hashlib.sha256(), hashlib.sha384(), 0
                started = last = time.time()
                with archive.open(member) as source, partial.open('wb') as target:
                    while chunk := source.read(CHUNK):
                        target.write(chunk)
                        sha256.update(chunk); sha384.update(chunk); size += len(chunk)
                        now = time.time()
                        if now - last >= 10:
                            mib = size / (1 << 20)
                            print(f'[{name}] {mib:.1f}/{expected_size / (1 << 20):.1f} MiB '
                                  f'({mib / (now - started):.1f} MiB/s)', flush=True)
                            last = now
                if size != expected_size:
                    partial.unlink()
                    raise SystemExit(f'{name}: extracted size {size} != manifest {expected_size}')
                if sha384.hexdigest() != expected_sha384:
                    partial.unlink()
                    raise SystemExit(f'{name}: extracted SHA-384 {sha384.hexdigest()} != BuildManifest {expected_sha384}')
                partial.rename(destination)
                extracted_sha256, extracted_sha384, extracted_bytes = sha256.hexdigest(), sha384.hexdigest(), size
            destination.with_suffix(destination.suffix + '.json').write_text(json.dumps({
                'component': name, 'member': member, 'size': size,
                'sha256': extracted_sha256, 'sha384_manifest': extracted_sha384,
                'source': ipsw_cfg['url'],
            }, indent=2) + '\n', encoding='utf-8')
        else:
            print(f'[{name}] verifying cached {destination.name}', flush=True)
            extracted_sha256 = sha256_file(destination)
            extracted_bytes = destination.stat().st_size
            raw_sha384 = sha384_file(destination)
            if expected_size is not None and extracted_bytes != expected_size:
                failures.append(f'{name}: cached size {extracted_bytes} != expected {expected_size}')
                continue
            if expected_sha384 is None:
                expected_sha384 = resource.get('manifest_digest_sha384')
            raw_matches = raw_sha384 == expected_sha384
            sidecar_path = destination.with_suffix(destination.suffix + '.json')
            sidecar = {}
            if sidecar_path.is_file():
                try:
                    sidecar = json.loads(sidecar_path.read_text(encoding='utf-8'))
                except Exception:
                    sidecar = {}
            zip_crc_ok = bool(resource.get('zip_crc32_matches') or sidecar.get('zip_crc32_matches'))
            recorded_raw = resource.get('raw_sha384') or sidecar.get('raw_sha384')
            if not raw_matches:
                if resource.get('raw_sha384_matches_manifest') is False or sidecar.get('raw_sha384_matches_manifest') is False:
                    if recorded_raw not in (None, raw_sha384) or not zip_crc_ok:
                        failures.append(f'{name}: cached raw SHA-384 {raw_sha384} or ZIP CRC record disagrees')
                        continue
                else:
                    failures.append(f'{name}: cached SHA-384 {raw_sha384} != expected {expected_sha384}')
                    continue
        if raw_sha384 is None:
            raw_sha384 = extracted_sha384
        pin = board_pins.get(destination.name)
        if pin is not None and pin != extracted_sha256:
            failures.append(f'{name}: SHA-256 {extracted_sha256} != board.toml [ipsw.sha256] pin {pin}')
            continue
        if resource.get('extracted_sha256') not in (None, extracted_sha256):
            failures.append(f'{name}: SHA-256 {extracted_sha256} != resources manifest pin {resource["extracted_sha256"]}')
            continue
        raw_matches = raw_sha384 == expected_sha384
        result = {
            'component': name, 'path': member, 'file': destination.name,
            'bytes': extracted_bytes, 'manifest_digest_sha384': expected_sha384,
            'raw_sha384': raw_sha384, 'raw_sha384_matches_manifest': raw_matches,
            'zip_crc32_matches': bool(resource.get('zip_crc32_matches') or sidecar.get('zip_crc32_matches')) if not raw_matches else None,
            'extracted_sha256': extracted_sha256,
            'sha256_board_pin_present': pin is not None,
            'sha256_matches_board_pin': pin == extracted_sha256 if pin is not None else None,
        }
        results.append(result)
        print(f'[{name}] OK bytes={extracted_bytes} sha256={extracted_sha256} raw_sha384={raw_sha384} manifest_match={raw_matches}', flush=True)

    if failures:
        for failure in failures:
            print('FAIL ' + failure, file=sys.stderr)
        raise SystemExit(1)

    if args.update_manifest:
        for result in results:
            resource = by_component[result['component']]
            resource['extracted_sha256'] = result['extracted_sha256']
            resource['extracted_bytes'] = result['bytes']
            resource['raw_sha384'] = result['raw_sha384']
            resource['raw_sha384_matches_manifest'] = result['raw_sha384_matches_manifest']
            if result['raw_sha384_matches_manifest']:
                resource['status'] = 'verified-on-vm'
                resource['verification'] = 'BuildManifest SHA-384 of extracted bytes matched; SHA-256 computed and pinned'
            else:
                resource['status'] = 'verified-on-vm-aea-zip-crc'
                resource['zip_crc32_matches'] = True
                resource['verification'] = 'ZIP stored-member CRC32 matched; BuildManifest SHA-384 does not match raw AEA1/WKMS container bytes (not claimed as manifest match); SHA-256 computed and pinned'
        save_manifest(manifest_path, resources)
        print(f'updated {manifest_path}')
    if args.write_report:
        report = {
            'schema': 1, 'verified_at': time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()),
            'ipsw': {k: ipsw_cfg[k] for k in ('url', 'version', 'build', 'product', 'device_class', 'chip_id', 'board_id')},
            'digest_semantics': {
                'manifest_digest_sha384': '48-byte SHA-384 Digest of the extracted IPSW member bytes from BuildManifest.plist',
                'extracted_sha256': 'SHA-256 of the same extracted IPSW member bytes; pin used by unixnu.ipsw.Ipsw.extract() [ipsw.sha256]',
            },
            'verified': results,
        }
        out = repo / 'resources/fairlady-ipsw-verification.json'
        save_manifest(out, report)
        print(f'wrote {out}')
    print(json.dumps({'verified': [r['component'] for r in results], 'count': len(results)}, indent=2))


if __name__ == '__main__':
    main()
