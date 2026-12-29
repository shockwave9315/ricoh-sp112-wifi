# Limits of the print server: usage limits_test.py <port> [status file] [server log]
# The server: airprint_host built with -DPAGE_WAIT_S=5 -DDRAIN_WAIT_S=3 -DDRAIN_MAX_S=20, started in host/ with
# PRINTER_DRIVER=ricoh-sp112 AIRPRINT_HOST_CLOSE_MS=700 PRINTER_DATA_FILE=<status file>
import glob, http.client, json, os, re, socket, struct, subprocess, sys, time
port = int(sys.argv[1])
def attr(tag, name, v): return bytes([tag]) + struct.pack('>H', len(name)) + name + struct.pack('>H', len(v)) + v
def ipp(op, *more):
    return b'\x02\x00' + struct.pack('>HI', op, 1) + b'\x01' + attr(0x47, b'attributes-charset', b'utf-8') + attr(0x48, b'attributes-natural-language', b'en') + attr(0x45, b'printer-uri', b'ipp://localhost/ipp/print') + attr(0x42, b'requesting-user-name', b'test') + b''.join(more) + b'\x03'
def urf(w, h, dpi, lines=None, says=1):
    d = b'UNIRAST\0' + struct.pack('>I', says) + bytes([8, 0, 1, 4]) + b'\0' * 8 + struct.pack('>III', w, h, dpi) + b'\0' * 8
    n = h if lines is None else lines
    return d + b'\x00\x80' * n
def black(w, h, x, y, bw=960, bh=256, dpi=600):
    # a white page with a black rectangle at x, y (whole groups of 128 pixels)
    def run(n, v): return b''.join(bytes([min(n - i, 128) - 1, v]) for i in range(0, n, 128))
    row = (run(x, 255) if x else b'') + run(bw, 0) + (b'\x80' if x + bw < w else b'')
    return urf(w, h, dpi, 0) + b'\x00\x80' * y + (b'\x00' + row) * bh + b'\x00\x80' * (h - y - bh)
def printed():
    d = open(max(glob.glob('out/job-*.prn'), key=os.path.getmtime), 'rb').read()
    return re.findall(rb'SET PAPER=(\w+)', d), [int(n) for n in re.findall(rb'DOTCOUNT=(\d+)', d)]
def job(doc, timeout=60):
    c = http.client.HTTPConnection('localhost', port, timeout=timeout)
    c.request('POST', '/ipp/print', ipp(2, attr(0x49, b'document-format', b'image/urf')) + doc, {'Content-Type': 'application/ipp'})
    r = c.getresponse(); b = r.read(); c.close()
    return struct.unpack('>H', b[2:4])[0]
fails = 0
def check(what, ok, got):
    global fails; fails += not ok
    print(('ok   ' if ok else 'FAIL ') + what + ': ' + str(got))
PAGE = 4961 * 7016 // 20        # dots at 5 %
def state():
    c = http.client.HTTPConnection('localhost', port, timeout=20); c.request('GET', '/api/state'); r = json.loads(c.getresponse().read()); c.close()
    return r['printers'][0]
def toner(body, head={'X-WebDAV': '1'}, method='POST'):
    c = http.client.HTTPConnection('localhost', port, timeout=20); c.request(method, '/api/toner', body, head); r = c.getresponse(); r.read(); c.close()
    return r.status
t0 = state()['toner']; check('the toner count starts at nothing', (t0['known'], t0['pages'], t0['used'], t0['capacity']) == (False, 0, 0, 1200) and 'last' not in t0, t0)
A = black(4961, 7016, 0, 0, 4864, 6000); s = job(A); n = 4864 * 6000; time.sleep(2.2); p = state(); t = p['toner']
check('a page counts its dots', s == 0 and t['pages'] == 1 and abs(t['used'] - n / PAGE) < .1 and p['supplies'][0]['level'] == -2, (t, p['supplies'][0]['level']))
s = job(urf(4961, 7016, 600, says=2) + urf(7016, 4961, 600)[12:]); s2 = job(A[:9000]); time.sleep(2.2); check('only pages that were printed count', state()['toner']['pages'] == 2, (hex(s), hex(s2), state()['toner']))
for what, r in (('no header', toner('0 new 1200', {})), ('GET', toner('0 new 1200', method='GET')), ('too few pages', toner('0 new 99')), ('too many', toner('0 new 20001')), ('nonsense', toner('0 new 1200x')), ('another word', toner('0 old 1200')), ('no such printer', toner('5 new 1200')), ('negative', toner('-1 new 1200')), ('empty', toner('')), ('long', toner('0 new ' + '1' * 60))): check('toner request refused: ' + what, r in (400, 404), r)
check('and nothing changed', state()['toner'] == {**t, 'pages': 2}, state()['toner'])
r = toner('0 new 100'); p = state(); check('a new cartridge: from zero, the old one is remembered', r == 200 and p['toner']['known'] and p['toner']['used'] == 0 and p['toner']['last']['pages'] == 2 and not p['toner']['last']['known'] and p['supplies'][0]['level'] == 100, (p['toner'], p['supplies']))
toner('0 new 100'); check('pressed twice: the old one stays', state()['toner'].get('last', {}).get('pages') == 2, state()['toner'])
s = job(A); time.sleep(2.2); p = state(); check('what is left is estimated', p['toner']['estimated'] and p['supplies'][0]['level'] == 100 - int(n / PAGE), p['supplies'])
toner('0 capacity 200'); p = state(); check('another capacity', p['supplies'][0]['level'] == 100 - int(n / PAGE) * 100 // 200 and p['toner']['pages'] == 1, p['supplies'])
s = job(urf(4960, 7016, 600)); check('A4', s == 0, hex(s))
s = job(urf(5100, 6600, 600)); check('Letter', s == 0, hex(s))
s = job(urf(5050, 7100, 600)); check('4 mm over A4', s == 0, hex(s))
s = job(urf(5100, 7300, 600)); check('12 mm over A4', s == 0x411, hex(s))
s = job(urf(2480, 3508, 300)); check('A4 at 300 dpi', s == 0, hex(s))
for name, w, h in (('A4', 4961, 7016), ('LETTER', 5100, 6600)):
    for x, y in ((0, 0), (w - 960, 0), (0, h - 256), (w - 960, h - 256)):
        s = job(black(w, h, x, y)); got = printed()
        check('%s, black in the corner %d, %d: every dot is there' % (name, x, y), s == 0 and got == ([name.encode()], [960 * 256]), (hex(s), got))
for x in (1500, 5500):
    s = job(black(7016, 4960, x, 500)); check('A4 on its side, black at %d: refused, nothing printed' % x, s == 0x411 and printed()[1] == [], (hex(s), printed()))
s = job(urf(4961, 7016, 600, says=2) + urf(7016, 4961, 600)[12:]); check('a second page on its side: refused', s == 0x411 and len(printed()[1]) == 1, (hex(s), printed()))
s = job(urf(4961, 7016, 600, says=2) + urf(5100, 6600, 600)[12:]); check('a Letter page in an A4 job', s == 0 and len(printed()[1]) == 2, (hex(s), printed()))
P = urf(4960, 7016, 600)
for says, want in ((2, 0x411), (0, 0), (0xffffffff, 0)):
    s = job(urf(4960, 7016, 600, says=says)); check('one page, %d declared' % says, s == want, hex(s))
s = job(urf(4960, 7016, 600, says=2) + P[12:]); check('two pages, 2 declared', s == 0, hex(s))
s = job(urf(4960, 7016, 600, says=1) + P[12:]); check('two pages, 1 declared', s == 0x411, hex(s))
s = job(urf(4960, 7016, 600, says=0) + P[12:]); check('two pages, 0 declared', s == 0, hex(s))
s = job(urf(20000, 100, 600)); check('20000 pixels wide', s >= 0x400, hex(s))
s = job(urf(4960, 30000, 600, 50)); check('30000 lines high', s >= 0x400, hex(s))
s = job(urf(4960, 7016, 150)); check('150 dpi', s >= 0x400, hex(s))
def raw_job(head):
    k = socket.create_connection(('localhost', port)); k.sendall(head); return k
def closed_after(k, limit, data):
    t = time.time(); i = 0; k.settimeout(0.5)
    while time.time() - t < limit:
        try:
            k.sendall(data(i)); i += 1; k.recv(4096); return time.time() - t
        except socket.timeout: pass
        except OSError: return time.time() - t
# the size of a chunk that never ends
b = ipp(2, attr(0x49, b'document-format', b'image/urf')) + urf(4960, 7016, 600)[:60]
CH = b'POST /ipp/print HTTP/1.1\r\nHost: x\r\nContent-Type: application/ipp\r\nTransfer-Encoding: chunked\r\n\r\n%x\r\n%s\r\n' % (len(b), b)
g = closed_after(raw_job(CH), 15, lambda i: b'0'); check('an endless chunk size is dropped after ~5 s', g is not None and 4 < g < 9, g and round(g, 1))
s = job(urf(4960, 7016, 600)); check('the next job prints', s == 0, hex(s))
b0 = b; d2 = urf(4960, 7016, 600, says=2); b = ipp(2, attr(0x49, b'document-format', b'image/urf')) + d2
CH2 = CH[:CH.index(b'\r\n\r\n') + 4] + b'%x\r\n%s\r\n' % (len(b), b)
g = closed_after(raw_job(CH2), 15, lambda i: b'0'); check('nor does a second page wait for ever', g is not None and 4 < g < 9, g and round(g, 1))
# Cancel-Job reaches a client that trickles
k = raw_job(CH); k.sendall(b'0'); time.sleep(.5)
c = http.client.HTTPConnection('localhost', port, timeout=20); c.request('POST', '/ipp/print', ipp(0x0a, attr(0x42, b'which-jobs', b'not-completed')), {'Content-Type': 'application/ipp'}); r = c.getresponse().read()
q = r.index(b'job-id') + 6; jid = r[q + 2:q + 6]
c.request('POST', '/ipp/print', ipp(8, attr(0x21, b'job-id', jid)), {'Content-Type': 'application/ipp'}); r = c.getresponse().read(); check('Cancel-Job', r[2:4] == b'\0\0', r[2:4].hex()); c.close()
t = time.time(); k.sendall(b'0'); time.sleep(1.5); s = job(urf(4960, 7016, 600)); check('and the printer is free at once', s == 0 and time.time() - t < 4, (hex(s), round(time.time() - t, 1))); k.close()
# a client that sends a byte or two a second: never quiet for 15 s
k = socket.create_connection(('localhost', port)); doc = urf(4960, 7016, 600); body = ipp(2, attr(0x49, b'document-format', b'image/urf'))
k.sendall(b'POST /ipp/print HTTP/1.1\r\nHost: x\r\nContent-Type: application/ipp\r\nContent-Length: %d\r\n\r\n' % (len(body) + len(doc)) + body + doc[:60])
t = time.time(); i = 60; closed = None
time.sleep(1); s = job(urf(4960, 7016, 600)); check('a second job meanwhile is refused as busy', s == 0x507, hex(s))
k.settimeout(0.5)
while time.time() - t < 25 and closed is None:
    try:
        k.sendall(doc[i:i + 2]); i += 2
        if not k.recv(4096): closed = time.time() - t
        else: closed = time.time() - t
    except socket.timeout: pass
    except OSError: closed = time.time() - t
check('the trickling job is dropped after ~5 s', closed is not None and 4 < closed < 9, closed and round(closed, 1))
k.close(); time.sleep(.5)
s = job(urf(4960, 7016, 600)); check('the next job prints', s == 0, hex(s))
# a canceled document that keeps trickling in: the connection is let go of too
doc = urf(4960, 7016, 600); body = ipp(2, attr(0x49, b'document-format', b'image/urf'))
k = raw_job(b'POST /ipp/print HTTP/1.1\r\nHost: x\r\nContent-Type: application/ipp\r\nContent-Length: %d\r\n\r\n' % (len(body) + len(doc)) + body + doc[:60])
time.sleep(.5)
def ask(op, *more):
    c = http.client.HTTPConnection('localhost', port, timeout=20); c.request('POST', '/ipp/print', ipp(op, *more), {'Content-Type': 'application/ipp'}); r = c.getresponse().read(); c.close(); return r
r = ask(0x0a, attr(0x42, b'which-jobs', b'not-completed')); q = r.index(b'job-id') + 6; ask(8, attr(0x21, b'job-id', r[q + 2:q + 6]))
g = closed_after(k, 15, lambda i: doc[60 + i:61 + i]); check('a canceled trickling job is let go of after ~3 s', g is not None and 2 < g < 7, g and round(g, 1)); k.close()
# ... but a client that keeps up is read to the end, and gets its answer
k = raw_job(b'POST /ipp/print HTTP/1.1\r\nHost: x\r\nContent-Type: application/ipp\r\nContent-Length: %d\r\n\r\n' % (len(body) + 600000) + body + b'x' * 1000)
for i in range(599): k.sendall(b'x' * 1000); time.sleep(.01)
k.settimeout(5); r = k.recv(4096); check('the rest of a refused document at 100 KB/s: read, answered', r.startswith(b'HTTP/1.1 200') and b'keep-alive' in r, r[:15]); k.close()
# much data, then a chunk size that never ends: DRAIN_MAX_S counts, not what the data earned
big = body + b'x' * 3000000
k = raw_job(b'POST /ipp/print HTTP/1.1\r\nHost: x\r\nContent-Type: application/ipp\r\nTransfer-Encoding: chunked\r\n\r\n%x\r\n' % len(big) + big + b'\r\n')
g = closed_after(k, 40, lambda i: b'0'); check('a refused document that slows down is dropped after 20 s in all', g is not None and 17 < g < 22, g and round(g, 1)); k.close()
# a job is printing until the printer is done with it
def jobs(): return [(j['state'], j.get('printing', False)) for j in json.load(__import__('urllib.request').request.urlopen('http://localhost:%d/api/state' % port))['printers'][0]['jobs']]
if len(sys.argv) > 2:
    def says(t): open(sys.argv[2] + '~', 'w').write(t); os.replace(sys.argv[2] + '~', sys.argv[2])
    for i in range(2): job(urf(4960, 7016, 600))    # nobody looks at the status in between
    says('CODE=100011;TONER=0;'); time.sleep(2.2)
    c = http.client.HTTPConnection('localhost', port, timeout=30); d = urf(4960, 7016, 600); b = ipp(2, attr(0x49, b'document-format', b'image/urf')) + d
    c.putrequest('POST', '/ipp/print'); c.putheader('Content-Length', str(len(b))); c.endheaders(); c.send(b[:-9]); time.sleep(.5)
    c.send(b[-9:]); time.sleep(.35); says('CODE=100013;TONER=0;FINISHING;')      # while the job is being closed (AIRPRINT_HOST_CLOSE_MS)
    c.getresponse().read(); c.close(); j = jobs()
    check('completed, still printing; the older ones are done', j[0] == ('completed', True) and not any(p for _, p in j[1:]), j)
    says('CODE=101015;TONER=0;FINISHING;'); s = job(urf(4960, 7016, 600)); check('two jobs wait for paper', [p for _, p in jobs()][:3] == [True, True, False], jobs()[:3])
    r = ask(5); q = r.index(b'job-id') + 6; ask(0x3b, attr(0x21, b'job-id', r[q + 2:q + 6]))      # Create-Job, Close-Job
    check('an empty job does not take their place', [p for _, p in jobs()][:4] == [False, True, True, False], jobs()[:4])
    says('CODE=100001;TONER=0;'); time.sleep(3.2); check('then done', not any(p for _, p in jobs()), jobs()[:3])
    def sure(): return [(j.get('printing', False), j.get('unconfirmed', False)) for j in json.load(__import__('urllib.request').request.urlopen('http://localhost:%d/api/state' % port))['printers'][0]['jobs']][:2]
    says('TONER=0;UNHEARD;'); time.sleep(2.2); job(urf(4960, 7016, 600)); check('no answer: not confirmed', sure() == [(True, True), (False, False)], sure())
    says('CODE=100013;FINISHING;'); time.sleep(3.2); check('an answer: printing', sure()[0] == (True, False), sure())
    says('LOST;'); time.sleep(3.2); a = sure(); says('CODE=100001;'); time.sleep(3.2); check('unplugged: never confirmed, also later', a[0] == (False, True) == sure()[0], (a, sure()))
if len(sys.argv) > 3:
    t = [float(x) for x in re.findall(r'([\d.]+) s ending the job', open(sys.argv[3], errors='replace').read())]
    check('the time to end a job is counted', len(t) > 5 and min(t) >= 0.7, (len(t), min(t or [0])))
def cups(doc): return subprocess.run(['./rastertoprinter', '1', 'u', 't', '1', ''], input=doc, capture_output=True, env={**os.environ, 'PRINTER_DRIVER': 'ricoh-sp112'}, timeout=60)
if os.path.exists('rastertoprinter'):
    L = urf(5100, 6600, 600, says=2)
    r = cups(L + black(4961, 7016, 0, 6700)[12:]); check('CUPS filter: A4 after Letter is refused, not cut off', r.returncode != 0 and r.stdout.count(b'SET PAPER=') == 1, (r.returncode, r.stdout.count(b'SET PAPER=')))
    A = urf(4961, 7016, 600, says=2)
    def pages(d): r = cups(d); return r.returncode != 0, r.stdout.count(b'SET PAPER='), r.stdout.count(b'EOJ')
    g = pages(A + urf(4961, 7016, 600)[12:]); check('CUPS filter: two pages', g[:2] == (False, 2), g)
    g = pages(A[:5000]); check('CUPS filter: a first page cut short is dropped', g[:2] == (True, 0), g)
    g = pages(A + urf(4961, 7016, 600)[12:5000]); check('CUPS filter: a second page cut short is dropped, the first one is ended', g[0] and g[1] == 1 and g[2] >= 1, g)
    r = cups(L + urf(2550, 3300, 300)[12:]); check('CUPS filter: another resolution is refused', r.returncode != 0, r.returncode)
    r = cups(L + black(5100, 6600, 4140, 6344)[12:]); check('CUPS filter: two Letter pages', r.returncode == 0 and b'DOTCOUNT=245760' in r.stdout, r.returncode)
r = subprocess.run(['./airprint_host', str(port)], capture_output=True, timeout=10); check('a server that cannot listen says so', r.returncode != 0 and r.returncode != -6, r.returncode)
sys.exit(fails)
