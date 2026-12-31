# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Jake Sillick
# SPDX-FileCopyrightText: 2008-2012 Luigi Auriemma (the cipher in ListCipher, from enctypex_decoder.c, GPL-2.0-or-later)
"""What GameSpy's servers did for the games: profiles and friends (TCP 29900), hosts (UDP 27900), the list of hosts (TCP 28910)
and getting two consoles to talk to each other (UDP 27901). Only what the tests need, everything is kept in memory.
The protocols are known from dwc_network_server_emulator. ListCipher is a rewrite of Luigi Auriemma's enctypex_decoder, https://aluigi.org"""
import hashlib, os, random, re, socket, struct, threading, time

key_file = None # The game's own key for the list of hosts. The emulator writes it, from the game's memory.
lock = threading.RLock()
def text(*pairs): return ''.join(f'\\{k}\\{v}' for k, v in pairs).encode('latin1') + b'\\final\\'
def parse(message):
    p = message.decode('latin1').split('\\')[1:]
    return p[0], dict(zip(p[::2], p[1::2]))

# ---- Profiles and friends ----
class Player: # Of one game on one console, by its user ID and the ID the game made up for itself
    def __init__(self, profile, user, code):
        self.profile, self.user, self.nick = profile, user, base32(int(user)) + code; self.friends, self.asked = set(), set()
        self.online = None; self.status = ('0', 'Offline', ''); self.waiting = []; self.address = '0.0.0.0'
def base32(n): return ''.join('0123456789abcdefghijklmnopqrstuv'[n >> s & 31] for s in range(40, -1, -5))
players, logins = {}, {}
def player_of(user, code, address):
    with lock:
        key = user, code
        if key not in players: players[key] = Player(profile_of(address), user, code)
        return players[key]
def profile_of(address): return 1000 + int(address.split('.')[3]) # Always the same for a console, so the tests know the friend codes.
def friend_code(profile, game):
    crc = 0
    for v in struct.pack('<I', profile) + game.encode()[::-1]:
        for bit in range(7, -1, -1): crc = (crc << 1 ^ (7 if (crc >> 7 ^ v >> bit) & 1 else 0)) & 255
    return '%012d' % ((crc & 127) << 32 | profile)
def by_profile(n): return next((p for p in players.values() if p.profile == int(n)), None)

class Session:
    def __init__(self, sock, who, log):
        self.sock, self.who, self.log, self.player = sock, who, log, None; self.key = random.randrange(1, 1 << 30)
        self.challenge = ''.join(random.choices('ABCDEFGHIJKLMNOPQRSTUVWXYZ', k=10))
    def send(self, *pairs):
        self.log(self.who, 'profile <-', pairs)
        try: self.sock.sendall(text(*pairs))
        except OSError: pass
    def run(self):
        self.send(('lc', 1), ('challenge', self.challenge), ('id', 1)); data = b''
        try:
            while part := self.sock.recv(4096):
                data += part
                while b'\\final\\' in data:
                    message, data = data.split(b'\\final\\', 1); command, q = parse(message); self.log(self.who, 'profile ->', command, q)
                    with lock:
                        if command == 'logout': return
                        getattr(self, 'on_' + command, lambda q: self.log(self.who, 'unknown command', command))(q)
        finally:
            with lock:
                p = self.player
                if p and p.online is self: p.online = None; p.status = ('0', 'Offline', ''); self.tell_friends()
    def on_login(self, q):
        login = logins.get(q['authtoken'])
        if login is None: self.send(('error', ''), ('err', 266), ('fatal', ''), ('errmsg', 'Unknown token.'), ('id', q['id'])); return
        half = hashlib.md5(login['challenge'].encode()).hexdigest()
        proof = lambda a, b: hashlib.md5((half + ' ' * 48 + q['authtoken'] + a + b + half).encode('latin1')).hexdigest()
        if q['response'] != proof(q['challenge'], self.challenge): self.send(('error', ''), ('err', 256), ('fatal', ''), ('errmsg', 'Wrong response.'), ('id', q['id'])); return
        p = self.player = player_of(login['userid'], login['gsbrcd'], self.who.split(':')[0]); p.online = self; p.address = self.who.split(':')[0]
        self.send(('lc', 2), ('sesskey', self.key), ('proof', proof(self.challenge, q['challenge'])), ('userid', p.user), ('profileid', p.profile),
                  ('uniquenick', p.nick), ('lt', 'TESTTESTTESTTESTTESTTE__'), ('id', q['id']))
        self.log(self.who, 'friend code', friend_code(p.profile, login['gsbrcd'][:4]))
        for m in p.waiting: self.send(*m)
        p.waiting = []
        for f in p.friends: self.show(f)
    def on_getprofile(self, q):
        p = by_profile(q['profileid'])
        if p is None: self.send(('error', ''), ('err', 0), ('errmsg', 'Unknown profile.'), ('id', q['id'])); return
        extra = [(k, getattr(p, k)) for k in ('firstname', 'lastname') if hasattr(p, k)]
        self.send(('pi', ''), ('profileid', p.profile), ('nick', p.nick), ('userid', p.user), ('email', p.nick + '@nds'), ('sig', os.urandom(16).hex()),
                  ('uniquenick', p.nick), ('pid', 11), *extra, ('lon', '0.000000'), ('lat', '0.000000'), ('loc', ''), ('id', q['id']))
    def on_updatepro(self, q):
        for k in ('firstname', 'lastname'):
            if k in q: setattr(self.player, k, q[k])
    def on_ka(self, q): self.send(('ka', ''))
    def on_status(self, q):
        self.player.status = (q['status'], q.get('statstring', ''), q.get('locstring', '')); self.tell_friends()
    def on_addbuddy(self, q):
        me = self.player; me.asked.add(int(q['newprofileid'])); other = by_profile(q['newprofileid']) # None if it never logged in so far.
        if other is None or other is me or me.profile not in other.asked: return # It works when both have registered each other.
        me.friends.add(other); other.friends.add(me)
        for a, b in ((me, other), (other, me)):
            if not a.online: continue
            a.online.send(('bm', 4), ('f', b.profile), ('msg', ''))
            a.online.send(('bm', 1), ('f', b.profile), ('msg', 'I have authorized your request to add me to your list')); a.online.show(b)
    def on_authadd(self, q):
        if other := by_profile(q['fromprofileid']):
            self.show(other)
            if other.online: other.online.show(self.player)
    def on_delbuddy(self, q):
        if other := by_profile(q['delprofileid']): self.player.friends.discard(other); self.player.asked.discard(other.profile)
    def on_bm(self, q):
        other = by_profile(q['t']); m = (('bm', q['bm']), ('f', self.player.profile), ('msg', q['msg']))
        if other and other.online: other.online.send(*m)
        elif other and q['bm'] == '1': other.waiting.append(m)
        else: self.send(('error', ''), ('err', 2307), ('errmsg', 'The buddy to send a message to is offline.'), ('id', 1))
    def show(self, p):
        s = f'|s|{p.status[0]}|ss|{p.status[1]}'
        if p.online: s += f'|ls|{p.status[2]}|ip|{struct.unpack("<i", socket.inet_aton(p.address))[0]}|p|0|qm|0'
        self.send(('bm', 100), ('f', p.profile), ('msg', s))
    def tell_friends(self):
        for f in self.player.friends:
            if f.online: f.online.show(self.player)

# ---- Hosts ----
class Host:
    def __init__(self, address): self.address, self.data, self.ok, self.seen = address, {}, False, time.time()
hosts = {} # By (address, session), the session is 4 bytes that the console made up.
def on_host(data, address, send, log):
    kind, session = data[0], data[1:5]
    if kind == 9: send(b'\xfe\xfd\x09\0\0\0\0'); return # Is the service there?
    with lock:
        h = hosts.setdefault((address, session), Host(address)); h.seen = time.time()
        if kind == 3:
            p = data[5:].split(b'\0\0')[0].decode('latin1').split('\0'); new = dict(zip(p[::2], p[1::2])); log(address, 'host', new)
            if new.get('statechanged') == '2': hosts.pop((address, session)); return
            h.data = new
            if not h.ok: send(b'\xfe\xfd\x01' + session + b'TESTTE00%s%04X\0' % (socket.inet_aton(address[0]).hex().upper().encode(), address[1]))
        elif kind == 1: h.ok = True; send(b'\xfe\xfd\x0a' + session) # The answer is made with the game's key. We believe it.
        elif kind == 8: send(b'\xfe\xfd\x08' + session)
        elif kind != 7: log(address, 'unknown packet for hosts', data)

# ---- The list of hosts ----
class ListCipher:
    def __init__(self, key, challenge, salt):
        seed = bytearray(challenge)
        for i, s in enumerate(salt): seed[key[i % len(key)] * i & 7] ^= seed[i & 7] ^ s
        t = self.t = list(range(256)); total = at = 0
        for i in range(255, 0, -1):
            mask = (1 << max(i.bit_length(), 1)) - 1 if i > 1 else 1
            for tries in range(1, 1000):
                total = t[total & 255] + seed[at]; at += 1
                if at >= len(seed): at = 0; total += len(seed)
                j = total & mask
                if tries > 11: j %= i
                if j <= i: break
            t[i], t[j] = t[j], t[i]
        self.a, self.b, self.c, self.plain, self.cipher = t[1], t[3], t[5], t[7], t[total & 255]
    def __call__(self, data):
        t, out = self.t, bytearray()
        for v in data:
            self.b = (self.b + t[self.a]) & 255; self.a = (self.a + 1) & 255; c = t[self.cipher]
            t[self.cipher] = t[self.b]; t[self.b] = t[self.plain]; t[self.plain] = t[self.a]; t[self.a] = c
            self.c = (self.c + t[c]) & 255
            x = (t[self.plain] + t[self.b] + t[self.cipher]) & 255
            r = t[t[x]] ^ t[(t[self.c] + t[self.a]) & 255] ^ v
            self.cipher, self.plain = r, v; out.append(r)
        return bytes(out)
def list_header(key, challenge):
    salt = os.urandom(13); return bytes([5 ^ 0xEC, 0, 0, 0, 0, 0, len(salt) ^ 0xEA]) + salt, ListCipher(key, challenge, salt)

def matches(expression, values):
    """The filter of a search, such as: dwc_pid = 1000 and numplayers < 2"""
    out = []
    for word, string, op in re.findall(r"([A-Za-z_]\w*|-?\d+)|('[^']*'|\"[^\"]*\")|(<=|>=|!=|<>|==|[=<>()&|+*/-])", expression):
        if word.lower() in ('and', 'or', 'not'): out.append(word.lower())
        elif word: v = word if word.lstrip('-').isdigit() else values.get(word, '0'); out.append(str(int(v)) if v.lstrip('-').isdigit() else repr(v))
        elif string: out.append(repr(string[1:-1]))
        else: out.append({'=': '==', '<>': '!=', '&': ' & ', '|': ' | '}.get(op, op))
    try: return bool(eval(' '.join(out), {'__builtins__': {}})) if out else True # Only numbers, quoted texts and operators from above.
    except Exception: return False
def on_list(sock, who, log, udp_send):
    data, cipher = b'', None
    while True:
        while len(data) < 2 or len(data) < int.from_bytes(data[:2], 'big'):
            part = sock.recv(4096)
            if not part: return
            data += part
        n = int.from_bytes(data[:2], 'big'); m, data = data[:n], data[n:]
        if m[2] == 0:
            _, game, rest = m[9:].split(b'\0', 2); challenge, rest = rest[:8], rest[8:]
            wanted, fields, options = rest.split(b'\0', 2); wanted = wanted.decode('latin1'); names = [f for f in fields.decode().split('\\') if f]
            out = socket.inet_aton(who.split(':')[0]) + struct.pack('>H', 6500)
            if (wanted or names) and not int.from_bytes(options[:4], 'big') & 2:
                with lock: found = [h for h in hosts.values() if h.ok and h.data.get('gamename') == m[9:].split(b'\0')[0].decode() and matches(wanted, h.data)]
                log(who, 'list: searches', wanted, names, 'found', [h.data for h in found])
                out += struct.pack('<H', len(names)) + b''.join(f.encode() + b'\0\0' for f in names) # Is "names, no popular values".
                for h in found:
                    out += bytes([0x40 | 0x04 | 0x10 | 0x02 | 0x20 | 0x08]) + socket.inet_aton(h.address[0]) + struct.pack('>H', h.address[1])
                    out += socket.inet_aton(h.data.get('localip0', '0.0.0.0')) + struct.pack('>H', int(h.data.get('localport', 0))) + bytes(4)
                    out += b''.join(b'\xff' + h.data.get(f, '').encode('latin1') + b'\0' for f in names)
                out += b'\0\xff\xff\xff\xff'
            with open(key_file, 'rb') as f: head, cipher = list_header(f.read(), challenge)
            sock.sendall(head + cipher(out))
        elif m[2] == 2: # A message for a host, which the server passes on.
            to = socket.inet_ntoa(m[3:7]), int.from_bytes(m[7:9], 'big'); log(who, 'message to', to, m[9:].hex())
            with lock: found = next(((a, s) for (a, s), h in hosts.items() if a == to), None)
            if found: udp_send(27900, to, b'\xfe\xfd\x06' + found[1] + os.urandom(4) + m[9:])
            else: log(who, 'nobody there')
        else: log(who, 'list: unknown', m)

# ---- Connecting two consoles ----
NEGOTIATE = bytes.fromhex('fdfc1e666ab2'); meetings, early = {}, {}
def on_negotiate(data, address, send, send_to, log):
    if data[:6] != NEGOTIATE: log(address, 'negotiation: unknown', data); return
    kind, session = data[7], data[8:12]; log(address, 'negotiation', kind, data[8:].hex())
    reply = lambda k, d: send(d[:7] + bytes([k]) + d[8:])
    if kind == 0:
        reply(1, data[:14] + b'\xff\xff\x6d\x16\xb5\x7d\xea')
        with lock:
            side = meetings.setdefault(session, {}); ports = side.setdefault(data[13], {}); ports[data[12]] = address
            use_game_port = lambda s: next((s[k] for k in (0, 1) if k in s and k == max(j for j in s if j < 2)), None)
            if len(side) == 2:
                a, b = side[0], side[1]; x, y = use_game_port(a), use_game_port(b)
                if x and y:
                    for to, other in ((y, x), (x, y)): send_to(to, data[:7] + b'\x05' + session + socket.inet_aton(other[0]) + struct.pack('>H', other[1]) + b'\x42\0')
    elif kind == 10: reply(11, data[:15] + socket.inet_aton(address[0]) + struct.pack('>H', address[1]) + data[21:])
    elif kind == 12: reply(2, data)
    elif kind == 13: reply(14, data[:14] + b'\0' + data[15:21])
    elif kind == 15:
        with lock:
            other = data[14:18]
            if other in early: send_to(early.pop(other), data[:7] + b'\x10' + data[8:12] + bytes([1 - data[12], 2, 0, 0, 0, 0])); state = 2
            elif any(other): early[session] = address; state = 0
            else: state = 2
        send(data[:7] + b'\x10' + data[8:13] + bytes([state, 0, 0, 0, 0]))
