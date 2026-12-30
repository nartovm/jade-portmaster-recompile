"""From your own Xbox disc to the game for the R36S, on Windows.

build.bat starts this with the Python and the compiler that lie beside it. What
does not depend on the disc is in engine/, built beforehand; what does is made
here: the game's code is translated to C, compiled for the console and joined
with the engine. Nothing is installed and nothing leaves this computer.

After an error start it again: steps that are done are not repeated."""
import concurrent.futures
import hashlib
import json
import lzma
import os
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
import threading
import time

ROOT = Path(__file__).resolve().parents[1]
LOCAL = ROOT / 'local'
ENGINE = ROOT / 'engine'
UP = LOCAL / 'deps/upstream'
TOOLS = UP / 'port/third_party/xboxrecomp'
TARGET = UP / 'source/xbox-retail'
LIFT = LOCAL / 'lift'
STAGE = LOCAL / 'linux-src'
BUILD = LOCAL / 'windows-build'
EXE = '.exe' if os.name == 'nt' else ''
NEEDED = 5 << 30


class Stop(Exception):
    """Something the person at the keyboard has to know, without a traceback."""


def say(text):
    print(f'\n== {text}', flush=True)


def tool(name):
    return str(ROOT / 'compiler' / (name + EXE))


def unix_line_ends():
    """Windows would end lines its own way. The translation is compared with the one
    that was tested, byte by byte, so files are written as on Linux."""
    import builtins
    import io
    real = io.open

    def opened(file, mode='r', buffering=-1, encoding=None, errors=None, newline=None, *more, **named):
        if newline is None and 'b' not in mode and set(mode) & set('wax+'):
            newline = '\n'
        return real(file, mode, buffering, encoding, errors, newline, *more, **named)

    io.open = builtins.open = opened


def run_module(argv):
    """In a process of its own: a step of the translation, or one of our scripts."""
    sys.path[:0] = [str(LOCAL / 'deps/py'), str(ROOT / 'src'), str(TOOLS)]
    sys.dont_write_bytecode = True
    unix_line_ends()
    what, sys.argv = argv[0], argv
    if what.endswith('.py'):
        sys.path.insert(0, str(Path(what).parent))
        runpy.run_path(what, run_name='__main__')
    else:
        runpy.run_module(what, run_name='__main__', alter_sys=True)


def python(log, *argv, cwd=ROOT):
    """Runs a step and keeps what it says in local/logs/. The step's last words
    are shown when it fails."""
    path = LOCAL / 'logs' / (log + '.txt')
    path.parent.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, SANDS_PREPARE_TEST='0', PYTHONDONTWRITEBYTECODE='1')
    with path.open('w', encoding='utf-8') as out:
        code = subprocess.run([sys.executable, '-I', '-B', '-X', 'utf8', str(Path(__file__).resolve()), '--run', *map(str, argv)],
                              cwd=cwd, env=env, stdout=out, stderr=subprocess.STDOUT).returncode
    if code:
        tail = path.read_text(encoding='utf-8', errors='replace').splitlines()[-15:]
        raise Stop('\n'.join(tail) + f'\n\nThis step failed. All it said is in {path}')


def compiler_starts():
    """Before the minutes of translating: does every program of the compiler start
    here at all? A file may be missing, or an antivirus may have taken it away."""
    if os.name == 'nt':
        import ctypes
        ctypes.windll.kernel32.SetErrorMode(3)      # say it here, not in a window for each file
    for name in ('clang', 'ld.lld', 'llvm-nm', 'llvm-strip'):
        try:
            code = subprocess.run([tool(name), '--version'], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                  stderr=subprocess.DEVNULL).returncode
        except OSError as error:
            code = error
        if code:
            raise Stop(f'compiler\\{name}.exe does not start here ({code if isinstance(code, OSError) else hex(code & 0xffffffff)}).\n'
                       'Unpack the whole archive again, and look whether an antivirus program has put a file of it aside.')


def memory():
    """The computer's memory in bytes."""
    if os.name != 'nt':
        return os.sysconf('SC_PAGE_SIZE') * os.sysconf('SC_PHYS_PAGES')
    import ctypes

    class Status(ctypes.Structure):
        _fields_ = [('length', ctypes.c_ulong), ('load', ctypes.c_ulong)] + [
            (n, ctypes.c_ulonglong) for n in ('total', 'free', 'page', 'page_free', 'virtual', 'virtual_free', 'extended')]
    status = Status(length=ctypes.sizeof(Status))
    ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status))
    return status.total


def find_disc(given):
    """The image named on the command line, or the only one that lies near."""
    if given:
        disc = Path(given)
        if not disc.is_file():
            raise Stop(f'No such file: {disc}')
        return disc
    near = [p for folder in (ROOT, ROOT.parent) for p in sorted(folder.iterdir())
            if p.is_file() and (p.suffix.lower() == '.iso' or p.suffix.lower() == '.zip' and p.stat().st_size > 1 << 30)]
    if len(near) == 1:
        return near[0]
    if near:
        raise Stop('There are several disc images here:\n' + '\n'.join(f'  {p}' for p in near) +
                   '\nDrag the right one onto build.bat.')
    raise Stop('No disc image. Put the .iso of your own Xbox disc into this folder and start build.bat again,\n'
               'or drag the .iso onto build.bat.')


def bring_disc(given):
    if (LOCAL / 'xbox-retail/default.xbe').exists():
        print('Already taken from the disc')
        return
    disc = find_disc(given)
    print(disc)
    sys.path.insert(0, str(ROOT / 'tools'))
    import import_disc
    import zipfile
    import zlib
    if not import_disc.bare(disc) and not zipfile.is_zipfile(disc):
        raise Stop(f'Neither an .iso nor a .zip: {disc}')
    try:
        import_disc.import_disc(disc, LOCAL / 'xbox-retail')
    except (ValueError, zipfile.BadZipFile, EOFError, zlib.error) as error:
        raise Stop(f'{disc.name}: {error}')


def translate():
    if (LIFT / '.done').exists():
        print('Already translated')
        return
    xbe, out = LOCAL / 'xbox-retail/default.xbe', LIFT
    out.mkdir(parents=True, exist_ok=True)
    d = out / 'disasm'
    steps = (
        ('what is in the program', TOOLS, 'tools.xbe_parser', xbe, '--json', out / 'analysis.json'),
        ('finding its routines', TOOLS, 'tools.disasm', xbe, '-o', d, '--analysis-json', out / 'analysis.json', '--force',
         '--seed-functions', TARGET / 'seed_functions.json'),
        ('recognising libraries', TOOLS, 'tools.func_id', xbe, '--functions', d / 'functions.json', '--strings', d / 'strings.json',
         '--xrefs', d / 'xrefs.json', '-o', out / 'func_id'),
        ('how routines are called', TOOLS, 'tools.abi_analysis', xbe, '--disasm-dir', d, '--func-id-dir', out / 'func_id',
         '--output-dir', out / 'abi'),
        ('sorting', TOOLS, UP / 'tools/sort-functions.py', xbe, '--recomp', out, '-o', out / 'folders.json'),
        ('writing C, the longest step', TOOLS, 'tools.recomp', xbe, '--game-name', 'PoP SoT xbox-retail', '--all', '--split', '250',
         '--gen-dir', out / 'gen', '--folders', out / 'folders.json', '--disasm-dir', d, '--func-id-dir', out / 'func_id',
         '--abi-dir', out / 'abi', '--exclude-manual', TARGET / 'target_hooks.c'))
    for number, (what, cwd, *argv) in enumerate(steps, 1):
        print(f'  {number}/{len(steps)} {what}', flush=True)
        python(f'translate-{number}', *argv, cwd=cwd)
    (LIFT / '.done').touch()


def digest(*parts):
    h = hashlib.sha256()
    for part in parts:
        h.update(part if isinstance(part, bytes) else str(part).encode())
    return h.hexdigest()


def compile_game(plan):
    """engine.json has the command of every file, as the engine's own build ran it."""
    BUILD.mkdir(parents=True, exist_ok=True)
    profile = BUILD / 'sands.profdata'
    data = lzma.decompress((ROOT / 'src/sands.profdata.xz').read_bytes())
    if not profile.exists() or profile.read_bytes() != data:
        profile.write_bytes(data)
    # The headers, the profile and our passes of the compiler go into every file.
    common = sorted((STAGE / 'gen').rglob('*.h')) + [p for p in sorted((ROOT / 'compiler').iterdir())
                                                     if p.stem in ('guest_addr', 'code_ahead', 'localize_fp')]
    headers = digest(*(p.read_bytes() for p in common), json.dumps(plan['flags']), data)
    units = [(STAGE / name, BUILD / 'obj' / (name.replace('/', '_') + '.o'), plan['flags'][kind]) for name, kind in plan['units']]
    todo = []
    for src, obj, flags in units:
        stamp = digest(src.read_bytes(), headers, *flags)
        mark = obj.with_suffix('.sum')
        if not obj.exists() or not mark.exists() or mark.read_text() != stamp:
            todo.append((src, obj, flags, mark, stamp))
    (BUILD / 'obj').mkdir(exist_ok=True)
    todo.sort(key=lambda t: -t[0].stat().st_size)
    jobs = int(os.environ.get('JOBS') or max(1, min(os.cpu_count() or 1, (memory() - (2 << 30)) // (400 << 20))))
    print(f'{len(todo)} of {len(units)} files to compile, {jobs} at a time')
    done, lock, began = 0, threading.Lock(), time.time()

    def one(job):
        nonlocal done
        src, obj, flags, mark, stamp = job
        mark.unlink(missing_ok=True)
        # Relative paths: a folder may have a long name, or letters a compiler does not expect.
        argv = [tool('clang'), *(f.replace('{plugin}', '../../compiler').replace('{profile}', 'sands.profdata')
                                 .replace('{stage}', '../linux-src').replace('{engine}', '../../engine')
                                 .replace('{upstream}', '../deps/upstream').replace('{src}', '../../src') for f in flags),
                '-c', '../linux-src/' + src.relative_to(STAGE).as_posix(), '-o', 'obj/' + obj.name]
        result = subprocess.run(argv, cwd=BUILD, capture_output=True)
        if result.returncode:
            raise Stop(f'{src.name}:\n' + result.stderr.decode('utf-8', 'replace')[:2000])
        mark.write_text(stamp)
        with lock:
            done += 1
            print(f'\r  {done}/{len(todo)}, {time.time() - began:.0f} s', end='', flush=True)

    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        futures = [pool.submit(one, job) for job in todo]
        try:
            for future in concurrent.futures.as_completed(futures):
                future.result()
        except BaseException:
            pool.shutdown(cancel_futures=True)
            raise
    if todo:
        print()
    return {name: 'obj/' + obj.name for (name, _), (_, obj, _) in zip(plan['units'], units)}


def link(plan, objects):
    sys.path.insert(0, str(ROOT / 'src'))
    import fast_entry
    os.chdir(BUILD)
    names, count = fast_entry.missing(tool('llvm-nm'), list(objects.values()))
    if count < 14000:
        raise Stop(f'Only {count} routines came out of the compiler')
    Path('fast_entry.S').write_text(fast_entry.text(names), newline='\n')
    subprocess.run([tool('clang'), *plan['assembler'], '-c', 'fast_entry.S', '-o', 'obj/fast_entry.o'], check=True)
    argv = []
    for word in plan['link']:
        if word.startswith('{unit}'):
            argv.append(objects[word[6:]])
        elif word == '{fast_entry}':
            argv.append('obj/fast_entry.o')
        else:
            argv.append(word.replace('{engine}', '../../engine'))
    # A command line on Windows has a limit; a file has none.
    Path('link.rsp').write_text('\n'.join(f'"{a}"' for a in argv), encoding='utf-8', newline='\n')
    subprocess.run([tool('ld.lld'), '-o', 'sands', '@link.rsp'], check=True)
    os.chdir(ROOT)
    return BUILD / 'sands'


def main(argv):
    began = time.time()
    plan = json.loads((ENGINE / 'engine.json').read_text(encoding='utf-8'))
    print(f'Prince of Persia: The Sands of Time for the R36S, version {(ROOT / "VERSION").read_text().strip()}')
    if not (LOCAL / 'xbox-retail/default.xbe').exists() and shutil.disk_usage(ROOT).free < NEEDED:
        raise Stop('Not enough room: this needs 5 GB on this disk')
    if os.name == 'nt' and len(str(ROOT)) > 140:
        raise Stop(f'The path of this folder is too long for Windows:\n{ROOT}\nMove it to a short one, such as C:\\sands')
    compiler_starts()
    say('1/5 Your disc')
    bring_disc(argv[0] if argv else None)
    say('2/5 Translating the game\'s code from x86 to C, a few minutes')
    translate()
    say('3/5 Our changes to it')
    python('prepare', ROOT / 'src/prepare.py')
    say('4/5 Compiling for the console, a few minutes')
    objects = compile_game(plan)
    game = link(plan, objects)
    say('5/5 The port')
    sys.path.insert(0, str(ROOT / 'toolchain'))
    import package
    dist = package.package(game, ENGINE / 'libSDL3.so.0', tool('llvm-strip'), ROOT)
    built = hashlib.sha256((dist / 'ports/sandsoftime/sands.aarch64').read_bytes()).hexdigest()
    print('This is the very program that was tested.' if built == plan['sha256'] else
          'This is not the program that was tested: please say so in an issue.')
    say(f'Done in {(time.time() - began) / 60:.0f} min')
    print(f'Copy what is in\n  {dist / "ports"}\ninto the folder "ports" on the card of the console.\n'
          'It has the game in it: it is for your own console and for nobody else.')
    return dist / 'ports'


if __name__ == '__main__':
    if sys.argv[1:2] == ['--run']:
        run_module(sys.argv[2:])
        sys.exit()
    try:
        folder = main(sys.argv[1:])
        if os.name == 'nt' and not os.environ.get('SANDS_QUIET'):
            os.startfile(folder)
    except Stop as stop:
        print(f'\n{stop}', file=sys.stderr)
        sys.exit(1)
    except OSError as error:                # a full disk, a file somebody else holds, a path too long
        print(f'\nWindows did not allow it: {error}\n'
              'Is there room on the disk? Is one of these files or folders open in another program?\n'
              'A short path helps too, such as C:\\sands. Then start build.bat again.', file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        sys.exit('\nStopped. Start it again to go on from here.')
