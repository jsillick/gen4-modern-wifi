#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Runs the core in an emulator (melonDS), with our own DS test program and, if you have them, with real games. See README.md."""
import argparse, concurrent.futures, glob, hashlib, json, os, re, shutil, socket, struct, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, HERE + '/server')
import gamespy
ROOT = os.path.dirname(os.path.dirname(HERE))
GAMES = {'ADA': 'Diamond', 'APA': 'Pearl', 'CPU': 'Platinum', 'IPK': 'HeartGold', 'IPG': 'SoulSilver',
         'IRB': 'Black', 'IRA': 'White', 'IRE': 'Black 2', 'IRD': 'White 2'} # By the start of the game code.
WFC = '*.nintendowifi.net' # The name of the login server. Diamond and Pearl have another one, which the * doesn't cover.
WFC_HOSTS = dict.fromkeys(('ADA', 'APA'), 'nas.test.nintendowifi.net')
GEN4 = {'ADA': 2, 'APA': 2, 'CPU': 3, 'IPK': 4, 'IPG': 4} # How far down "Nintendo WFC Settings" is in the main menu.

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--roms', default=os.environ.get('POKEMON_ROMS'), help='folder with your .nds files (or POKEMON_ROMS)')
parser.add_argument('--saves', default=os.environ.get('POKEMON_SAVES'), help='folder with their .sav files (or POKEMON_SAVES), otherwise that of the games')
parser.add_argument('--build', default=os.path.join(ROOT, 'build'), help='build folder of the core, also used for ours')
parser.add_argument('--core', help='another pokemon-modern-wifi-dsi.bin')
parser.add_argument('--elf', help='the .elf that belongs to --core')
parser.add_argument('--only', default='', help='only tests with this text in the game or name')
parser.add_argument('--quick', action='store_true', help='without the trade, which takes longest')
parser.add_argument('--make-refs', action='store_true', help='take the reference pictures again')
parser.add_argument('--hair', nargs=2, default=['FFB624', '65758E'], metavar='RRGGBB',
                    help='hair colours in the Union Room of your save: your trainer, and how others see them')
parser.add_argument('-j', type=int, default=os.cpu_count() or 2, help='threads, all cores by default')
args = parser.parse_args()
core = args.core or os.path.join(args.build, 'bin/pokemon-modern-wifi-dsi.bin')
elf = args.elf or os.path.join(args.build, 'pokemon-modern-wifi-dsi/pokemon-modern-wifi-dsi.elf')
OUT = os.path.join(args.build, 'emulator'); EMU = OUT + '/emu'; PROGRAM = OUT + '/program.nds'
WORK, REFS, SYMBOLS = OUT + '/results', OUT + '/refs', OUT + '/core.symbols'
CORE = ['--dsi', '--core', core, '--start']

def build():
    for path in (core, elf):
        if not os.path.exists(path): sys.exit(f'{path} not found. Build the core first, see the README.md of the repository.')
    os.makedirs(OUT, exist_ok=True)
    commands = [['cmake', '--build', OUT, '-j', str(args.j)]]
    if not os.path.exists(OUT + '/CMakeCache.txt'):
        print('Building the emulator. The first time this downloads melonDS and takes some minutes.', flush=True)
        commands.insert(0, ['cmake', '-S', HERE, '-B', OUT])
    for command in commands:
        r = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if r.returncode != 0: sys.exit(r.stdout[-4000:] + '\nBuilding the emulator failed.')
    prefix = os.path.join(os.environ.get('DEVKITARM', '/opt/devkitpro/devkitARM'), 'bin/arm-none-eabi-')
    names = subprocess.run([prefix + 'nm', '-n', elf], capture_output=True, text=True, check=True).stdout.split('\n')
    with open(SYMBOLS, 'w') as f: f.writelines(l + '\n' for l in names if re.fullmatch(r'\S+ [bBdD] \S+', l))

def find_games():
    """The games by the code in their header, the saves by their name: the same as the game's file or the game's name."""
    roms, saves = {}, {}
    if not args.roms: return roms, saves
    if not os.path.isdir(args.roms): sys.exit(f'{args.roms} is not a folder')
    for path in sorted(glob.glob(glob.escape(args.roms) + '/*.nds')):
        with open(path, 'rb') as f: code = f.read(15)[12:].decode('latin1')
        if code in GAMES: roms.setdefault(code, path)
    simple = lambda s: re.sub(r'pokemon|pokémon|version|[^a-z0-9]', '', os.path.splitext(os.path.basename(s))[0].lower())
    for path in sorted(glob.glob(glob.escape(args.saves or args.roms) + '/*.sav')):
        for game, rom in roms.items():
            if simple(path) in (simple(GAMES[game]), simple(rom)):
                saves[game] = f'{WORK}/{game}.sav'
                shutil.copyfile(path, saves[game]) # Never the original.
    return roms, saves

# ---- Scripts, see README.md ----
def read_script(name):
    with open(f'{HERE}/scripts/{name}.txt') as f: return f.read()
def menu(game): return f'mash START 40 3000 pic {game}-menu 6\nrun 20\n'
def load(game):
    if game in GEN4: return menu(game) + f'tap A\nrun 200\nmash B 40 2400 pic {game}-world 12\n'
    return menu(game) + f'tap A\nrun 200\nmash A 60 2400 pic {game}-world 15\n'
def expect(*conditions): return ''.join(f'expect {c}\n' for c in conditions)
# Runs in the game, has found everything, and leaves the Wi-Fi chip alone.
IDLE = expect('start == 1', 'g_vblankHook != 0', 'g_keysHook != 0', 'g_ramTable != 0', 'g_done == 1', 'dswFrame >= 300',
              'offline == 1', 'wanted == 0', 'connected == 0', 'chipcmds == 0')
def wfc_settings(game):
    return ('tap ' + 'DOWN ' * GEN4[game] + '\nrun 30\ntap A\nwait 900 pic wfc-start 3\nrun 40\ntap A\nwait 600 pic wfc-connections 3\nrun 40\n'
            'tap A\nwait 600 pic wfc-connection 3\nrun 40\n')
def wfc_test(game):
    # The reference has the DS's own connection 1. With the core it's the one of the DSi, so the name is different.
    return (menu(game) + wfc_settings(game) + expect('notpic wfc-connection bottom 0.05', 'chipcmds == 0') + 'tap UP\nrun 20\ntap A\n'
            'wait 1200 connected == 1\nexpect wanted == 1\nwait 1500 gamedhcp >= 1\nwait 600 dns >= 1\nwait 600 http >= 1\n'
            'expect chiperrors == 0\nwait 2400 connected == 0\nexpect failures == 0\n')
def login_test(game):
    # With our own login server the test ends well: the game goes back to the settings by itself instead of showing an error.
    return (menu(game) + wfc_settings(game) + 'tap UP\nrun 20\ntap A\nwait 1200 dns >= 1\ntrust {KEY}\nexpect notpic wfc-connection top 1\n'
            'wait 1800 connected == 0\nwait 900 pic wfc-connection top 1\nexpect server >= 2\nexpect chiperrors == 0\nexpect failures == 0\n')
def club_friends():
    touch = lambda code: ''.join(f'touch {32 + 48 * (int(d) % 5)} {80 + 48 * (int(d) // 5)}\nrun 12\n' for d in code)
    codes = [gamespy.friend_code(gamespy.profile_of(f'0.0.0.{77 + i}'), 'ADAJ') for i in (0, 1)] # All Gen 4 games use this one.
    return read_script('club-friends').replace('{codes}', f'on 0\n{touch(codes[1])}on 1\n{touch(codes[0])}')
def club_trade(): return read_script('club-trade') + 'wait 1500 topeer >= 1\n' + trade_choose('wait 3000 pic trade-choose 3', 'wait 1200 pic trade-confirm bottom 6')
def trade(choose, confirm):
    own, other = args.hair
    return read_script('union') + read_script('trade').format(own=own, other=other) + trade_choose(choose, confirm)
def trade_choose(choose, confirm): return read_script('trade-choose').format(choose=choose, confirm=confirm)
SEEN = 'run 900\nexpect beaconrecv >= 20\n' + ''.join(f'on {i}\nwait 3000 notpic union-empty top 0.3\n' for i in (0, 1)) + 'on all\n'
WITH_CORE = expect('start == 1', 'offline == 1', 'chipcmds == 0')

# ---- Running ----
def run_emulator(name, rom, script, *options, save=None, server=None):
    """Returns None or what failed, and the frames per second."""
    folder = f'{WORK}/{name}'; os.makedirs(folder)
    if server == 'off': # Nobody listens on this port. The key is only there so that the script finds one.
        with socket.create_server(('127.0.0.1', 0)) as s: port = s.getsockname()[1]
        with open(folder + '/key', 'wb') as f: f.write(bytes(128))
        script = script.replace('{KEY}', folder + '/key'); options = ('--server', str(port), *options)
    elif server: # Our stand-in for Nintendo's servers, a new one for each test.
        with open(folder + '/server.txt', 'w') as f: process = subprocess.Popen([sys.executable, '-u', HERE + '/server/server.py', folder + '/key', server], stdout=subprocess.PIPE, stderr=f, text=True)
        try: return run_emulator(name + '/run', rom, script.replace('{KEY}', folder + '/key'), '--server', process.stdout.readline().strip(), '--latency', '30', *options, save=save)
        finally: process.kill(); process.wait()
    with open(folder + '/script.txt', 'w') as f: f.write(script)
    command = [EMU, '--rom', rom, '--script', folder + '/script.txt', '--shots', folder, '--refs', REFS, '--symbols', SYMBOLS, *options]
    if save: command += ['--save', save]
    try: r = subprocess.run(command, capture_output=True, text=True, timeout=300)
    except subprocess.TimeoutExpired: return 'took longer than 300 s', 0
    with open(folder + '/log.txt', 'w') as f: f.write(r.stdout + r.stderr)
    fps = re.search(r'= (\d+) fps', r.stdout); failed = re.search(r'^FAIL \d+ (.*)', r.stdout, re.M)
    why = None if r.returncode == 0 else failed[1] if failed else f'exit code {r.returncode}: ' + (r.stderr.strip().split('\n')[-1][:100])
    return why, int(fps[1]) if fps else 0

class Test:
    def __init__(self, game, name, function, threads=1): self.game, self.name, self.function, self.threads = game, name, function, threads
free = args.j; changed = threading.Condition()
def run_test(test):
    global free
    threads = min(test.threads, args.j)
    with changed:
        changed.wait_for(lambda: free >= threads); free -= threads
    start = time.time()
    try: result = test.function()
    except Exception as e: result = 'FAIL', repr(e)[:120], 0
    with changed: free += threads; changed.notify_all()
    if result[0] == 'FAIL': print(f'FAIL {test.game}: {test.name}: {result[1]}', file=sys.stderr, flush=True)
    return test, *result, time.time() - start
def run_tests(tests):
    order = sorted(tests, key=lambda t: -t.threads) # The longest ones have the most.
    with concurrent.futures.ThreadPoolExecutor(max(1, len(tests))) as pool:
        futures = {t: pool.submit(run_test, t) for t in order}
        return [futures[t].result() for t in tests]

def simple_test(*a, **k):
    def run():
        why, fps = run_emulator(*a, **k)
        return 'FAIL' if why else 'PASS', why or '', fps
    return run
def must_fail(reason, *a, **k):
    def run():
        why, fps = run_emulator(*a, **k)
        if why and reason in why: return 'PASS', 'fails as it must: ' + why, fps
        return 'FAIL', f'should have failed with "{reason}" but got: {why}', fps
    return run

def test_program():
    """Everything that needs no game."""
    connected = 'wait 900 connected == 1\n' + expect('ip != 0', 'failures == 0', 'chiperrors == 0')
    beacons = 'on all\nrun 600\n'
    core_only = ['--dsi', '--core', core]
    checks = [
        ('ds', 'run 600\n' + expect('p.frames7 == 600', 'p.frames9 == 600'), '--program', '0'),
        ('dsi', 'run 600\n' + expect('p.frames7 == 600', 'p.frames9 == 600'), '--program', '0', '--dsi'),
        ('core', connected, '--program', '1', *core_only),
        ('core-wrong-password', 'run 1500\n' + expect('failures >= 1', 'connected == 0', 'ip == 0'), '--program', '1', *core_only, '--wrong-key'),
        ('loader', connected + expect('start == 1'), '--program', '2', *CORE),
        ('loader-interpreter', connected + expect('start == 1'), '--program', '2', *CORE, '--no-jit'),
        ('loader-wrong-password', 'run 1500\n' + expect('start == 1', 'boots >= 1', 'connected == 0', 'ip == 0'), '--program', '2', *CORE, '--wrong-key'),
        ('beacons-ds', beacons + expect('p.beacons >= 1'), '--program', '3', '--two'),
        ('beacons-dsi', beacons + expect('p.beacons >= 1'), '--program', '3', '--two', '--dsi'),
        ('beacons-alone', beacons + expect('beaconsent >= 90', 'p.beacons == 0'), '--program', '3')]
    with concurrent.futures.ThreadPoolExecutor(2) as pool:
        results = list(pool.map(lambda c: run_emulator('program-' + c[0], PROGRAM, c[1], *c[2:])[0], checks))
    bad = [f'{c[0]}: {why}' for c, why in zip(checks, results) if why]
    return ('FAIL', '; '.join(bad), 0) if bad else ('PASS', f'{len(checks)} checks', 0)

def pc_test(name, roms):
    """The PC tests that look for functions in the games' ARM7 code."""
    def run():
        program = os.path.join(args.build, 'tests', name)
        if not os.path.exists(program): return 'SKIP', program + ' not built', 0
        folder = f'{WORK}/{name}'; os.makedirs(folder)
        names = {'ADA': 'D', 'APA': 'P', 'CPU': 'PL', 'IPK': 'HG', 'IPG': 'SS', 'IRB': 'B', 'IRA': 'W', 'IRE': 'B2', 'IRD': 'W2'}
        for game, path in roms.items():
            with open(path, 'rb') as f:
                header = f.read(0x40); offset, size = struct.unpack_from('<I8xI', header, 0x30); f.seek(offset); code = f.read(size)
            with open(f'{folder}/{names[game]}_{game}.arm7', 'wb') as f: f.write(code)
        r = subprocess.run([program, folder], capture_output=True, text=True, timeout=60)
        shutil.rmtree(folder) # Game code
        return 'PASS' if r.returncode == 0 else 'FAIL', (r.stdout + r.stderr).strip().split('\n')[-1][:120], 0
    return run

# ---- Reference pictures: from the games in DS mode, without the core ----
def make_refs(roms, saves):
    """Takes the missing ones, and those of games or saves that are different now. They only exist in the build folder."""
    os.makedirs(REFS, exist_ok=True); stamps = {}
    if os.path.exists(REFS + '/made.json') and not args.make_refs:
        with open(REFS + '/made.json') as f: stamps = json.load(f)
    def key(game, *scripts):
        h = hashlib.sha256()
        with open(roms[game], 'rb') as f: h.update(f.read(0x200))
        with open(saves[game], 'rb') as f: h.update(f.read())
        for s in scripts: h.update(s.encode())
        return h.hexdigest()
    title = 'run 600\ntap START\nrun 100\ntap START\nrun 300\ntap START\nrun 300\n'
    rounds = [[], [], []]
    def add(turn, name, game, script, *options, **k):
        made = key(game, script)
        if stamps.get(name) == made: return
        def run():
            result = simple_test('refs-' + name, roms[game], script, *options, **k)()
            if result[0] == 'PASS': stamps[name] = made
            return result
        rounds[turn].append(Test(GAMES[game], 'reference pictures: ' + name, run, 2 if '--two' in options else 1))
    for game in saves:
        end = 'tap B\nrun 400\n' if game in GEN4 else 'tap A\nrun 700\n'
        add(0, game, game, title + f'ref {game}-menu\ntap A\nrun 300\n{end}ref {game}-world\n', save=saves[game])
    gen4 = [g for g in GEN4 if g in saves]
    if gen4:
        steps = [f'tap A\nrun {n}\nref wfc-{name}\n' for n, name in ((600, 'start'), (300, 'connections'), (300, 'connection'))]
        add(0, 'wfc', gen4[0], title + 'tap ' + 'DOWN ' * GEN4[gen4[0]] + '\nrun 30\n' + ''.join(steps), save=saves[gen4[0]])
    if 'IPG' in saves:
        add(0, 'union', 'IPG', read_script('union-walk') + 'savefile counter.sav\nrun 900\nref union-empty\n', save=saves['IPG'])
        if not args.quick:
            add(0, 'club', 'IPG', club_friends(), '--two', *CORE, save=saves['IPG'], server=WFC)
            script = trade('run 1500\non 0\nref trade-choose\non all', 'run 400\non 0\nref trade-confirm\non all')
            add(1, 'trade', 'IPG', script, '--two', save=REFS + '/counter.sav')
    results = []
    for tests in rounds:
        if tests: print(f'Taking {len(tests)} sets of reference pictures.', flush=True)
        results += run_tests(tests)
        with open(REFS + '/made.json', 'w') as f: json.dump(stamps, f, indent=1)
    return results

def main():
    start = time.time()
    build()
    shutil.rmtree(WORK, ignore_errors=True); os.makedirs(WORK)
    roms, saves = find_games(); refs = []; tests = []
    if not roms: print('No games: ' + (f'no .nds file of a known game in {args.roms}.' if args.roms else 'no folder given (--roms or POKEMON_ROMS).')
                       + ' Only running our own test program.')
    for game in roms:
        if game not in saves: print(f'{GAMES[game]}: no save found, skipped.')
    wanted = lambda t: args.only.lower() in f'{t.game} {t.name}'.lower()
    if saves: refs = make_refs(roms, saves)
    add = lambda game, name, function, threads=1: tests.append(Test(game, name, function, threads))
    for game in (g for g in GAMES if g in saves):
        def emulate(name, script, *options): return simple_test(f'{game}-{name}', roms[game], script, *options, save=saves[game])
        add(GAMES[game], 'save loads, DS mode', emulate('ds', load(game)))
        if game not in GEN4: continue # The core doesn't support them, and their DSi mode needs a DSi BIOS.
        add(GAMES[game], 'save loads, DSi mode', emulate('dsi', load(game), '--dsi'))
        add(GAMES[game], 'save loads with core, core idle', emulate('core', load(game) + IDLE, *CORE))
        add(GAMES[game], 'WFC connection test with core', emulate('wfc', wfc_test(game), *CORE))
        add(GAMES[game], 'same with our login server', simple_test(f'{game}-login', roms[game], login_test(game), *CORE, save=saves[game], server=WFC_HOSTS.get(game, WFC)))
    if 'IPG' in saves:
        def union(name, script, *options): return simple_test('union-' + name, roms['IPG'], read_script('union') + script, *options, save=REFS + '/counter.sav')
        add('SoulSilver', 'Union Room, alone: nobody there', union('alone', 'run 900\n' + 'expect pic union-empty top 0.3\nrun 97\n' * 8 + 'expect beaconrecv == 0\n'))
        add('SoulSilver', 'Union Room, 2 consoles, DS mode', union('ds', SEEN, '--two'), 2)
        add('SoulSilver', 'Union Room, 2 consoles with core', union('core', SEEN + WITH_CORE, '--two', *CORE), 2)
        if not args.quick:
            script = trade('wait 4000 pic trade-choose 2', 'wait 1200 pic trade-confirm bottom 6') + WITH_CORE
            add('SoulSilver', 'trade in the Union Room with core', simple_test('trade', roms['IPG'], script, '--two', *CORE, save=REFS + '/counter.sav'), 2)
            club = dict(save=REFS + '/club#.sav', server=WFC); options = ['--firmware', REFS + '/club#.settings', '--two', *CORE]
            script = club_trade() + expect('start == 1', 'failures == 0', 'chiperrors == 0')
            add('SoulSilver', 'online trade in the Wi-Fi Club', simple_test('club', roms['IPG'], script, *options, **club), 2)
            add('SoulSilver', 'must fail: no packets to the other', must_fail('picture trade-choose', 'broken-club', roms['IPG'], script, '--lose', '100', *options, **club), 2)
            add('SoulSilver', 'must fail: online trade, server off', must_fail('profile is 0', 'club-off', roms['IPG'], script, *options, **{**club, 'server': 'off'}), 2)
            add('SoulSilver', 'must fail: online trade, not trusted', must_fail('profile is 0', 'club-trust', roms['IPG'], script.replace('trust {KEY}\n', ''), *options, **club), 2)
    broken = next((g for g in ('CPU', *GEN4) if g in saves), None)
    if broken: # The tests must notice it.
        k = dict(save=saves[broken])
        add(GAMES[broken], 'must fail: wrong Wi-Fi password', must_fail('connected is 0', 'broken-password', roms[broken], wfc_test(broken), *CORE, '--wrong-key', **k))
        add(GAMES[broken], 'must fail: server not trusted', must_fail('picture wfc-connection', 'broken-trust', roms[broken], login_test(broken).replace('trust {KEY}\n', ''), *CORE, server=WFC_HOSTS.get(broken, WFC), **k))
        add(GAMES[broken], 'must fail: damaged core', must_fail('start is 2', 'broken-core', roms[broken], load(broken) + IDLE, *CORE, '--damage-core', **k))
    if roms:
        add('all', 'flash functions found (PC)', pc_test('game_nvram_test', roms))
        add('all', 'wireless functions found (PC)', pc_test('game_wm_games_test', roms))
    add('test program', 'core, router, beacons', test_program, 2)
    results = [r for r in refs if r[1] != 'PASS'] + run_tests([t for t in tests if wanted(t)])
    print(f'{"Game":13}{"Test":36}{"Result":8}{"fps":>4}{"s":>7}  Reason')
    for test, result, why, fps, seconds in results: print(f'{test.game:13}{test.name:36}{result:8}{fps or "":>4}{seconds:7.1f}  {why}')
    count = lambda what: sum(r[1] == what for r in results)
    failed = count('FAIL') > 0 or not results
    print(f'{"FAIL" if failed else "PASS"}: {count("PASS")} of {len(results)} passed'
          + (f', {count("SKIP")} skipped' if count('SKIP') else '') + ('' if roms else ', no games') + f', {time.time() - start:.0f} s')
    sys.exit(1 if failed else 0)

if __name__ == '__main__': main()
