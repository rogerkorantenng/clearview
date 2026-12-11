# Log in on the serial console as qnxuser/qnxuser (stock QSTI account) and append a public key
# to qnxuser's authorized_keys; with --root also to root's (via the stock sudo, before lockdown).
#   python3 -I tools/qemu/vm/install-key.py <vmdir>/serial.sock ~/theatre-vm/theatre.key.pub [--root]
import socket, sys, time
sock, pub = sys.argv[1], open(sys.argv[2]).read().strip()
s = socket.socket(socket.AF_UNIX); s.connect(sock); s.settimeout(0.5)
def rd(t):
    end = time.time() + t; out = b''
    while time.time() < end:
        try: out += s.recv(65536)
        except socket.timeout: pass
    return out.decode(errors='replace')
def send(x, t=2):
    s.sendall(x.encode() + b'\r'); return rd(t)
out = send('', 2)
if 'login:' in out or 'ogin' in out:
    send('qnxuser', 2); out = send('qnxuser', 4)
cmds = ['mkdir -p ~/.ssh && chmod 700 ~/.ssh',
        "echo '%s' >> ~/.ssh/authorized_keys && chmod 600 ~/.ssh/authorized_keys" % pub]
if '--root' in sys.argv:
    cmds.append("echo qnxuser | sudo -S -p '' sh -c \"mkdir -p /data/home/root/.ssh && echo '%s' >> /data/home/root/.ssh/authorized_keys && chmod 700 /data/home/root/.ssh && chmod 600 /data/home/root/.ssh/authorized_keys\"" % pub)
for c in cmds: print(send(c, 3)[-300:])
print(send('exit', 1)[-100:])
