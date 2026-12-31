#!/usr/bin/env python3
"""probar.py [todo] [-j n] [-k text] : all the checks of the PC bench, one line each; ends with 1 if any fails

../build.sh probar builds the three benches and runs this in the container. Without "todo" it is the short round. -k keeps
the cases with that text in their name (or one of several, with commas between). The logs of those that fail stay in build/dreamcast/pruebas.
"""
import argparse, os, re, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.environ.get("OUT") or os.path.join(HERE, "../../build/dreamcast")
LOGS = os.path.join(OUT, "pruebas")
PORT = {"video.c", "sound.c", "load.c", "kernel.c", "train.c", "tour.c", "force.c"}
SELECT, FIGHT, ENDING, BONUS = "G1.1", "G1.2", "G1.8", "G1.9"
# pictures that wait for the disc in fights, known on 2026-12-31; every other case has none. Lower them when they get better
HEAVY_WAITS = {}
ARCADE_WAITS = {11: 6, 12: 4, 13: 5}
NEW_WAITS = 0
# event mode: both ready, a few blows by player 1 or none, and nobody touches anything until the time is over
TIME_OVER = """
0 0 0 0 0; 800 0 0 1000 0; 804 0 0 0 0; 830 8 0 0 0; 837 8 10 0 4; 841 0 0 0 0; 859 1 0 0 0; 866 1 10 0 2; 870 0 0 0 0; 886 4 4 0
0; 893 4 4 0 4; 897 0 0 0 0; 913 2 2 0 0; 920 2 42 0 4; 924 0 0 0 0; 935 8 4 0 0; 942 8 4 400 2; 946 0 0 0 0; 955 0 4 0 0; 962 10
4 400 0; 966 0 0 0 0; 975 4 0 0 0; 982 4 0 0 8; 986 0 0 0 0; 1001 0 2 0 0; 1008 0 2 0 8; 1012 0 0 0 0; 1028 8 4 0 0; 1035 48 14 0
0; 1039 0 0 0 0; 1051 4 2 0 0; 1058 4 2 0 2; 1062 0 0 0 0; 1077 2 0 0 0; 1084 2 40 0 8; 1088 0 0 0 0; 1100 0 0 0 0; 1200 8 0 0 0;
1290 0 0 0 0; 1300 10 0 0 0; 1304 0 0 0 0; 1345 8 0 0 0; 1355 0 0 0 0; 1365 40 0 0 0; 1369 0 0 0 0; 1410 8 0 0 0; 1420 0 0 0 0;
1430 10 0 0 0; 1434 0 0 0 0; 1475 8 0 0 0; 1485 0 0 0 0; 1495 40 0 0 0; 1499 0 0 0 0; 1540 8 0 0 0; 1550 0 0 0 0; 1560 10 0 0 0;
1564 0 0 0 0; 1605 8 0 0 0; 1615 0 0 0 0; 1625 40 0 0 0; 1629 0 0 0 0; 1670 8 0 0 0; 1680 0 0 0 0; 1690 10 0 0 0; 1694 0 0 0 0;
1735 8 0 0 0; 1745 0 0 0 0; 1755 40 0 0 0; 1759 0 0 0 0; 1800 8 0 0 0; 1810 0 0 0 0; 1820 10 0 0 0; 1824 0 0 0 0; 1865 8 0 0 0;
1875 0 0 0 0; 1885 40 0 0 0; 1889 0 0 0 0; 1930 8 0 0 0; 1940 0 0 0 0"""
TIE_FROM = 1300      # without what comes after this frame it is a tie
TIE_WAITS = {(5, 6): 2, (6, 16): 2}
STAGE_PAIRS = ((2, 11), (1, 4), (8, 9), (16, 17), (7, 2), (20, 12), (10, 3))


def script(seed, frames, two=0, quiet=0):
    """random play, always the same for a seed (../game/tools/mkin.py); quiet: no Start after the select, which opens the menus of train.c"""
    path = os.path.join(LOGS, f"entrada-{seed}-{frames}-{two}{quiet}.txt")
    if not os.path.exists(path):
        with open(path, "w") as f:
            subprocess.run([sys.executable, "-B", os.path.join(HERE, "../game/tools/mkin.py"), str(seed), str(frames), str(two)], stdout=f, check=True)
        if quiet:
            with open(path) as f:
                lines = [x.split() for x in f]
            with open(path, "w") as f:
                for at, p1, p2, system, kicks in lines:
                    print(at, p1, p2, system if int(at) < 1100 else "0", kicks, file=f)
    return path


def time_over(tie):
    path = os.path.join(LOGS, f"entrada-0-{int(tie)}.txt")
    lines = [x.strip() for x in TIME_OVER.replace("\n", " ").split(";")]
    if tie:
        lines = [x for x in lines if int(x.split()[0]) < TIE_FROM] + [f"{TIE_FROM} 0 0 0 0"]
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")
    return path


class Case:
    """one run of a bench, and what it must show: scenes to go through, exact pictures, at most `waits` pictures held in fights"""

    def __init__(self, name, frames, *args, seed=None, two=0, quiet=0, env=None, bench="le", scenes=(FIGHT,), exact=False, waits=None, shows=0):
        self.name, self.frames, self.bench, self.scenes, self.exact, self.waits, self.shows = name, frames, bench, scenes, exact, waits, shows
        self.args = list(args) + ["-g", os.path.join(OUT, "gfx.bin"), "-q" if exact else "-Q", "-a"]
        if seed is not None:
            self.args += ["-i", script(seed, frames, two, quiet)]
        self.env = dict(env or {}, PGLOG="1", SPARES="90")       # 90: what the console has with 240 lines

    def run(self):
        log = os.path.join(LOGS, re.sub(r"\W+", "-", self.name) + ".log")
        with open(log, "wb") as f:
            code = subprocess.run([os.path.join(OUT, "game-" + self.bench), str(self.frames)] + self.args, stdout=subprocess.DEVNULL, stderr=f,
                                  env=dict(os.environ, **self.env)).returncode
        last, seen, inexact, held, elsewhere, shows, bad = 0, set(), 0, 0, 0, set(), []
        with open(log, errors="replace") as f:
            for line in f:
                w = line.split()
                if line.startswith("VD "):
                    last = int(w[1])
                    seen.add(".".join(w[2].split(".")[:2]))
                    inexact += w[4] != "0" or w[6] != "0"
                elif line.startswith("FROZEN "):
                    if w[2].startswith(FIGHT + "."):
                        held += 1
                    else:
                        elsewhere += 1
                elif line.startswith("SHOW "):
                    shows.add(w[1])
                elif line.startswith(("FATAL", "SIGNAL", "UNALIGNED")) or line.startswith("BOUNDS") and w[1].split(":")[0] in PORT:
                    bad.append(line.strip())          # the game's own tables are read past their end, as on the board
        why = bad[:3]
        if code:
            why.append(f"terminó con código {code}")
        if last != self.frames:
            why.append(f"llegó al cuadro {last} de {self.frames}")
        if set(self.scenes) - seen:
            why.append("no pasó por " + ", ".join(sorted(set(self.scenes) - seen)))
        if self.exact and inexact:
            why.append(f"{inexact} imágenes distintas de la referencia")
        if self.waits is not None and held > self.waits:
            why.append(f"{held} imágenes esperaron al disco en pelea (tope {self.waits})")
        if len(shows) < self.shows:
            why.append(f"{len(shows)} de {self.shows} demostraciones")
        if not why:
            os.remove(log)
        note = f"{self.frames} cuadros"
        if self.exact:
            note += ", imagen exacta"
        elif self.bench == "le":
            note += f", esperas: {held} en pelea, {elsewhere} fuera"
        return why, note


class Twin:
    """the arcade's byte order against the console's: same game, frame by frame"""

    def __init__(self, name, frames, seed, two=0):
        self.name, self.frames, self.args = name, frames, [str(frames), "-i", script(seed, frames, two)]

    def run(self):
        benches = [["qemu-ppc", os.path.join(OUT, "game-be")], [os.path.join(OUT, "game-le")]]
        p = [subprocess.Popen(b + self.args, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL) for b in benches]
        n, why = 0, []
        for n, (a, b) in enumerate(zip(*(x.stdout for x in p)), 1):
            if a != b:
                why = ["primera diferencia (arcade / consola):", a.decode().strip(), b.decode().strip()]
                break
        for x in p:
            if why:
                x.kill()
            x.stdout.close()
            code = x.wait()
            if code and not why:
                why.append(f"{os.path.basename(x.args[-4])} terminó con código {code}")
        if not why and n != self.frames:
            why.append(f"{n} cuadros de {self.frames}")
        return why, f"{self.frames} cuadros iguales"


EVENT_TIME = {"EVENT": "1", "TRAIN": "20:0 21:0 22:1"}


def short_round():
    yield Twin("arcade = consola, un jugador", 4000, 11)
    yield Twin("arcade = consola, dos jugadores", 4000, 12, 1)
    yield Case("accesos a memoria, pelea", 4000, seed=11, bench="san")
    yield Case("accesos a memoria, lo nuevo", 3000, env={"TOUR": "4"}, bench="san")
    yield Case("imagen, super de Ibuki en su escenario", 2600, seed=11, env={"STAGE": "7", "PAIR": "17,7", "SUPER": "2"}, exact=True)
    yield Case("imagen, supers de la pelea pesada 6", 1700, env={"TOUR": "1", "FROM": "5"}, exact=True)       # the background changes colours
    yield Case("demostración sola", 3000, scenes=())
    yield Case("bonus del auto", 5000, "-f", "2", "0", seed=11, scenes=(FIGHT, BONUS))
    yield Case("final de un peleador", 5000, "-f", "10", "2", seed=11, scenes=(FIGHT, ENDING))
    yield Case("pelea pesada 1", 3600, env={"TOUR": "1"}, waits=0)
    yield Case("se acaba el tiempo, Necro y Hugo", 7900, "-i", time_over(False), env=dict(EVENT_TIME, PAIR="5,6"), waits=0)
    yield Case("survival", 3000, seed=11, quiet=1, env={"TRAIN": "x", "SURVIVAL": "1"})


def long_round():
    for seed in range(13, 19):
        yield Twin(f"arcade = consola, partida {seed}", 12000, seed, seed & 1)
    for match in (0, 5):
        yield Case(f"accesos a memoria, pelea pesada {match + 1}", 5200, env={"TOUR": "1", "FROM": str(match)}, bench="san")
    for stage in range(21):
        pair = STAGE_PAIRS[stage % len(STAGE_PAIRS)]
        yield Case(f"imagen, escenario {stage}", 2700, seed=11, exact=True,
                   env={"STAGE": str(stage), "PAIR": "%d,%d" % pair, "SUPER": str(stage % 3 + 1), "KO": "2300"})
    for match, frames in ((0, 2700), (2, 2600), (4, 2400), (8, 2900), (11, 2930)):
        yield Case(f"imagen, supers de la pelea pesada {match + 1}", frames, env={"TOUR": "1", "FROM": str(match)}, exact=True)
    for match in range(1, 12):
        yield Case(f"pelea pesada {match + 1}", 5200, env={"TOUR": "1", "FROM": str(match)}, waits=HEAVY_WAITS.get(match + 1, 0))
    for a, b in ((6, 5), (6, 16), (16, 6), (17, 6)):
        yield Case(f"se acaba el tiempo, {a} contra {b}", 7900, "-i", time_over(False), env=dict(EVENT_TIME, PAIR=f"{a},{b}"), waits=0)
    for a, b in ((5, 6), (6, 16), (4, 9), (17, 5)):
        yield Case(f"empate y jueces, {a} contra {b}", 7900, "-i", time_over(True), env=dict(EVENT_TIME, PAIR=f"{a},{b}"), waits=TIE_WAITS.get((a, b), 0))
    yield Case("bonus de los balones", 5000, "-f", "5", "0", seed=11, scenes=(FIGHT, BONUS))
    for who in range(21):
        yield Case(f"final {who}", 9000, "-f", "10", str(who), seed=11, scenes=(FIGHT, ENDING))
    for seed in (11, 12, 13):
        yield Case(f"arcade completo {seed}", 32500, "-f", "-2", "0", seed=seed, scenes=(FIGHT, BONUS, ENDING), waits=ARCADE_WAITS[seed])
    yield Case("lo nuevo, entero", 40000, env={"TOUR": "4"}, waits=NEW_WAITS, shows=18)


def main():
    a = argparse.ArgumentParser()
    a.add_argument("what", nargs="?", choices=("rapido", "todo"), default="rapido")
    a.add_argument("-j", type=int, default=max(1, (os.cpu_count() or 2) // 2))
    a.add_argument("-k", default="")
    a = a.parse_args()
    os.makedirs(LOGS, exist_ok=True)
    for name in os.listdir(LOGS):               # only what this program writes
        if name.endswith(".log") or re.fullmatch(r"entrada-[\d-]+\.txt", name):
            os.remove(os.path.join(LOGS, name))
    cases = [c for c in list(short_round()) + (list(long_round()) if a.what == "todo" else []) if any(k in c.name for k in a.k.split(","))]
    if not cases:
        sys.exit(f"Ninguna prueba se llama así: {a.k}")
    began, failed = time.time(), 0

    def timed(case):
        t = time.time()
        return case, *case.run(), time.time() - t

    with ThreadPoolExecutor(a.j) as pool:
        for case, why, note, took in pool.map(timed, sorted(cases, key=lambda c: -c.frames)):
            print(f"{'FALLA' if why else 'bien '}  {case.name}: {why[0] if why else note} ({took:.0f} s)", flush=True)
            for line in why[1:]:
                print("       " + line)
            failed += bool(why)
    print(f"\n{len(cases) - failed} bien, {failed} con fallas, {time.time() - began:.0f} s." + (" Registros: build/dreamcast/pruebas/" if failed else ""))
    sys.exit(1 if failed else 0)


main()
