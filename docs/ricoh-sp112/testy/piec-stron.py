# Proba braku papieru: 5 ponumerowanych stron A4, 600 dpi, z rzadkim szumem
# (zle sie kompresuje, wiec zapelnia pamiec drukarki). RICOH=adres; "plik NAZWA" zapisuje dokument zamiast wysylac; STRON=ile (1-9), GESTOSC=kropek w wierszu (1200: okolo 2 MB na strone w pamieci drukarki).
import os, random, socket, struct, sys, time
W, H, DPI = 4961, 7016, 600
R = random.Random(5); GESTOSC = int(os.environ.get('GESTOSC', 230)); N = int(os.environ.get('STRON', 5))
def run(n, v): return b''.join(bytes([min(n - i, 128) - 1, v]) for i in range(0, n, 128))
def row(spans):     # spans: czarne odcinki (od, do)
    out, x = b'\0', 0
    for a, b in spans:
        out += run(a - x, 255) + run(b - a, 0); x = b
    return out + b'\x80'
def noise():
    return row([(x, x + 1) for x in sorted(R.sample(range(150, W - 150, 2 if GESTOSC < 500 else 1), GESTOSC))])
ROWS = [noise() for _ in range(400)]
SEG = {6: 'afgedc', 7: 'abc', 8: 'abcdefg', 9: 'abcdfg', 1: 'bc', 2: 'abged', 3: 'abgcd', 4: 'fgbc', 5: 'afgcd'}
def digit(n, y):    # siedmiosegmentowa, 900 x 1600 punktow
    s, x0, t, on = SEG[n], (W - 900) // 2, 160, []
    for name, top in (('a', 0), ('g', 720), ('d', 1440)):
        if top <= y < top + t and name in s: return row([(x0, x0 + 900)])
    left, right = ('f', 'b') if y < 800 else ('e', 'c')
    if left in s: on.append((x0, x0 + t))
    if right in s: on.append((x0 + 900 - t, x0 + 900))
    return row(on)
doc = [b'UNIRAST\0' + struct.pack('>I', N)]
for n in range(1, N + 1):
    doc.append(bytes([8, 0, 1, 4]) + b'\0' * 8 + struct.pack('>III', W, H, DPI) + b'\0' * 8)
    for y in range(H):
        doc.append(digit(n, y - 400) if 400 <= y < 2000 else R.choice(ROWS) if 2200 <= y < H - 200 else b'\0\x80')
doc = b''.join(doc)
print('dokument %d KB' % (len(doc) // 1024), flush=True)
if sys.argv[1:2] == ['plik']: open(sys.argv[2], 'wb').write(doc); sys.exit()
def attr(t, n, v): return bytes([t]) + struct.pack('>H', len(n)) + n + struct.pack('>H', len(v)) + v
host = os.environ['RICOH']
req = b'\x02\x00' + struct.pack('>HI', 2, 1) + b'\x01' + attr(0x47, b'attributes-charset', b'utf-8') + attr(0x48, b'attributes-natural-language', b'en') + \
    attr(0x45, b'printer-uri', b'ipp://%s/ipp/print' % host.encode()) + attr(0x42, b'job-name', b'%d stron' % N) + attr(0x49, b'document-format', b'image/urf') + b'\x03'
s = socket.create_connection((host, 631), 10); s.settimeout(1800); t = time.time()
s.sendall(b'POST /ipp/print HTTP/1.1\r\nHost: %s\r\nContent-Type: application/ipp\r\nContent-Length: %d\r\nConnection: close\r\n\r\n' % (host.encode(), len(req) + len(doc)) + req)
s.sendall(doc); print('%s wyslane po %.0f s' % (time.strftime('%H:%M:%S'), time.time() - t), flush=True)
r = b''
while (k := s.recv(4096)): r += k
b = r.split(b'\r\n\r\n', 1)[1]
print('%s odpowiedz IPP 0x%04x po %.0f s' % (time.strftime('%H:%M:%S'), struct.unpack('>H', b[2:4])[0], time.time() - t), flush=True)
