# Sparse extraction of the QNX 8.0 quick-start (QSTI) split archive from ~/qnx800/images/qemu.
# Reads the 3 parts as one stream with tarfile filter="data"; zero blocks become holes (48 GB disk, ~5 GB used).
#   python3 -I tools/qemu/vm/unpack_theatre_image.py <vmdir>/qsti
import tarfile, os, sys, io
parts = sorted(p for p in os.listdir(os.path.expanduser('~/qnx800/images/qemu')) if '.tar.gz.' in p)
base = os.path.expanduser('~/qnx800/images/qemu')
class Cat(io.RawIOBase):
    def __init__(s): s.fs=[open(os.path.join(base,p),'rb') for p in parts]; s.i=0
    def readable(s): return True
    def readinto(s,b):
        while s.i < len(s.fs):
            n = s.fs[s.i].readinto(b)
            if n: return n
            s.i += 1
        return 0
dest = sys.argv[1]
CH = 1<<20
with tarfile.open(fileobj=io.BufferedReader(Cat(), 1<<20), mode='r|gz') as tf:
    for m in tf:
        m2 = tarfile.data_filter(m, dest)
        if m2 is None: continue
        path = os.path.join(dest, m2.name)
        if m2.isdir(): os.makedirs(path, exist_ok=True); continue
        if not m2.isfile():
            tf.extract(m2, dest, filter='data'); continue
        os.makedirs(os.path.dirname(path), exist_ok=True)
        src = tf.extractfile(m2); zero = bytes(CH)
        with open(path, 'wb') as out:
            while True:
                b = src.read(CH)
                if not b: break
                if b == zero[:len(b)]: out.seek(len(b), 1)
                else: out.write(b)
            out.truncate()
        os.chmod(path, m2.mode & 0o755 | 0o600)
        print(m2.name, m2.size, flush=True)
print("DONE")
