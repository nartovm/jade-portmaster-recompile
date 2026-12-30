#!/usr/bin/env python3
"""The archive for Windows, dist-kit/sands-of-time-VERSION-windows.zip:
  python3 toolchain/make-kit.py
Run it after build.sh, on the same computer. Most of a build has nothing to do
with the disc: the engine, SDL, the shaders of the engine. They are taken from
that build as they are, so nobody has to compile them again. The rest of the
archive is this repository, the translator, a compiler and Python.

Nothing that comes from the disc may be in it. Files are taken by name, never by
folder of a build, and check-kit.py then looks at every one of them."""
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[1]
REPO = ROOT.parent
LOCAL = ROOT / 'local'
UP = LOCAL / 'deps/upstream'
HOST = LOCAL / 'deps/host'
BUILD = LOCAL / 'game-build'
STAGE = LOCAL / 'linux-src'
CACHE = LOCAL / 'kit-downloads'
sys.path[:0] = [str(ROOT / 'toolchain'), str(ROOT / 'src')]
import package

MSYS = 'https://repo.msys2.org/mingw/clang64/mingw-w64-clang-x86_64-'
# The compiler for Windows: LLVM 21.1.8 as MSYS2 builds it. The one from llvm.org
# cannot load the passes of this port. The C++ headers and the C library are only
# for building those passes here.
COMPILER = (
    'clang-21.1.8-4', 'clang-libs-21.1.8-4', 'llvm-21.1.8-4', 'llvm-libs-21.1.8-4',
    'llvm-tools-21.1.8-4', 'lld-21.1.8-4', 'compiler-rt-21.1.8-4', 'libc++-21.1.8-1',
    'libunwind-21.1.8-1', 'zlib-1.4-3', 'zstd-1.6.0-1',
    'headers-git-13.0.0.r380.gb83511db8-1', 'crt-git-13.0.0.r380.gb83511db8-1',
    'libwinpthread-14.0.0.r777.g38da246f8-2', 'winpthreads-14.0.0.r777.g38da246f8-2',
)
SUMS = ROOT / 'toolchain/make-kit.sums'
PROGRAMS = ('clang.exe', 'ld.lld.exe', 'llvm-nm.exe', 'llvm-strip.exe')
LIBRARIES = ('libLLVM-21.dll', 'libclang-cpp.dll', 'libc++.dll', 'libunwind.dll', 'libwinpthread-1.dll', 'zlib1.dll', 'libzstd.dll')
# Python as MSYS2 builds it, with the same compiler. The one from python.org comes
# with a library of Microsoft's that is not free, vcruntime140.dll.
PYTHON = ('python-3.14.11-1', 'python-capstone-5.0.6-4', 'libffi-3.8.3-1', 'xz-5.8.5-1', 'zlib-1.4-3')
PYTHON_DLLS = ('libpython3.14.dll', 'libffi-8.dll', 'liblzma-5.dll', 'libz-1.dll')
PYTHON_PARTS = ('_bisect', '_blake2', '_csv', '_ctypes', '_heapq', '_json', '_lzma', '_md5', '_pickle', '_queue', '_random',
                '_sha1', '_sha2', '_sha3', '_statistics', '_struct', 'array', 'binascii', 'math', 'select', 'zlib')
# Of its library, what a build has no use for.
PYTHON_LEFT = {'EXTERNALLY-MANAGED', 'Tools', '__pycache__', '_pyrepl', 'asyncio', 'curses', 'dbm', 'ensurepip', 'idlelib',
               'lib-dynload', 'pydoc_data', 'site-packages', 'sqlite3', 'test', 'tkinter', 'turtledemo', 'unittest', 'venv',
               'wsgiref', 'xmlrpc', 'antigravity.py', 'pydoc.py', 'turtle.py', 'this.py'}
PASSES = ('guest_addr', 'code_ahead', 'localize_fp')
# What every Windows 10 and 11 has. Wine has more, zlib1.dll among it, and so hid
# that the compiler could not start without it.
WINDOWS = re.compile(r'(api-ms-win-[\w-]+|advapi32|bcrypt|bcryptprimitives|crypt32|dbghelp|gdi32|kernel32|msvcrt|ntdll|ole32|oleaut32|'
                     r'pathcch|psapi|rpcrt4|shell32|shlwapi|ucrtbase|user32|version|winmm|ws2_32)\.dll', re.I)


def run(*argv, **more):
    return subprocess.run([str(a) for a in argv], check=True, **more)


def text_of(*argv, **more):
    return run(*argv, stdout=subprocess.PIPE, text=True, **more).stdout


def fetch(url):
    """A download is what it was the first time, or it is not used."""
    name = url.rsplit('/', 1)[1]
    dest = CACHE / name
    CACHE.mkdir(parents=True, exist_ok=True)
    if not dest.exists():
        with urllib.request.urlopen(urllib.request.Request(url.replace('+', '%2B'), headers={'User-Agent': 'curl/8'})) as src, \
                dest.with_suffix('.part').open('wb') as out:
            shutil.copyfileobj(src, out)
        dest.with_suffix('.part').rename(dest)
    known = dict(reversed(line.split()) for line in SUMS.read_text().splitlines()) if SUMS.exists() else {}
    digest = hashlib.sha256(dest.read_bytes()).hexdigest()
    if known.get(name) != digest:
        raise SystemExit(f'{name}: SHA-256 {digest} is not the one in {SUMS.name}')
    return dest


def unpacked(names, folder):
    """Packages of MSYS2 in one folder."""
    into = CACHE / folder
    stamp = into / '.unpacked'
    archives = [fetch(f'{MSYS}{name}-any.pkg.tar.zst') for name in names]
    if not stamp.exists() or stamp.read_text() != str(names):
        shutil.rmtree(into, ignore_errors=True)
        into.mkdir()
        for archive in archives:
            run('tar', '-xf', archive, '-C', into, 'clang64')
        stamp.write_text(str(names))
    return into / 'clang64'


def commands(target):
    env = dict(os.environ, PATH=f'{HOST}/usr/bin:' + os.environ['PATH'], LD_LIBRARY_PATH=f'{HOST}/usr/lib/x86_64-linux-gnu')
    lines = text_of('ninja', '-C', BUILD, '-t', 'commands', target, env=env).splitlines()
    deps = text_of('ninja', '-C', BUILD, '-t', 'deps', env=env)
    return lines, deps


def copy(src, dest):
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src, dest)


class Kit:
    def __init__(self, out):
        self.out = out
        self.lines, self.deps = commands('sands')

    # --- the engine ---------------------------------------------------------

    def units(self):
        """The files made from the disc, and the flags each is compiled with."""
        flags, units = {}, []
        for line in self.lines:
            words = shlex.split(line)
            if '-c' not in words or 'lifted.dir' not in line:
                continue
            src = Path(words[words.index('-c') + 1])
            kept, skip = [], False
            for word in words[1:]:
                if skip:
                    skip = False
                elif word in ('-MF', '-MT', '-o', '-c'):
                    skip = True
                elif word not in ('-MD', '-MMD') and not word.startswith(('--sysroot', '--gcc-toolchain')):
                    kept.append(self.place(word))
            kept += ['-nostdinc', '-isystem', '{engine}/include/clang', '-isystem', '{engine}/include/linux']
            kind = next((k for k, v in flags.items() if v == kept), None)
            if kind is None:
                kind = f'{len(flags)}'
                flags[kind] = kept
            units.append((src.relative_to(STAGE).as_posix(), kind))
        return flags, units

    @staticmethod
    def place(word):
        """The paths of this computer become places in the archive."""
        word = re.sub(r'-fpass-plugin=.*/(\w+)\.so$', r'-fpass-plugin={plugin}/\1.dll', word)
        word = re.sub(r'-fprofile-use=.*', '-fprofile-use={profile}', word)
        for path, name in ((STAGE, '{stage}'), (UP, '{upstream}'), (LOCAL / 'deps/SDL3-3.4.18', '{engine}/include/sdl'),
                           (ROOT / 'src', '{src}'), (BUILD, '{engine}/include/build')):
            word = word.replace(str(path), name)
        if str(ROOT) in word:
            raise SystemExit(f'A path of this computer in a flag: {word}')
        return word

    def headers(self):
        """Headers of the C library and the compiler that those files include."""
        found = set()
        for block in self.deps.split('\n\n'):
            if 'lifted.dir' in block.split('\n', 1)[0]:
                found.update(os.path.normpath(BUILD / p.strip()) for p in block.split('\n')[1:] if p.strip())
        clang = text_of('clang-21', '-print-resource-dir').strip()
        clang = os.path.realpath(clang) + '/include/'
        places = ((clang, 'clang'), (f'{HOST}/usr/aarch64-linux-gnu/include/', 'linux'), (f'{HOST}/usr/include/', 'linux'))
        for path in sorted(found):
            real = os.path.realpath(path)
            if path.startswith((str(STAGE), str(UP), str(ROOT / 'src'))):
                continue                                    # made there from what is in the archive
            for prefix, name in places:
                for form in (path, real):
                    if form.startswith(prefix):
                        copy(path, self.out / 'engine/include' / name / form[len(prefix):])
                        break
                else:
                    continue
                break
            else:
                if not path.endswith(('.profdata', '.so')):
                    raise SystemExit(f'A header from nowhere: {path}')

    def link(self):
        """The command of the linker itself, with the lifted files left open."""
        line = self.lines[-1].removeprefix(': && ').removesuffix(' && :')
        said = subprocess.run(['bash', '-c', line + ' -###'], cwd=BUILD, check=True, capture_output=True, text=True).stderr
        words = shlex.split(said.strip().splitlines()[-1])[1:]
        out, engine, number, skip = [], self.out / 'engine', 0, False
        units = {}
        for word in words:
            if skip:
                skip = False
                continue
            path = Path(os.path.normpath(BUILD / word))
            if word in ('-o', '--dependency-file'):
                skip = True
            elif word.startswith(('--sysroot', '--dependency-file', '-L')):
                continue
            elif word.startswith('-l'):
                # Ours to name: only which library has which function.
                name = {'-lgcc': None, '-lpthread': None, '-ldl': None}.get(word, word[2:])
                if name:
                    out.append(f'{{engine}}/system/lib{name}.so')
            elif 'lifted.dir' in word:
                src = re.sub(r'^.*lifted\.dir', '', word).removesuffix('.o')
                units[word] = Path(src).relative_to(STAGE).as_posix()
                out.append('{unit}' + units[word])
            elif word.endswith('fast_entry.S.o'):
                out.append('{fast_entry}')
            elif word.endswith('libSDL3.so.0'):
                copy(path, engine / 'libSDL3.so.0')
                out.append('{engine}/libSDL3.so.0')
            elif word.endswith(('.o', '.a')):
                number += 1
                dest = engine / 'lib' / f'{number:03}-{path.name.removeprefix("lib")}'
                dest.parent.mkdir(parents=True, exist_ok=True)
                # An archive names the files in it, and those names have paths.
                if word.endswith('.a'):
                    self.pack(path, dest)
                else:
                    copy(path, dest)
                out.append('{engine}/' + dest.relative_to(engine).as_posix())
            elif word != '--build-id':
                out.append(word.replace('\\$', '$'))
        # A library is loaded once, wherever it is named again.
        seen, once = set(), []
        for word in out:
            if '/system/' in word:
                if word in seen:
                    continue
                seen.add(word)
            once.append(word)
        return once

    @staticmethod
    def pack(src, dest):
        run('llvm-ar-21', '--format=gnu', 'qcsLD', dest, src)

    def system(self):
        """Libraries of the console with nothing in them: the names, versions and
        sizes that the linker asks about. The real ones are on the console."""
        want = {}
        files = [BUILD / 'sands', LOCAL / 'deps/sdl-build/libSDL3.so.0']
        for file in files:
            for symbol in self.symbols(file):
                if symbol['shndx'] == 'UND' or file is files[0]:
                    want.setdefault((symbol['name'], symbol['version']), symbol)
        libs = {'stdc++': 'libstdc++.so.6.0.33', 'm': 'libm.so.6', 'gcc_s': 'libgcc_s.so.1', 'c': 'libc.so.6',
                'ld': 'ld-linux-aarch64.so.1'}
        folder = self.out / 'engine/system'
        folder.mkdir(parents=True)
        for short, file in libs.items():
            real = HOST / 'target-lib' / file
            soname = re.search(r'\(SONAME\).*\[(.*)\]', text_of('readelf', '-dW', real)).group(1)
            have = [s for s in self.symbols(real) if s['shndx'] != 'UND' and (s['name'], s['version']) in want]
            print(f'  {file}: {len(have)} names')
            if not have:
                continue
            asm, nodes = ['.text'], {}
            for number, s in enumerate(have):
                kind = {'OBJECT': '%object', 'FUNC': '%function', 'IFUNC': '%function', 'TLS': '%tls_object', 'NOTYPE': '%notype'}[s['type']]
                section = {'OBJECT': '.bss', 'TLS': '.section .tbss,"awT",%nobits'}.get(s['type'], '.text')
                local = f's{number}'
                asm += [section, '.balign 16', f'.{"weak" if s["bind"] == "WEAK" else "globl"} {local}', f'.type {local}, {kind}',
                        f'{local}: .skip {max(s["size"], 4) if section != ".text" else 4}', f'.size {local}, {s["size"]}']
                if s['version']:
                    asm.append(f'.symver {local}, {s["name"]}{"@@" if s["default"] else "@"}{s["version"]}, remove')
                    nodes.setdefault(s['version'], []).append(s['name'])
                else:
                    raise SystemExit(f'{file}: {s["name"]} has no version')
            asm.append('.section .note.GNU-stack,"",%progbits')
            with tempfile.TemporaryDirectory() as tmp:
                tmp = Path(tmp)
                (tmp / 'a.s').write_text('\n'.join(asm) + '\n')
                # The versions too, in the order of the real one.
                order = re.findall(r'Name: (\S+)', text_of('readelf', '-VW', real).split('Version definition section')[1].split('Version needs')[0])
                (tmp / 'a.map').write_text(''.join(f'{v} {{ }};\n' for v in sorted(nodes, key=order.index)))
                run('clang-21', '--target=aarch64-linux-gnu', '-c', tmp / 'a.s', '-o', tmp / 'a.o')
                # The names stay in the order of the real library: the linker goes by it.
                run('ld.lld', '-shared', '-soname', soname, '--hash-style=sysv', '--build-id=none', '--version-script', tmp / 'a.map', tmp / 'a.o',
                    '-o', folder / f'lib{short}.so')
            run('llvm-strip-21', '--strip-all', '--remove-section=.comment', folder / f'lib{short}.so')

    @staticmethod
    def symbols(file):
        for line in text_of('readelf', '--dyn-syms', '-W', file).splitlines():
            m = re.match(r'\s*\d+: [0-9a-f]+\s+(\w+)\s+(\w+)\s+(\w+)\s+\w+\s+(\w+)\s+(\S+)', line)
            if m:
                name, at, version = m[5].partition('@')
                yield {'size': int(m[1], 0), 'type': m[2], 'bind': m[3], 'shndx': m[4], 'name': name,
                       'version': version.lstrip('@'), 'default': version.startswith('@')}

    # --- everything else ----------------------------------------------------

    def upstream(self):
        """The files of rePOP and xboxrecomp that a build on Windows opens: those
        prepare.py and the translator read. Tests and other systems stay out."""
        wanted = [UP / 'LICENSE', UP / 'docs/LICENSING.md', UP / 'tools/sort-functions.py',
                  UP / 'source/xbox-retail/seed_functions.json', UP / 'source/xbox-retail/target_hooks.c']
        x = UP / 'port/third_party/xboxrecomp'
        wanted += [x / 'LICENSE', x / 'NOTICE', *sorted((x / 'LICENSES').glob('*'))]
        for name in ('xbe_parser', 'disasm', 'func_id', 'abi_analysis', 'recomp'):
            wanted += [p for p in sorted((x / 'tools' / name).rglob('*'))
                       if p.is_file() and not p.name.startswith('test_') and '__pycache__' not in p.parts and p.suffix in ('.py', '.json', '.h')]
        wanted += [p for p in (x / 'tools/__init__.py',) if p.exists()]
        # What prepare.py asks for, by its own account.
        log = Path(tempfile.mkstemp()[1])
        hook = ('import sys, runpy\nseen = set()\n'
                'sys.addaudithook(lambda e, a: seen.add(str(a[0])) if e == "open" and isinstance(a[0], (str,)) or e == "open" and hasattr(a[0], "__fspath__") else None)\n'
                f'sys.path.insert(0, {str(ROOT / "src")!r}); sys.argv = ["prepare.py"]\n'
                f'runpy.run_path({str(ROOT / "src/prepare.py")!r}, run_name="__main__")\n'
                f'open({str(log)!r}, "w").write("\\n".join(sorted(seen)))\n')
        run(sys.executable, '-B', '-c', hook, stdout=subprocess.DEVNULL, env=dict(os.environ, SANDS_PREPARE_TEST='0'))
        wanted += [Path(p) for p in log.read_text().split('\n') if p.startswith(str(UP) + '/')]
        log.unlink()
        # And the headers that the lifted files include from there.
        for block in self.deps.split('\n\n'):
            if 'lifted.dir' in block.split('\n', 1)[0]:
                wanted += [q for p in block.split('\n')[1:] if p.strip() and
                           (q := Path(os.path.normpath(BUILD / p.strip()))).is_relative_to(UP)]
        # What the translator writes beside its code comes from here.
        wanted += [x / 'templates/runtime' / n for n in ('recomp_types.h',) if (x / 'templates/runtime' / n).exists()]
        # Only what rePOP itself has: the translator also leaves files of its own there.
        theirs = set(text_of('git', 'ls-tree', '-r', '--name-only', 'HEAD', cwd=UP).splitlines())
        wanted = [p for p in wanted if p.relative_to(UP).as_posix() in theirs]
        for file in sorted(set(wanted)):
            if 'gen' in file.relative_to(UP).parts:
                raise SystemExit(f'The game in translation: {file}')
            copy(file, self.out / file.relative_to(ROOT))
        for places in package.LICENCES.values():
            for place in places:
                if place.startswith('local/'):
                    copy(ROOT / place, self.out / place)

    def notices(self):
        """The licences of what came from Ubuntu, and where its sources are."""
        folder = self.out / 'engine/licenses'
        for name, title in (('libc6-dev-arm64-cross', 'glibc'), ('linux-libc-dev-arm64-cross', 'linux')):
            deb = next(p for d in ('debs', 'deps/build-debs') for p in (LOCAL / d).glob(f'{name}_*.deb'))
            with tempfile.TemporaryDirectory() as tmp:
                run('dpkg-deb', '-x', deb, tmp)
                own = Path(tmp) / 'usr/share/doc' / name / 'copyright'
                copy(own if own.exists() else next((Path(tmp) / 'usr/share/doc').rglob('copyright')), folder / f'{title}.txt')
        for name in ('GPL-2', 'LGPL-2.1'):
            copy(Path('/usr/share/common-licenses') / name, folder / f'{name}.txt')
        (folder / 'SOURCES.txt').write_text('''Where the sources are
=====================
lib/*.o, lib/*.a, libSDL3.so.0
    this repository at the version in the file VERSION; its scripts
    toolchain/fetch-game.sh and build-sdl.sh name the rest by hash. The sources
    of the parts under the LGPL are here too: the sound chip in src/apu* and
    local/deps/upstream/port/third_party/xboxrecomp/src/apu, the names of the
    graphics chip's registers in .../src/nv2a/nv2a_regs.h
include/linux (GNU C library, LGPL 2.1 or later), include/linux/linux, asm,
asm-generic (Linux, GPL 2 with the system call note)
    These are sources themselves, a part of
    https://launchpad.net/ubuntu/+source/glibc/2.43-2ubuntu2 and
    https://launchpad.net/ubuntu/+source/linux/7.0.0-13.13
include/clang, ../compiler (LLVM 21.1.8)
    https://github.com/llvm/llvm-project/releases/tag/llvmorg-21.1.8
../compiler, ../python (as MSYS2 builds them)
    https://github.com/msys2/MINGW-packages
''')

    def repository(self):
        listed = text_of('git', 'ls-files', '-z', '--cached', '--others', '--exclude-standard', '.', cwd=ROOT).split('\0')
        for name in listed:
            if name and not Path(name).name.startswith('test') and name.split('/')[0] in (
                    'src', 'portmaster', 'tools', 'toolchain', 'windows', 'VERSION'):
                if (ROOT / name).exists():
                    copy(ROOT / name, self.out / name)
        for name in ('build.bat', 'READ ME FIRST.txt'):         # with the line ends of Windows
            (self.out / name).write_bytes((self.out / 'windows' / name).read_bytes().replace(b'\n', b'\r\n'))
            (self.out / 'windows' / name).unlink()
        for file in ('LICENSE', 'PROVENANCE.md', *(f'LICENSES/{p.name}' for p in (REPO / 'LICENSES').iterdir())):
            copy(REPO / file, self.out / file)

    def compiler(self):
        root = unpacked(COMPILER, 'for-compiler')
        dest = self.out / 'compiler'
        dest.mkdir()
        for name in PROGRAMS + LIBRARIES:
            copy(root / 'bin' / name, dest / name)
        flags = [f'--target=x86_64-w64-windows-gnu', f'--sysroot={root}', f'-resource-dir={root}/lib/clang/21', '-O2', '-Qn',
                 f'-ffile-prefix-map={ROOT}=.', f'-ffile-prefix-map={root}=.', '-Wno-unused-command-line-argument',
                 '-shared', '-fuse-ld=lld', '--rtlib=compiler-rt', '--unwindlib=libunwind', '-Wl,--no-insert-timestamp', '-s']
        for name in PASSES:
            run('clang++-21', *flags, '-stdlib=libc++', '-isystem', root / 'include/c++/v1', '-isystem', root / 'include', '-std=c++17',
                '-fno-exceptions', '-fno-rtti', '-D__STDC_CONSTANT_MACROS', '-D__STDC_FORMAT_MACROS', '-D__STDC_LIMIT_MACROS',
                '-DSANDS_FP_NAMES="localize_fp.inc"', '-I', BUILD, ROOT / 'src' / f'{name}.cpp', '-o', dest / f'{name}.dll',
                f'-L{root}/lib', '-lLLVM-21', '-Wl,--export-all-symbols')
        self.unused(root, dest, flags)
        for package_name, title in (('llvm', 'LLVM'), ('libc++', 'libcxx'), ('libunwind', 'libunwind'), ('zlib', 'zlib'),
                                    ('zstd', 'zstd'), ('libwinpthread', 'winpthreads'), ('clang', 'clang'), ('crt', 'mingw-w64')):
            for file in sorted((root / 'share/licenses' / package_name).rglob('*')):
                if file.is_file():
                    copy(file, dest / 'licenses' / f'{title}-{file.name}')

    @staticmethod
    def unused(root, dest, flags):
        """LLVM asks Windows for libxml2 and libffi too, for resources of Windows
        programs and for running code it has just compiled. Neither happens here,
        so libraries of that name with nothing behind the names do."""
        wants = {}
        for file in PROGRAMS + LIBRARIES:
            library = None
            for line in text_of('llvm-readobj-21', '--coff-imports', dest / file).splitlines():
                if m := re.match(r'\s+Name: (\S+)', line):
                    library = m[1]
                elif (m := re.match(r'\s+Symbol: (\S+)', line)) and library.startswith(('libxml2', 'libffi')):
                    wants.setdefault(library, set()).add(m[1])
        have = {p.name.lower() for p in dest.iterdir()}
        for library, names in sorted(wants.items()):
            source = ''.join(f'__declspec(dllexport) void *{n}[8];\n' if n.startswith('ffi_type') else
                             f'__declspec(dllexport) void *{n}(void) {{ return 0; }}\n' for n in sorted(names))
            run('clang-21', *flags, '-x', 'c', '-', '-o', dest / library, input=source.encode())
            have.add(library.lower())
            print(f'  {library}: {len(names)} empty names')

    def complete(self):
        """Every library a program of the archive asks for is Windows' own or lies
        where Windows looks: beside it, or beside python.exe for Python's modules."""
        files = [f for f in sorted(self.out.rglob('*')) if f.suffix.lower() in ('.exe', '.dll', '.pyd')]
        missing = []
        for file in files:
            beside = [file.parent] + ([self.out / 'python/bin'] if file.suffix == '.pyd' else [])
            for name in re.findall(r'^\s+Name: (\S+\.\w+)$', text_of('llvm-readobj-21', '--coff-imports', file), re.M):
                if not WINDOWS.fullmatch(name) and not any((d / name).is_file() for d in beside):
                    missing.append(f'{file.relative_to(self.out)} asks for {name}')
        if missing:
            sys.exit('The archive is not complete:\n  ' + '\n  '.join(missing))
        print(f'  {len(files)} programs and libraries, nothing missing')

    def python(self):
        root = unpacked(PYTHON, 'for-python')
        dest = self.out / 'python'
        for name in ('python.exe',) + PYTHON_DLLS:
            copy(root / 'bin' / name, dest / 'bin' / name)
        library = root / 'lib/python3.14'
        for file in sorted(library.rglob('*')):
            inside = file.relative_to(library)
            if file.is_file() and file.suffix == '.py' and inside.parts[0] not in PYTHON_LEFT and '__pycache__' not in inside.parts:
                copy(file, dest / 'lib/python3.14' / inside)
        for name in PYTHON_PARTS:
            file = next((library / 'lib-dynload').glob(f'{name}.cp314*.pyd'))
            copy(file, dest / 'lib/python3.14/lib-dynload' / file.name)
        capstone = library / 'site-packages/capstone'
        for file in sorted([*capstone.glob('*.py'), *capstone.glob('lib/*.dll')]):
            copy(file, self.out / 'local/deps/py/capstone' / file.relative_to(capstone))
        for name, title in (('python3.14/LICENSE', 'Python'), ('python-capstone/LICENSE.TXT', 'Capstone'), ('libffi/LICENSE', 'libffi'),
                            ('xz/COPYING.0BSD', 'liblzma')):
            copy(root / 'share/licenses' / name, dest / 'licenses' / f'{title}.txt')

    def make(self):
        print('Engine')
        flags, units = self.units()
        self.headers()
        link = self.link()
        self.system()
        # libc.so of the build names the loader beside the C library.
        link.insert(link.index('{engine}/system/libc.so') + 1, '{engine}/system/libld.so')
        link = [w for w in link if '/system/' not in w or (self.out / w.replace('{engine}', 'engine')).exists()]
        game = Path(tempfile.mkstemp()[1])
        run('llvm-strip-21', '--strip-all', '--remove-section=.comment', '-o', game, BUILD / 'sands')
        plan = {'flags': flags, 'units': units, 'link': link, 'sha256': hashlib.sha256(game.read_bytes()).hexdigest(),
                'assembler': ['--target=aarch64-linux-gnu', '-mcpu=cortex-a35']}
        game.unlink()
        # dist/ and local/ can be from two builds; the archive would make the old one.
        port = ROOT / 'dist/ports/sandsoftime/sands.aarch64'
        if hashlib.sha256(port.read_bytes()).hexdigest() != plan['sha256']:
            raise SystemExit('dist/ is not from the build in local/. Run build.sh again.')
        (self.out / 'engine/engine.json').write_text(json.dumps(plan, indent=1) + '\n')
        print('Sources'); self.repository(); self.upstream(); self.notices()
        print('Compiler'); self.compiler()
        print('Python'); self.python()
        self.complete()


def main():
    version = (ROOT / 'VERSION').read_text().strip()
    out = ROOT / 'dist-kit' / f'sands-of-time-{version}-windows'
    shutil.rmtree(out.parent, ignore_errors=True)
    (out / 'engine').mkdir(parents=True)
    Kit(out).make()
    run(sys.executable, '-B', ROOT / 'toolchain/check-kit.py', out)
    name = out.with_name(out.name + '.zip')
    archive(out, name)
    print(f'{name.relative_to(ROOT)}: {name.stat().st_size / 1e6:.0f} MB, SHA-256 {hashlib.sha256(name.read_bytes()).hexdigest()}')


def archive(folder, dest):
    """With the folder's name in front, so that it unpacks into one folder."""
    with zipfile.ZipFile(dest, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as out:
        for file in sorted(p for p in folder.rglob('*') if p.is_file()):
            info = zipfile.ZipInfo(f'{folder.name}/{file.relative_to(folder).as_posix()}', (2003, 11, 6, 0, 0, 0))
            info.create_system, info.external_attr = 3, 0o100644 << 16
            info.compress_type = zipfile.ZIP_DEFLATED
            out.writestr(info, file.read_bytes())


if __name__ == '__main__':
    main()
