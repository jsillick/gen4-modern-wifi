# SPDX-License-Identifier: GPL-3.0-or-later
"""SSL 3.0 with RSA and RC4, the way the DS talks to Nintendo's servers. Only for tests: with keys made up here, and not secure."""
import hashlib, os, random, struct

def is_prime(n):
    if any(n % p == 0 for p in (2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37)): return False
    d, s = n - 1, 0
    while d % 2 == 0: d //= 2; s += 1
    for a in (2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37):
        x = pow(a, d, n)
        if x in (1, n - 1): continue
        if not any((x := x * x % n) == n - 1 for _ in range(s - 1)): return False
    return True

class Key:
    """RSA with 1024 bits, a new one each time."""
    def __init__(self):
        rand = random.SystemRandom(); e = self.e = 65537; primes = []
        while len(primes) < 2:
            p = rand.getrandbits(512) | 3 << 510 | 1
            if p % e != 1 and is_prime(p): primes.append(p)
        p, q = primes; self.n = p * q; self.d = pow(e, -1, (p - 1) * (q - 1))
    def raw(self, data): return pow(int.from_bytes(data, 'big'), self.d, self.n).to_bytes(128, 'big')
    def modulus(self): return self.n.to_bytes(128, 'big')

# ---- Certificates ----
def der(tag, *parts):
    data = b''.join(parts); n = len(data)
    size = bytes([n]) if n < 128 else (lambda b: bytes([0x80 | len(b)]) + b)(n.to_bytes((n.bit_length() + 7) // 8, 'big'))
    return bytes([tag]) + size + data
def number(n): return der(2, n.to_bytes(n.bit_length() // 8 + 1, 'big'))
def seq(*parts): return der(0x30, *parts)
RSA, SHA1_RSA = (bytes.fromhex('06092a864886f70d0101' + x) for x in ('01', '05'))
def name(**parts):
    ids = {'C': '0603550406', 'ST': '0603550408', 'O': '060355040a', 'OU': '060355040b', 'CN': '0603550403', 'mail': '06092a864886f70d010901'}
    return seq(*(der(0x31, seq(bytes.fromhex(ids[k]), der(0x16 if k == 'mail' else 0x13, v.encode()))) for k, v in parts.items()))
CA_NAME = dict(C='US', ST='Washington', O='Nintendo of America Inc', OU='NOA', CN='Nintendo CA', mail='ca@noa.nintendo.com') # The name that the game looks for.
def certificate(host, key, ca):
    algorithm = seq(SHA1_RSA, der(5))
    body = seq(der(0xA0, number(2)), number(1), algorithm, name(**CA_NAME), seq(der(0x17, b'050101000000Z'), der(0x17, b'491231235959Z')),
               name(C='US', ST='Washington', O='Test', CN=host),
               seq(seq(RSA, der(5)), der(3, b'\0', seq(number(key.n), number(key.e)))))
    digest = seq(seq(bytes.fromhex('06052b0e03021a'), der(5)), der(4, hashlib.sha1(body).digest()))
    padded = b'\0\1' + b'\xff' * (125 - len(digest)) + b'\0' + digest
    return seq(body, algorithm, der(3, b'\0', ca.raw(padded)))

# ---- The connection ----
class Rc4:
    def __init__(self, key):
        s = self.s = list(range(256)); j = 0; self.i = self.j = 0
        for i in range(256): j = (j + s[i] + key[i % len(key)]) & 255; s[i], s[j] = s[j], s[i]
    def __call__(self, data):
        s, i, j, out = self.s, self.i, self.j, bytearray(data)
        for k, v in enumerate(out):
            i = (i + 1) & 255; a = s[i]; j = (j + a) & 255; b = s[j]; s[i] = b; s[j] = a; out[k] = v ^ s[(a + b) & 255]
        self.i, self.j = i, j; return bytes(out)
def md5(*d): return hashlib.md5(b''.join(d)).digest()
def sha(*d): return hashlib.sha1(b''.join(d)).digest()
def derive(secret, a, b, size): return b''.join(md5(secret, sha(bytes([65 + i]) * (i + 1), secret, a, b)) for i in range((size + 15) // 16))[:size]
class Side:
    """Encryption and check sum of one direction."""
    def __init__(self, hash_, secret, key): self.hash, self.secret, self.pad, self.count, self.rc4 = hash_, secret, 48 if hash_ is md5 else 40, 0, Rc4(key)
    def mac(self, kind, data):
        r = self.hash(self.secret, b'\x5c' * self.pad, self.hash(self.secret, b'\x36' * self.pad, struct.pack('>QBH', self.count, kind, len(data)), data))
        self.count += 1; return r
class SslError(Exception): pass

class Ssl3:
    """Server side on a connected socket. Has recv() and sendall() like it."""
    SUITES = {5: sha, 4: md5}
    def __init__(self, sock, host_certificate, key):
        self.sock, self.key, self.reader, self.writer, self.seen, self.rest = sock, key, None, None, b'', b''
        hello = self.handshake(1); client = hello[2:34]; p = 35 + hello[34]; n = int.from_bytes(hello[p:p + 2], 'big')
        offered = [int.from_bytes(hello[i:i + 2], 'big') for i in range(p + 2, p + 2 + n, 2)]
        suite = next((s for s in self.SUITES if s in offered), None)
        if suite is None: raise SslError(f'no known cipher in {offered}')
        self.info = f'SSL {hello[0]}.{hello[1]}, cipher {suite}'
        server = os.urandom(32); u24 = lambda b: len(b).to_bytes(3, 'big') + b
        self.send(22, self.message(2, b'\3\0' + server + b'\0' + struct.pack('>HB', suite, 0)) + self.message(11, u24(u24(host_certificate))) + self.message(14, b''))
        plain = key.raw(self.handshake(16)[-128:])
        if plain[:2] != b'\0\2': raise SslError('the key from the game is wrong')
        master = derive(plain[-48:], client, server, 48); hash_ = self.SUITES[suite]; h = len(hash_())
        block = derive(master, server, client, 2 * h + 32)
        def finished(who): return b''.join(f(master, b'\x5c' * pad, f(self.seen, who, master, b'\x36' * pad)) for f, pad in ((md5, 48), (sha, 40)))
        if self.record()[0] != 20: raise SslError('no change of the cipher')
        self.reader = Side(hash_, block[:h], block[2 * h:2 * h + 16]); expected = finished(b'CLNT')
        if self.handshake(20) != expected: raise SslError('check of the handshake')
        self.send(20, b'\1'); self.writer = Side(hash_, block[h:2 * h], block[2 * h + 16:2 * h + 32])
        self.send(22, self.message(20, finished(b'SRVR')))
    def read(self, n):
        data = b''
        while len(data) < n:
            part = self.sock.recv(n - len(data))
            if not part: raise EOFError
            data += part
        return data
    def record(self):
        kind, version, size = struct.unpack('>BHH', self.read(5)); data = self.read(size)
        if version >> 8 != 3: raise SslError(f'not SSL 3: {kind} {version:x}')
        if self.reader:
            data = self.reader.rc4(data); n = len(self.reader.hash()); data, mac = data[:-n], data[-n:]
            if self.reader.mac(kind, data) != mac: raise SslError('check sum')
        if kind == 21:
            if data == b'\1\0': raise EOFError
            raise SslError(f'alert {data.hex()} from the game')
        return kind, data
    def message(self, kind, data): m = bytes([kind]) + len(data).to_bytes(3, 'big') + data; self.seen += m; return m
    def handshake(self, kind):
        while len(self.rest) < 4 or len(self.rest) < 4 + int.from_bytes(self.rest[1:4], 'big'):
            k, data = self.record()
            if k != 22: raise SslError(f'record {k} in the handshake')
            self.rest += data
        n = 4 + int.from_bytes(self.rest[1:4], 'big'); m, self.rest = self.rest[:n], self.rest[n:]
        if m[0] != kind: raise SslError(f'message {m[0]} instead of {kind}')
        self.seen += m; return m[4:]
    def send(self, kind, data):
        if self.writer: data = self.writer.rc4(data + self.writer.mac(kind, data))
        self.sock.sendall(struct.pack('>BHH', kind, 0x300, len(data)) + data)
    def recv(self, _=0):
        while True:
            try: kind, data = self.record()
            except EOFError: return b''
            if kind == 23 and data: return data
    def sendall(self, data):
        for i in range(0, len(data), 1024): self.send(23, data[i:i + 1024])
    def close(self): self.send(21, b'\1\0')
