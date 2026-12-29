#!/usr/bin/env python3
"""The remote access with a password: src/remote_auth.c against tools/remote.py.

  remote_auth_test.py board <remote_auth.so> <port>   a stand-in board on the C code
  remote_auth_test.py client <port>                   remote.py and attacks against it
                                                      (needs the package cryptography)
Build the .so with mbedTLS 3.6 (PlatformIO's framework-espidf/components/mbedtls/mbedtls):
  gcc -shared -fPIC -Isrc -I$M/include -o remote_auth.so src/remote_auth.c $M/library/*.c
"""
import ctypes
import http.client
import http.server
import importlib.util
import os
import sys
import tempfile
import time

PASSWORD = "only-for-this-test-0123456789"
IMAGE = b"\xe9" + bytes(143 + 32) + bytes(range(32)) + os.urandom(3) * 40000     # sha at 32 + 144
LOG = "log: Zażółć gęślą jaźń\n".encode() * 3000


def board(lib, port):
    c = ctypes.CDLL(os.path.abspath(lib))
    c.remote_auth_check.restype = c.remote_auth_init.restype = c.remote_equal.restype = ctypes.c_bool
    c.remote_auth_check.argtypes = [ctypes.c_int64, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t,
                                    ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p]
    c.remote_auth_challenge.argtypes = [ctypes.c_int64, ctypes.c_char_p, ctypes.c_char_p]
    c.remote_stream_update.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t]
    assert not c.remote_auth_init(b"too short") and c.remote_auth_init(PASSWORD.encode())
    st = {"boot": 1, "sha": "00" * 8, "skip": 0, "image": b""}
    now = lambda: int(time.time() * 1e6) + st["skip"]

    class H(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, *a):
            pass

        def reply(self, code, data):
            self.send_response(code)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def let_in(self, method, size):
            nonce = ctypes.create_string_buffer(32)
            if c.remote_auth_check(now(), method, self.path.encode(), size, self.headers.get("X-Nonce", "").encode(),
                                   self.headers.get("X-Auth", "").encode(), nonce):
                return nonce
            self.close_connection = True
            self.reply(401, b"wrong password\n")

        def crypt(self, enc, kind, nonce, data, piece):
            s, tag = ctypes.create_string_buffer(4096), ctypes.create_string_buffer(16)
            assert c.remote_stream_begin(s, enc, kind, self.path.encode(), nonce) == 0
            out = b""
            for i in range(0, len(data), piece):
                d = data[i:i + piece]
                o = ctypes.create_string_buffer(len(d))
                assert c.remote_stream_update(s, d, o, len(d)) == 0
                out += o.raw
            assert c.remote_stream_end(s, tag) == 0
            return out, tag.raw

        def do_GET(self):
            if self.path == "/challenge":
                h = ctypes.create_string_buffer(33)
                c.remote_auth_challenge(now(), os.urandom(16), h)
                return self.reply(200, h.value)
            if self.path.startswith("/test/skip/"):
                st["skip"] += int(self.path.split("/")[-1]) * 1000000
                return self.reply(200, b"")
            nonce = self.let_in(b"GET", 0)
            if nonce:
                info = "elf_sha256 %s\nmode normal\npartition ota_0\nota_state valid\nboot_id %d\nsize %d\n" % (
                    st["sha"], st["boot"], len(st["image"]))
                out, tag = self.crypt(True, b"reply", nonce, LOG if self.path == "/log" else info.encode(), 211)
                self.reply(200, out + tag)

        def do_POST(self):
            n = int(self.headers["Content-Length"])
            nonce = self.let_in(b"POST", n)
            if not nonce:
                return
            data = self.rfile.read(n)
            out, tag = self.crypt(False, b"request", nonce, data[:-16], 4096)
            if not c.remote_equal(tag, data[-16:], 16):
                return self.reply(400, b"OTA failed: the image was changed on the way\n")
            st.update(boot=st["boot"] + 1, sha=out[176:184].hex(), image=out)
            self.reply(200, b"OK, rebooting into the new firmware\n")

    http.server.ThreadingHTTPServer(("127.0.0.1", port), H).serve_forever()


def client(port):
    os.environ["REMOTE_HTTP_PORT"] = str(port)
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../tools/remote.py")
    spec = importlib.util.spec_from_file_location("remote", path)
    r = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(r)
    conf = {"REMOTE_PASSWORD": PASSWORD, "MODE": "normal"}
    r.config_value = conf.get
    ip, n = "127.0.0.1", 0

    def raw(method, path, headers, body=None):
        k = http.client.HTTPConnection(ip, port, timeout=15)
        k.request(method, path, body=body, headers=headers)
        a = k.getresponse()
        return a.status, a.read()

    def check(what, ok):
        nonlocal n
        n += 1
        if not ok:
            sys.exit("FAIL: " + what)

    check("log", r.get(ip, "/log") == (200, LOG))
    check("info", r.info_dict(ip)[0]["mode"] == "normal")
    with tempfile.TemporaryDirectory() as d:
        f = os.path.join(d, "firmware.bin")
        open(f, "wb").write(IMAGE)
        r.cmd_upload(ip, type("A", (), {"image": f}))
    before = r.info_dict(ip)[0]
    check("the image arrived", before["elf_sha256"] == IMAGE[176:184].hex() and before["size"] == str(len(IMAGE)))

    check("no password", raw("GET", "/log", {})[0] == 401)
    s = r.Sealed(ip, "GET", "/log", 0)
    code, body = raw("GET", "/log", s.headers)
    check("the reply is not readable", code == 200 and b"log" not in body and s.open(body) == LOG)
    real, r.request = r.request, lambda *a, **k: (200, b"0" * 32)       # a false board repeats its nonce
    x, y = (r.Sealed(ip, "POST", "/ota", 0).seal(bytes(64))[:64] for _ in range(2))
    r.request = real
    check("a repeated nonce does not repeat the key", x != y)
    check("a request sent again", raw("GET", "/log", s.headers)[0] == 401)
    for name, at in (("a changed reply", 5), ("a changed tag", -1)):
        bad = bytearray(body)
        bad[at] ^= 1
        try:
            s.open(bytes(bad))
            check(name, False)
        except OSError:
            check(name, True)
    try:
        s.open(body[:1000])
        check("a short reply", False)
    except OSError:
        check("a short reply", True)
    check("one path's request on another", raw("GET", "/info", r.Sealed(ip, "GET", "/log", 0).headers)[0] == 401)
    s = r.Sealed(ip, "POST", "/ota", len(IMAGE) + 16)
    check("another size", raw("POST", "/ota", s.headers, s.seal(IMAGE)[:-1])[0] == 401)
    s = r.Sealed(ip, "POST", "/ota", len(IMAGE) + 16)
    data = bytearray(s.seal(IMAGE))
    check("the image is not readable", IMAGE[176:208] not in data)
    data[50000] ^= 1
    code, msg = raw("POST", "/ota", s.headers, bytes(data))
    check("a changed image", code == 400 and b"changed on the way" in msg)
    s = r.Sealed(ip, "GET", "/log", 0)
    raw("GET", "/test/skip/61", {})
    check("a nonce over a minute old", raw("GET", "/log", s.headers)[0] == 401)
    old = r.Sealed(ip, "GET", "/log", 0)
    for _ in range(4):
        raw("GET", "/challenge", {})
    check("a pushed out nonce", raw("GET", "/log", old.headers)[0] == 401)
    for h in ({"X-Nonce": "zz", "X-Auth": "0"}, {"X-Nonce": "0" * 32, "X-Auth": "0" * 64}, {"X-Nonce": "0" * 64, "X-Auth": "0" * 64}, {"X-Nonce": "0" * 5000}):
        check("nonsense", raw("GET", "/log", h)[0] == 401)
    conf["REMOTE_PASSWORD"] = PASSWORD + "x"
    check("wrong password", raw("GET", "/log", r.Sealed(ip, "GET", "/log", 0).headers)[0] == 401)
    conf["REMOTE_PASSWORD"] = PASSWORD
    check("nothing was installed meanwhile", r.info_dict(ip)[0] == before)
    print("remote_auth_test: %d checks passed" % n)


if __name__ == "__main__":
    board(sys.argv[2], int(sys.argv[3])) if sys.argv[1] == "board" else client(int(sys.argv[2]))
