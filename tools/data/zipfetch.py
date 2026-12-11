"""Fetch single members out of a remote zip with HTTP range requests.

The Endoscapes and Cholec80 archives are 6.3 GB and 75 GB. We only need a
fraction of each, so we read the central directory once, cache it as JSON,
and pull individual members by byte range.

usage:
  python3 -I zipfetch.py index URL OUT.json
  (as a module) ZipIndex(URL, OUT.json).get(name) -> bytes
"""
import json
import os
import struct
import sys
import time
import urllib.request
import zlib


def _range(url, start, end, timeout=180):
    req = urllib.request.Request(url, headers={"Range": f"bytes={start}-{end}"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()


def _size(url):
    req = urllib.request.Request(url, method="HEAD")
    with urllib.request.urlopen(req, timeout=60) as r:
        return int(r.headers["Content-Length"])


def build_index(url):
    size = _size(url)
    tail = _range(url, max(0, size - 65536 - 22), size - 1)
    # zip64 end-of-central-directory locator, else plain EOCD
    eocd = tail.rfind(b"PK\x05\x06")
    if eocd < 0:
        raise RuntimeError("no end of central directory")
    loc = tail.rfind(b"PK\x06\x07")
    if loc >= 0:
        (z64_off,) = struct.unpack("<Q", tail[loc + 8:loc + 16])
        rec = _range(url, z64_off, z64_off + 55)
        cd_size, cd_off = struct.unpack("<QQ", rec[40:56])
    else:
        cd_size, cd_off = struct.unpack("<II", tail[eocd + 12:eocd + 20])
    cd = _range(url, cd_off, cd_off + cd_size - 1, timeout=600)
    out = {}
    p = 0
    while p + 46 <= len(cd) and cd[p:p + 4] == b"PK\x01\x02":
        method, = struct.unpack("<H", cd[p + 10:p + 12])
        csize, usize = struct.unpack("<II", cd[p + 20:p + 28])
        nlen, elen, clen = struct.unpack("<HHH", cd[p + 28:p + 34])
        off, = struct.unpack("<I", cd[p + 42:p + 46])
        name = cd[p + 46:p + 46 + nlen].decode("utf-8", "replace")
        extra = cd[p + 46 + nlen:p + 46 + nlen + elen]
        # zip64 extra field carries the real sizes/offset when they overflow 32 bits
        q = 0
        while q + 4 <= len(extra):
            hid, hlen = struct.unpack("<HH", extra[q:q + 4])
            if hid == 1:
                vals = extra[q + 4:q + 4 + hlen]
                k = 0
                if usize == 0xFFFFFFFF:
                    usize, = struct.unpack("<Q", vals[k:k + 8]); k += 8
                if csize == 0xFFFFFFFF:
                    csize, = struct.unpack("<Q", vals[k:k + 8]); k += 8
                if off == 0xFFFFFFFF:
                    off, = struct.unpack("<Q", vals[k:k + 8]); k += 8
            q += 4 + hlen
        out[name] = [off, csize, method, usize]
        p += 46 + nlen + elen + clen
    return out


class ZipIndex:
    def __init__(self, url, cache):
        self.url = url
        if os.path.exists(cache):
            with open(cache) as f:
                self.members = json.load(f)
        else:
            self.members = build_index(url)
            with open(cache, "w") as f:
                json.dump(self.members, f)

    def _local_header_len(self, off):
        h = _range(self.url, off, off + 29)
        nlen, elen = struct.unpack("<HH", h[26:30])
        return 30 + nlen + elen

    def get(self, name, tries=6):
        last = None
        for t in range(tries):
            try:
                return self._get(name)
            except Exception as e:  # network hiccups on a home link are normal
                last = e
                time.sleep(3 * (t + 1))
        raise last

    def _get(self, name):
        off, csize, method, usize = self.members[name]
        # One request: local header (30 + name + extra, extra guessed generously) plus data.
        slack = 30 + len(name.encode()) + 512
        blob = _range(self.url, off, off + slack + csize - 1, timeout=900)
        nlen, elen = struct.unpack("<HH", blob[26:30])
        hl = 30 + nlen + elen
        data = blob[hl:hl + csize]
        if len(data) < csize:
            data = _range(self.url, off + hl, off + hl + csize - 1, timeout=900)
        if method == 8:
            data = zlib.decompress(data, -15)
        elif method != 0:
            raise RuntimeError(f"unsupported zip method {method}")
        if len(data) != usize:
            raise RuntimeError(f"short read {name}: {len(data)} != {usize}")
        return data

    def stream_to(self, name, path, chunk=8 << 20):
        """Write a large member to disk in chunks, inflating on the fly."""
        off, csize, method, usize = self.members[name]
        hl = self._local_header_len(off)
        if method == 8:
            inflater = zlib.decompressobj(-15)
            done = 0
            tmp = path + ".part"
            with open(tmp, "wb") as f:
                while done < csize:
                    end = min(csize, done + chunk) - 1
                    for t in range(8):
                        try:
                            raw = _range(self.url, off + hl + done, off + hl + end)
                            break
                        except Exception:
                            time.sleep(3 * (t + 1))
                    else:
                        raise RuntimeError(f"range failed {name} @{done}")
                    f.write(inflater.decompress(raw))
                    done = end + 1
                f.write(inflater.flush())
            if os.path.getsize(tmp) != usize:
                raise RuntimeError(f"size mismatch {name}")
            os.replace(tmp, path)
            return
        start = off + hl
        tmp = path + ".part"
        done = os.path.getsize(tmp) if os.path.exists(tmp) else 0
        with open(tmp, "ab") as f:
            while done < csize:
                end = min(csize, done + chunk) - 1
                for t in range(8):
                    try:
                        f.write(_range(self.url, start + done, start + end))
                        break
                    except Exception:
                        time.sleep(3 * (t + 1))
                else:
                    raise RuntimeError(f"range failed {name} @{done}")
                done = end + 1
        os.replace(tmp, path)


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "index":
        idx = ZipIndex(sys.argv[2], sys.argv[3])
        print(len(idx.members), "members")
    else:
        print(__doc__)
