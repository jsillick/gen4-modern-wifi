#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""A small stand-in for Nintendo's and GameSpy's servers, for the emulator tests only. Listens on a free port of 127.0.0.1.
usage: server.py FILE [HOST]. FILE gets the public key that the game has to trust, HOST is the name in the certificate.
FILE.list is where the emulator puts the game's key for the list of hosts. The first line of
the output is the port."""
import base64, os, socket, struct, sys, threading, time, traceback
import gamespy, ssl3

HOST = sys.argv[2] if len(sys.argv) > 2 else '*.nintendowifi.net'
ca, key = ssl3.Key(), ssl3.Key(); certificate = ssl3.certificate(HOST, key, ca)
start = time.time()
def log(*a): print(f'{time.time() - start:7.2f}', *a, file=sys.stderr, flush=True)

def read_http(c):
    data = b''
    while b'\r\n\r\n' not in data:
        part = c.recv(4096)
        if not part: return None
        data += part
    head, body = data.split(b'\r\n\r\n', 1); first, *lines = head.decode('latin1').split('\r\n')
    headers = {k.lower(): v.strip() for k, v in (l.split(':', 1) for l in lines if ':' in l)}
    while len(body) < int(headers.get('content-length', 0)): body += c.recv(4096)
    return first, headers, body
def encode(values): # Base64 with other characters, in a form
    return '&'.join(k + '=' + base64.b64encode(v.encode()).decode().replace('+', '.').replace('/', '-').replace('=', '*') for k, v in values.items()).encode() + b'\r\n'
def decode(form):
    fix = lambda v: base64.b64decode(v.replace('.', '+').replace('-', '/').replace('*', '='))
    return {k: fix(v).decode('utf-16le' if k in ('devname', 'ingamesn') else 'latin1') for k, v in (x.split('=', 1) for x in form.decode().strip().split('&') if '=' in x)}
def login(q):
    """https://nas.nintendowifi.net/ac"""
    now = {'datetime': time.strftime('%Y%m%d%H%M%S')}
    if q['action'] == 'acctcreate': return {**now, 'retry': '0', 'returncd': '002', 'userid': q['userid']}
    if q['action'] == 'login': return {**now, 'retry': '0', 'returncd': '001', 'locator': 'gamespy.com', 'challenge': 'CHALLENG', 'token': token(q)}
    if q['action'] in ('SVCLOC', 'svcloc'):
        return {**now, 'retry': '0', 'returncd': '007', 'statusdata': 'Y', 'svchost': 'dls1.nintendowifi.net', 'servicetoken': token(q)}
    return {**now, 'retry': '1', 'returncd': '109'}
def token(q): t = 'NDS' + os.urandom(48).hex(); gamespy.logins[t] = {'challenge': 'CHALLENG', 'gsbrcd': '', **q}; return t
def http(c, who):
    r = read_http(c)
    if r is None: return
    if r[0].startswith('POST /ac '):
        q = decode(r[2]); a = login(q); log(who, q, '->', a); body = encode(a)
        c.sendall(b'HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nNODE: wifiappe1\r\nConnection: close\r\nContent-Length: %d\r\n\r\n' % len(body) + body); return
    log(who, r)
    body = b'<html><head><title>HTML Page</title></head><body bgcolor="#FFFFFF">This is test.html page</body></html>'
    c.sendall(b'HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nX-Organization: Nintendo\r\nConnection: close\r\nContent-Length: %d\r\n\r\n' % len(body) + body)
def https(c, who):
    s = ssl3.Ssl3(c, certificate, key); log(who, 'accepted our certificate,', s.info); http(s, who); s.close()
def profile(c, who): c.settimeout(None); gamespy.Session(c, who, log).run()
def hosts(c, who): c.settimeout(None); gamespy.on_list(c, who, log, udp_send)
SERVICES = {80: http, 443: https, 29900: profile, 28910: hosts}

# UDP packets have the address and port of the console and the port here in front. "ways" is where the emulator listens.
ways, udp_socket = {}, None
def udp_send(port, to, data):
    if to[0] in ways: udp_socket.sendto(socket.inet_aton(to[0]) + struct.pack('>HH', to[1], port) + data, ways[to[0]])
def udp(d, way):
    address = socket.inet_ntoa(d[:4]), int.from_bytes(d[4:6], 'big'); port = int.from_bytes(d[6:8], 'big'); d = d[8:]; ways[address[0]] = way
    send = lambda r: udp_send(port, address, r)
    if port == 27900: gamespy.on_host(d, address, send, log)
    elif port == 27901: gamespy.on_negotiate(d, address, send, lambda to, r: udp_send(port, to, r), log)
    else: log(address, 'UDP to port', port, d)

def connection(c):
    who = '?'
    try:
        c.settimeout(60); ident = b''
        while len(ident) < 8: ident += c.recv(8 - len(ident))
        source, port = struct.unpack('>HH', ident[4:]); who = f'{socket.inet_ntoa(ident[:4])}:{source} -> {port}'
        if port in SERVICES: SERVICES[port](c, who)
        else: log(who, 'no such service', c.recv(200))
    except EOFError: log(who, 'closed')
    except Exception: log(who, 'failed:', traceback.format_exc())
    finally: c.close()

def main():
    global udp_socket
    with open(sys.argv[1], 'wb') as f: f.write(ca.modulus())
    gamespy.key_file = sys.argv[1] + '.list'
    s = socket.create_server(('127.0.0.1', 0)); u = udp_socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.bind(s.getsockname())
    print(s.getsockname()[1], flush=True)
    def packets():
        while True:
            try: udp(*u.recvfrom(4096))
            except Exception: log(traceback.format_exc())
    threading.Thread(target=packets, daemon=True).start()
    while True: threading.Thread(target=connection, args=(s.accept()[0],), daemon=True).start()
if __name__ == '__main__': main()
