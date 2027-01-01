#!/usr/bin/env python3
"""Runs the C found so far inside the real game, and compares whole games with the original.

  in_game.py build                            the game with every src/*.c beside the original code -> build/cmake-rel-ie1src
  in_game.py record TAG SAVE FRAMES SEED L..  plays with the bot after the lines L (drive.py's commands) and keeps the keys
  in_game.py compare TAG SAVE FRAMES          the same keys, all original then all source: pictures, sound and save
  in_game.py find TAG SAVE FRAMES             which function makes the first difference (halving)

NTR_SOURCE=all|FILE picks the functions that run from source, NTR_SOURCE_OUT counts their runs. NTR_SOURCE_CLEAN (set here) takes two
things out of the comparison: loop turns inside the compared functions, divisions and memory fills, which move the game's clock by a
hair; and values that the game itself reads before setting them (`// @unset ADDR r6` or `// @unset ADDR sp+16 8` in the C: cleared
after the instruction at ADDR). Work files go to $NTR_SOURCE_WORK (default build/source-in-game). Needs build/recomp-ie1 and
build/cmake-rel-ie1, clang, lld. Nothing it writes may go in the repository: it comes from the game."""
import concurrent.futures as cf, glob, hashlib, json, os, random, re, shutil, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(os.path.dirname(HERE)); B = os.path.join(ROOT, 'build')
SRC = os.environ.get('NTR_SOURCE_DIR', os.path.join(HERE, 'src')); WORK = os.path.abspath(os.environ.get('NTR_SOURCE_WORK', os.path.join(B, 'source-in-game')))
GAME = os.path.join(B, 'cmake-rel-ie1src'); GEN = os.path.join(WORK, 'gen'); BASE = 0x02800000
sys.path[:0] = [HERE, os.path.join(ROOT, 'tools', 'bot'), os.path.join(ROOT, 'tools')]
run = lambda *a: subprocess.run(a, check=True, capture_output=True, text=True).stdout


def compile_all():
    """One more module of the game, `rules`, at an address the console does not have: manifest.tsv and where each function went."""
    import check, ds
    names = [os.path.basename(f)[:-2] for f in sorted(glob.glob(SRC + '/*.c'))]; O = WORK + '/o'; os.makedirs(O, exist_ok=True)
    flags = [*check.FLAGS, '-ffunction-sections', '-fno-jump-tables', '-I' + HERE, '-I' + os.path.join(SRC, '../tools')]

    def one(n):
        o = f'{O}/{n}.o'; run('clang', *flags, f'{SRC}/{n}.c', '-o', o); new, und = [], []
        for l in run('llvm-nm', o).splitlines():
            *_, kind, sym = l.split()
            if kind == 'U': und.append(sym)
            elif not sym.startswith(('.L', '$')): new += ['--redefine-sym', f'{sym}=src_{sym}' if sym == n else f'{sym}=src_{n}__{sym}']
        run('llvm-objcopy', *new, o); return o, und
    with cf.ThreadPoolExecutor(4) as ex: objs = list(ex.map(one, names))
    open(WORK + '/rt.c', 'w').write(check.RT); run('clang', *flags, WORK + '/rt.c', '-o', WORK + '/rt.o')
    defs = []
    for u in sorted({u for _, us in objs for u in us}):
        a = check.HELP.get(u) or (ds.byname[u][1] if u in ds.byname else None); m = re.search(r'_([0-9a-f]{8})$', u)
        if a is None and m: a = int(m[1], 16)
        if a is None and re.match(r'__aeabi_(mem|[fd]cmp|l)', u): continue
        if a is None: raise SystemExit('unknown name ' + u)
        defs.append(f'--defsym={u}={a:#x}')
    run('ld.lld', '-e', '0', '-Ttext', hex(BASE), '--no-check-sections', *defs, *[o for o, _ in objs], WORK + '/rt.o', '-o', WORK + '/r.elf')
    run('llvm-objcopy', '-O', 'binary', '-j', '.text', WORK + '/r.elf', WORK + '/rules.bin'); size = os.path.getsize(WORK + '/rules.bin')
    F = [(int(p[0], 16), int(p[1], 16), p[3]) for p in map(str.split, run('llvm-nm', '-S', '-n', WORK + '/r.elf').splitlines()) if len(p) == 4 and p[2] in 'tT']
    m = open(B + '/recomp-ie1/manifest.tsv').read(); i = m.index('\nhle\t') + 1
    m = (m[:i] + f'module\trules\t{BASE:#010x}\t{WORK}/rules.bin\nsection\t{BASE:#010x}\t{BASE + size:#010x}\tcode\n'
         + ''.join(f'func\t{a:#010x}\t{s:#x}\tarm\t{x}\n' for a, s, x in F) + m[i:])
    open(WORK + '/manifest.tsv', 'w').write(m)
    where = {x[4:]: a for a, s, x in F if x.startswith('src_') and x[4:] in names}
    if len(where) != len(names): raise SystemExit(f'no such function in its file: {sorted(set(names) - set(where))}')
    print(len(where), 'functions', size, 'bytes'); return where


SWITCH = '''// Written by tools/source_check/in_game.py
#include <cstdio>
#include <cstdlib>
#include <cstring>
int g_src_clean = getenv("NTR_SOURCE_CLEAN") != nullptr;
unsigned char g_src_on[%d];
unsigned g_src_runs[%d];
static const char* const names[] = {%s};
static struct Init {
    Init() {
        const char* e = getenv("NTR_SOURCE");
        if (!e) return;
        if (!strcmp(e, "all")) { memset(g_src_on, 1, sizeof g_src_on); return; }
        FILE* f = fopen(e, "r");
        if (!f) return;
        for (char l[200]; fscanf(f, "%%199s", l) == 1;)
            for (unsigned k = 0; k < sizeof g_src_on; k++) if (!strcmp(l, names[k])) g_src_on[k] = 1;
        fclose(f);
    }
    ~Init() {
        const char* e = getenv("NTR_SOURCE_OUT");
        FILE* f = e ? fopen(e, "w") : nullptr;
        if (!f) return;
        for (unsigned k = 0; k < sizeof g_src_on; k++) if (g_src_runs[k]) fprintf(f, "%%s %%u\\n", names[k], g_src_runs[k]);
        fclose(f);
    }
} init;
'''


def switch(where, gen):
    """Each function found can go to its source; what would move the clock can be left out."""
    import check, ds
    names = sorted(where); T = {}; done = set(); unset = {}
    for k, n in enumerate(names):
        mod, a = ds.byname[n]; T[f'fn_{mod}_{a:08x}'] = k
        for at, what, size in re.findall(r'^// @unset (\w+) (\S+) ?(\d*)', open(f'{SRC}/{n}.c').read(), re.M):
            s = re.match(r'sp\+(\d+)$', what)
            code = ' '.join(f'wr32(c.r[13] + {int(s[1]) + o}, 0);' for o in range(0, int(size), 4)) if s else f'c.r[{int(what[1:])}] = 0;'
            key = f'fn_{mod}_{a:08x}', f'{int(at, 16):08x}'; unset[key] = unset.get(key, '') + f'    if (g_src_clean) {{ {code} }}\n'
    clock = {f'fn_main_{a & ~1:08x}' for a in check.HELP.values()} | {
        f'fn_{m}_{a:08x}' for n, (m, a) in ds.byname.items() if re.match(r'MIi?_Cpu(Clear|Copy|Fill)|memcpy$|memset$', n)}
    turn = 'if (--c.budget < 0)'; still = 'if (!g_src_clean && --c.budget < 0)'

    def body(q):
        if q[1] not in T and q[1] not in clock: return q[0]
        s = q[0].replace(turn, still); k = T.get(q[1])
        for (fn, at), code in unset.items():
            if fn == q[1]:
                s, n = re.subn(r'^    /\* ' + at + r': .*\n', lambda l: l[0] + code, s, flags=re.M)
                if n != 1: raise SystemExit(f'@unset {at}: {n} places')
        if k is not None:  # behind the gate of the hooks, which then work around the source too
            done.add(names[k]); at = s.index('\n') + 1
            s = s[:at] + f'    if (__builtin_expect(g_src_on[{k}], 0)) {{ g_src_runs[{k}]++; fn_rules_{where[names[k]]:08x}(c); return; }}\n' + s[at:]
        return s
    for f in glob.glob(gen + '/*.cpp'):
        old = s = open(f).read()
        if os.path.basename(f).startswith('rules_'): s = s.replace(turn, still)
        s = re.sub(r'^void (?:body|orig)_(fn_\w+)\(ntr::Cpu& c\) \{\n(?:.*\n)*?\}\n', body, s, flags=re.M)
        if s != old:
            inc = '#include "funcs.h"\n'
            open(f, 'w').write(s.replace(inc, inc + 'extern int g_src_clean;\nextern unsigned char g_src_on[];\nextern unsigned g_src_runs[];\n', 1))
    if done != set(names): raise SystemExit(f'not switched: {sorted(set(names) - done)[:10]}')
    open(gen + '/src_switch.cpp', 'w').write(SWITCH % (len(names), len(names), ', '.join(f'"{n}"' for n in names)))


def build():
    os.makedirs(WORK, exist_ok=True)
    if os.path.exists(WORK + '/where.json'): os.remove(WORK + '/where.json')  # written again only when the game is built
    where = compile_all(); new = WORK + '/gen.new'; shutil.rmtree(new, ignore_errors=True)
    run(B + '/cmake-rel-ie1/recompiler/ntr-recomp', WORK + '/manifest.tsv', new); switch(where, new)
    for f in glob.glob(new + '/*'):  # a file that did not change keeps its date, so it is not compiled again
        o = os.path.join(GEN, os.path.basename(f))
        if os.path.exists(o) and open(o, 'rb').read() == open(f, 'rb').read(): shutil.copystat(o, f)
    shutil.rmtree(GEN, ignore_errors=True); os.rename(new, GEN)
    if not os.path.exists(GAME + '/CMakeCache.txt'):
        raise SystemExit(f'configure {GAME} once, like cmake-rel-ie1 but with -DNTR_GENERATED_DIR={GEN}')
    subprocess.run(['cmake', '--build', GAME, '-j4'], check=True); json.dump(where, open(WORK + '/where.json', 'w'))


def start(save, d, extra):
    import drive
    s = d + '/g.sav'; shutil.copy(save, s)
    env = {'NTR_3D_SCALE': '1', 'NTR_NATIVE_2D': '1', 'NTR_RTC': '2026-12-31 12:00:00', 'NTR_3D_THREADS': '1', 'NTR_3D_SHARE_SMALL': '0',
           'NTR_SOURCE_CLEAN': '1', **extra}
    return drive.Game(GAME + '/game/ie1', d, s, env)


def record(tag, save, frames, seed, lines):
    """The bot is not the same twice, so its keys are kept once and played again."""
    random.seed(seed); keys = []
    with tempfile.TemporaryDirectory(dir=WORK) as d:
        g = start(save, d, {}); step = g.step

        def keep(k='-', x=-1, y=-1):
            step(k, x, y); keys.append((k, x, y))
            if len(keys) >= frames or g.restarts(): raise StopIteration
        g.step = keep
        try:
            for l in lines:
                for x in l.split(';'): g.run(x)
            while True: g.run('bot 600 ie1')
        except StopIteration: pass
        if g.restarts(): keys = keys[:-60]  # the game started itself again (a lost match): stop just before
        g.step = step; g.run('quit'); g.p.wait()
    json.dump(keys, open(f'{WORK}/{tag}.json', 'w')); print(len(keys), 'frames kept')


def play(tag, save, frames, names):
    keys = json.load(open(f'{WORK}/{tag}.json'))[:frames]; d = tempfile.mkdtemp(prefix='play-', dir=WORK)
    try:
        open(d + '/names', 'w').write('\n'.join(names))
        g = start(save, d, {'NTR_SCREENSHOT_FRAMES': ','.join(map(str, range(97, frames, 20))), 'NTR_SCREENSHOT': d + '/f%d.bmp',
                            'NTR_WAV': d + '/s.wav', 'NTR_SOURCE': d + '/names', 'NTR_SOURCE_OUT': d + '/runs'})
        try:
            for k in keys: g.step(*k)
            g.run('quit'); g.p.wait()
        except (EOFError, BrokenPipeError): g.p.kill(); g.p.wait(); stopped = True
        else: stopped = g.p.returncode != 0
        if stopped:
            if not names: raise SystemExit('the original stopped')
            print(f'the game stopped with {len(names)} functions from source', flush=True); return {}, names
        sha = lambda f: hashlib.sha256(open(f, 'rb').read()).hexdigest()
        h = {(int(re.findall(r'f(\d+)\.bmp', f)[0]), 'picture'): sha(f) for f in glob.glob(d + '/f*.bmp')}
        h[1 << 30, 'sound'] = sha(d + '/s.wav'); h[1 << 30, 'save'] = sha(d + '/g.sav')
        return h, [l.split()[0] for l in open(d + '/runs')]
    finally: shutil.rmtree(d)


first = lambda a, b: next((k for k in sorted(a) if a[k] != b.get(k)), None)


def compare(tag, save, frames):
    names = sorted(json.load(open(WORK + '/where.json')))
    with cf.ThreadPoolExecutor(2) as ex: (a, _), (b, ran) = ex.map(lambda n: play(tag, save, frames, n), ([], names))
    if len(a) < 3 or not ran: raise SystemExit('nothing compared')
    bad = [k for k in a if a[k] != b.get(k)]
    print(f'{tag}: {len(a) - 2} pictures ({len(set(a.values())) - 2} distinct), sound and save: {len(bad)} different, first {first(a, b)}; '
          f'{len(ran)} functions ran from source')
    json.dump(ran, open(f'{WORK}/{tag}.ran', 'w')); return not bad


def find(tag, save, frames):
    names = sorted(json.load(open(WORK + '/where.json')))
    with cf.ThreadPoolExecutor(4) as ex:
        (base, _), (b, S) = ex.map(lambda n: play(tag, save, frames, n), ([], names)); n = 2
        if first(base, b) is None: print('no difference'); return
        while len(S) > 1:
            P = [S[i * len(S) // n:(i + 1) * len(S) // n] for i in range(n)]
            R = list(ex.map(lambda p: first(base, play(tag, save, frames, p)[0]), P)); print(len(S), R, flush=True)
            at = min((r for r in R if r), default=None); hit = P[R.index(at)] if at else None  # the part that differs first
            if hit: S, n = hit, 2
            elif n >= len(S): break  # only together
            else: n = min(2 * n, len(S))
    print('found', S)


if __name__ == '__main__':
    a = sys.argv[1:]
    if a == ['build']: build()
    elif a[:1] == ['record'] and len(a) > 4: record(a[1], a[2], int(a[3]), a[4], a[5:])
    elif a[:1] == ['compare'] and len(a) == 4: sys.exit(not compare(a[1], a[2], int(a[3])))
    elif a[:1] == ['find'] and len(a) == 4: find(a[1], a[2], int(a[3]))
    else: sys.exit(__doc__)
