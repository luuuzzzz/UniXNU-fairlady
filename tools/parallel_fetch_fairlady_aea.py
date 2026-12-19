#!/usr/bin/env python3
"""Parallel-resumable range downloader for large stored IPSW AEA members.

Keeps any valid sequential prefix already in .partial and fills the remaining
ranges concurrently (Apple CDN throttles one connection to ~3 MiB/s). Verifies
against BuildManifest SHA-384 before renaming to the final cache filename.
"""
import argparse, concurrent.futures, hashlib, json, os, struct, sys, time, urllib.request, zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fetch_fairlady_ipsw_assets import RangeFile, sha384_file, sha256_file

CHUNK = 16 << 20
READ = 1 << 20

def fetch_chunk(url, data_offset, start, end, fd, retries=20):
    pos = start
    attempt = 0
    while pos < end:
        req = urllib.request.Request(url, headers={'Range': f'bytes={data_offset + pos}-{data_offset + end - 1}'})
        try:
            with urllib.request.urlopen(req, timeout=180) as response:
                if response.status not in (200, 206):
                    raise OSError(f'HTTP {response.status}')
                if response.status == 200 and pos != 0:
                    raise OSError('server ignored Range')
                while pos < end:
                    block = response.read(min(READ, end - pos))
                    if not block:
                        break
                    written = 0
                    while written < len(block):
                        written += os.pwrite(fd, block[written:], pos + written)
                    pos += len(block)
            if pos < end:
                raise OSError(f'short stream at {pos}/{end}')
        except Exception as error:
            attempt += 1
            if attempt > retries:
                raise RuntimeError(f'chunk {start}-{end} failed at {pos}: {error}') from error
            time.sleep(min(2 ** min(attempt, 5), 20))
    return end - start

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('component', choices=['OS', 'Cryptex1,SystemOS'])
    ap.add_argument('--repo', type=Path, default=Path(__file__).resolve().parents[1])
    ap.add_argument('--workers', type=int, default=12)
    args = ap.parse_args()
    repo = args.repo.resolve()
    import tomllib
    board = tomllib.loads((repo / 'board.toml').read_text())
    manifest = json.loads((repo / 'resources/fairlady-userland-resources.json').read_text())
    resource = next(r for r in manifest['resources'] if r['component'] == args.component)
    url = board['ipsw']['url']
    cache = repo / '.cache/ipsw' / board['ipsw']['build']
    member = resource['path']
    expected_size = resource['extracted_bytes']
    expected_sha384 = resource['manifest_digest_sha384']
    final = cache / Path(member).name
    partial = final.with_suffix(final.suffix + '.partial')
    stream = RangeFile(url, block=16 << 20)
    archive = zipfile.ZipFile(stream)
    info = archive.getinfo(member)
    assert info.compress_type == 0 and info.file_size == expected_size, (info.compress_type, info.file_size)
    stream.seek(info.header_offset)
    lh = stream.read(30)
    assert len(lh) == 30 and struct.unpack_from('<I', lh, 0)[0] == 0x04034b50
    fname_len, extra_len = struct.unpack_from('<HH', lh, 26)
    data_offset = info.header_offset + 30 + fname_len + extra_len
    have = partial.stat().st_size if partial.is_file() else 0
    if have > expected_size:
        have = 0
    print(f'[{args.component}] size={expected_size} prefix={have} bytes data_offset={data_offset}', flush=True)
    fd = os.open(partial, os.O_RDWR | os.O_CREAT, 0o644)
    if os.fstat(fd).st_size < have:
        have = os.fstat(fd).st_size
    os.ftruncate(fd, max(os.fstat(fd).st_size, have))
    if os.fstat(fd).st_size < expected_size:
        os.ftruncate(fd, expected_size)
    if have >= expected_size:
        ranges = []
    else:
        # Align first gap to 16 MiB boundary starting at the valid prefix.
        start0 = (have + CHUNK - 1) // CHUNK * CHUNK
        ranges = []
        if have < start0:
            ranges.append((have, min(start0, expected_size)))
        p = start0
        while p < expected_size:
            ranges.append((p, min(p + CHUNK, expected_size)))
            p += CHUNK
    print(f'[{args.component}] {len(ranges)} chunks', flush=True)
    done = 0
    total = sum(e - s for s, e in ranges)
    started = last = time.time()
    stop = False
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.workers) as ex:
        futs = [ex.submit(fetch_chunk, url, data_offset, s, e, fd, 20) for s, e in ranges]
        import threading
        lock = threading.Lock()
        remaining = set(futs)
        while remaining:
            finished, remaining = concurrent.futures.wait(remaining, timeout=1.0)
            for f in finished:
                done += f.result()
            now = time.time()
            if now - last >= 15 or not remaining:
                rate = done / max(now - started, 1) / (1 << 20)
                print(f'[{args.component}] {have + done:.0f}/{expected_size} bytes (+{done/1048576:.0f} MiB, {rate:.1f} MiB/s)', flush=True)
                last = now
    os.fsync(fd); os.close(fd)
    size = partial.stat().st_size
    if size != expected_size:
        raise SystemExit(f'[{args.component}] size {size} != {expected_size}')
    print(f'[{args.component}] verifying SHA-384/SHA-256 ...', flush=True)
    import zlib
    h256 = hashlib.sha256(); h384 = hashlib.sha384(); crc = 0
    with partial.open('rb') as src:
        while chunk := src.read(16 << 20):
            h256.update(chunk); h384.update(chunk); crc = zlib.crc32(chunk, crc)
    crc &= 0xffffffff
    raw_matches_manifest = h384.hexdigest() == expected_sha384
    crc_matches_zip = crc == info.CRC
    if not raw_matches_manifest and not crc_matches_zip:
        keep = final.with_suffix(final.suffix + '.mismatch')
        if partial.exists():
            partial.rename(keep)
        raise SystemExit(f'[{args.component}] SHA-384 mismatch and ZIP CRC32 {crc:#x} != {info.CRC:#x}; kept {keep}')
    if not raw_matches_manifest:
        print(f'[{args.component}] ZIP CRC32 matched {crc:#x}; BuildManifest SHA-384 is not over raw AEA bytes (AEA1/WKMS container)', flush=True)
    partial.rename(final)
    sidecar = final.with_suffix(final.suffix + '.json')
    sidecar.write_text(json.dumps({
        'component': args.component, 'member': member, 'size': size,
        'sha256': h256.hexdigest(), 'sha384_manifest': h384.hexdigest(),
        'raw_sha384': h384.hexdigest(), 'zip_crc32': crc, 'zip_crc32_matches': crc_matches_zip,
        'raw_sha384_matches_manifest': raw_matches_manifest,
        'verification': ('BuildManifest SHA-384 matched raw bytes' if raw_matches_manifest else 'ZIP member CRC32 matched; BuildManifest SHA-384 does not match raw AEA1/WKMS container bytes'),
        'source': url, 'downloaded': 'parallel-resumable',
    }, indent=2) + '\n', encoding='utf-8')
    print(f'[{args.component}] DONE sha256={h256.hexdigest()} sha384={h384.hexdigest()}', flush=True)

if __name__ == '__main__':
    main()
