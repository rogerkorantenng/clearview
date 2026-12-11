# Grab frames from QEMU's own VNC server (one VM's display only; no desktop capture).
# Minimal RFB 3.8 client: no auth, raw encoding, 32-bit BGRX. Each frame is written as a raw
# BGRA image to stdout (pipe it into ffmpeg) or, with --png DIR, one PNG per frame.
# A per-frame wall-clock timestamp (ms) goes to --times FILE, so the cut can show real time.
#   python3 -I tools/record/guest_grab.py 127.0.0.1 5946 --fps 10 --seconds 60 --times t.txt | \
#       ffmpeg -f rawvideo -pix_fmt bgra -s WxH -r 10 -i - out.mp4
import argparse, socket, struct, sys, time

ap = argparse.ArgumentParser()
ap.add_argument("host"); ap.add_argument("port", type=int)
ap.add_argument("--fps", type=float, default=10); ap.add_argument("--seconds", type=float, default=10)
ap.add_argument("--times"); ap.add_argument("--png"); ap.add_argument("--info", action="store_true")
a = ap.parse_args()

s = socket.create_connection((a.host, a.port))
def rx(n):
    b = bytearray()
    while len(b) < n:
        c = s.recv(n - len(b))
        if not c: raise EOFError
        b += c
    return bytes(b)
ver = rx(12); s.sendall(b"RFB 003.008\n")
n = rx(1)[0]; types = rx(n)
if 1 not in types: sys.exit("server wants auth: %r" % types)
s.sendall(b"\x01"); res = struct.unpack(">I", rx(4))[0]
if res: sys.exit("security failed")
s.sendall(b"\x01")  # shared
w, h = struct.unpack(">HH", rx(4)); rx(16); nl = struct.unpack(">I", rx(4))[0]; rx(nl)
if a.info:
    print(w, h); sys.exit(0)
# 32 bpp, depth 24, little endian, true colour, max 255, shifts R16 G8 B0 -> bytes B,G,R,X
s.sendall(struct.pack(">BxxxBBBBHHHBBBxxx", 0, 32, 24, 0, 1, 255, 255, 255, 16, 8, 0))
s.sendall(struct.pack(">BxHii", 2, 2, 0, -223))  # raw + DesktopSize (the guest display changes size on reboot)
W, H = w, h            # output size stays the first size; a different guest size is centred on black
fb = bytearray(w * h * 4)
def resize(nw, nh):
    global w, h, fb
    w, h = nw, nh; fb = bytearray(w * h * 4)
def frame_out():
    if (w, h) == (W, H): return fb
    o = bytearray(W * H * 4); cw, ch = min(w, W), min(h, H); ox, oy = (W - cw) // 2, (H - ch) // 2
    for r in range(ch):
        o[((oy + r) * W + ox) * 4:((oy + r) * W + ox + cw) * 4] = fb[r * w * 4:(r * w + cw) * 4]
    return o
def request(incr):
    s.sendall(struct.pack(">BBHHHH", 3, incr, 0, 0, w, h))
def read_update():
    t = rx(1)[0]
    if t == 0:
        rx(1); nr = struct.unpack(">H", rx(2))[0]
        for _ in range(nr):
            x, y, rw, rh, enc = struct.unpack(">HHHHi", rx(12))
            if enc == -223:  # DesktopSize
                resize(rw, rh); request(0); continue
            data = rx(rw * rh * 4)
            for row in range(rh):
                o = ((y + row) * w + x) * 4
                fb[o:o + rw * 4] = data[row * rw * 4:(row + 1) * rw * 4]
        return True
    if t == 1:
        rx(1); rx(2); nc = struct.unpack(">H", rx(2))[0]; rx(nc * 6)
    elif t == 2: pass
    elif t == 3:
        rx(3); ln = struct.unpack(">I", rx(4))[0]; rx(ln)
    return False

request(0)
while not read_update(): pass
tf = open(a.times, "w") if a.times else None
out = sys.stdout.buffer
period = 1.0 / a.fps; t0 = time.time(); k = 0
total = int(a.seconds * a.fps)
while k < total:
    due = t0 + k * period
    while time.time() < due:
        s.settimeout(max(0.001, due - time.time()))
        try:
            read_update()
        except socket.timeout:
            pass
        finally:
            s.settimeout(None)
    request(1)
    if a.png:
        import zlib
        img = frame_out(); w0, h0 = W, H
        raw = b"".join(b"\x00" + bytes(img[r * w0 * 4:(r + 1) * w0 * 4]) for r in range(h0))
        # BGRA -> write as is; convert to RGBA for PNG
        rgba = bytearray(raw)
        for i in range(1, len(rgba), w0 * 4 + 1):
            row = rgba[i:i + w0 * 4]; row[0::4], row[2::4] = row[2::4], row[0::4]; row[3::4] = b"\xff" * w0
            rgba[i:i + w0 * 4] = row
        def chunk(tag, d): return struct.pack(">I", len(d)) + tag + d + struct.pack(">I", zlib.crc32(tag + d) & 0xffffffff)
        png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w0, h0, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(bytes(rgba), 3)) + chunk(b"IEND", b"")
        open("%s/f%05d.png" % (a.png, k), "wb").write(png)
    else:
        out.write(frame_out())
    if tf: tf.write("%d %.3f\n" % (k, time.time())); tf.flush()
    k += 1
