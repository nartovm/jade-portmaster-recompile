#!/usr/bin/env python3
"""Look for what must not be in this repository. Runs before every commit
(hooks/pre-commit); check.py FILE... looks at those files only.

  - anything but text, with the exceptions named below
  - names, magic numbers and texts of the game's files
  - the game's code in translation, once a build has made one to compare with
  - addresses, keys and home folders of the people who work on this"""
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parent
TEXT = {'.py', '.sh', '.c', '.h', '.inc', '.cpp', '.hlsl', '.cmake', '.txt', '.md', '.patch', '.json', '.xml', '.toml', '.ini', '.svg', '.bat', '.sums', '.S', '.recipe'}
NAMES = {'.gitignore', '.gitattributes', 'pre-commit', 'LICENSE', 'Dockerfile', 'VERSION'}
# How often each function of the game ran on the console: names and numbers.
BINARY = {'sands-of-time/src/sands.profdata.xz'}
LARGEST = 400 << 10
# A list of pipelines names the game's programs by their sums and has room for nothing else.
RECIPE = re.compile(r'#.{0,100}|program [0-9a-f]{16} \d{1,3} (disc|[0-9a-f]{1,5})|pixel( [0-9a-f]{1,8}){41}|draw( ([0-9a-f]{1,8}|-)){19}')

GAME_FILES = re.compile(r'\.(xbe|bf|iso|xiso|bik|xmv|wma|xwb|uix|bin|img|gz|7z|rar|zip|ttf|png|jpe?g|bmp|ppm|elf|so|o)(\.|$)', re.I)
MAGIC = (b'XBEH', b'MICROSOFT*XBOX*MEDIA', b'\x7fELF', b'\x89PNG', b'\xff\xd8\xff', b'PK\x03\x04', b'\x1f\x8b', b'RIFF', b'OggS')
PRIVATE = (
    ('an address of a home network', re.compile(r'\b(?:192\.168|10\.\d+|172\.(?:1[6-9]|2\d|3[01]))\.\d+\.\d+\b')),
    ('a home folder', re.compile(r'/(?:home|Users)/(?!user\b|you\b)[\w.-]+')),
    ('an e-mail address', re.compile(r'\b[\w.+-]+@(?!users\.noreply\.github\.com|example\.|anthropic\.com|host\b|remote\b)[\w-]+\.[a-z]{2,}\b')),
    ('a key', re.compile(r'BEGIN [A-Z ]*PRIVATE KEY|\b(?:ghp|gho|github_pat|sk-ant)[-_]\w{10,}|\bssh-(?:rsa|ed25519) AAAA')),
    ('a password', re.compile(r'\b(?:psk|passphrase|password)\s*[:=]\s*["\']?[^\s"\'<$]{6,}', re.I)),
)
# Licences carry the addresses of their authors.
AUTHORS = re.compile(r'^LICENSES/')


def listed():
    out = subprocess.run(['git', 'ls-files', '-z', '--cached', '--others', '--exclude-standard'], cwd=ROOT,
                         capture_output=True, check=True).stdout
    return sorted({n.decode() for n in out.split(b'\0') if n and (ROOT / n.decode()).exists()})


def squeeze(line):
    return re.sub(r'\s+', ' ', line.replace('\\n', '').strip().strip('\'"').strip())


def says_nothing(line):
    return len(line) < 12 or line.startswith(('#include', '//', '/*', '*', 'extern', 'return')) or not re.search(r'\w', line)


def from_the_game(names):
    """Lines of the translation and texts of the executable, for every game
    that has been built here."""
    lines, texts = set(), set()
    for gen in ROOT.glob('*/local/lift/gen'):
        for file in gen.rglob('*.[ch]'):
            # The translator's own header is the same for every game.
            if file.name != 'recomp_types.h':
                lines.update(s for s in map(squeeze, open(file, errors='replace')) if not says_nothing(s))
    for xbe in ROOT.glob('*/local/xbox-retail/*'):
        if xbe.name.lower() in ('default.xbe', 'shaders.bin'):
            for run in re.finditer(rb'[\x20-\x7e\t\r\n]{14,}', xbe.read_bytes()):
                texts.update(s for s in map(squeeze, re.split(r'[\r\n]+', run.group().decode())) if len(s) >= 14)
    found = []
    for name in names if lines or texts else ():
        text = (ROOT / name).read_text(errors='replace') if name not in BINARY else ''
        run = 0
        for number, line in enumerate(map(squeeze, text.split('\n')), 1):
            if says_nothing(line):
                continue
            run = run + 1 if line in lines else 0
            # The translator writes the same first lines into every function.
            if run == 4:
                found.append((name, number, 'four lines in a row from the translated game'))
        flat = squeeze(re.sub(r'\s+', ' ', text))
        found += [(name, 0, f'a text of the game: {t[:60]!r}') for t in texts if t in flat]
    return found, bool(lines), bool(texts)


def main():
    names = [str(Path(a).resolve().relative_to(ROOT)) for a in sys.argv[1:]] or listed()
    bad = []
    for name in names:
        path = ROOT / name
        data = path.read_bytes()
        if path.is_symlink():
            bad.append((name, 0, 'a link'))
        if name in BINARY:
            continue
        if path.suffix not in TEXT and path.name not in NAMES or GAME_FILES.search(path.name):
            bad.append((name, 0, 'not a kind of file that belongs here'))
        if len(data) > LARGEST:
            bad.append((name, 0, f'{len(data) >> 10} KiB'))
        if b'\0' in data or data.startswith(MAGIC):
            bad.append((name, 0, 'not a text'))
            continue
        try:
            text = data.decode()
        except UnicodeDecodeError:
            bad.append((name, 0, 'not UTF-8'))
            continue
        if AUTHORS.match(name):
            continue
        if path.suffix == '.recipe':
            bad += [(name, number, 'not a line of a list of pipelines') for number, line in enumerate(text.splitlines(), 1)
                    if not RECIPE.fullmatch(line)]
            if text.count('\npixel ') > 32:
                bad.append((name, 0, 'too many states of the pixel combiners'))
        for number, line in enumerate(text.split('\n'), 1):
            bad += [(name, number, what) for what, pattern in PRIVATE if pattern.search(line)]
    found, lines, texts = from_the_game(names)
    bad += found
    for name, number, what in bad:
        print(f'{name}{f":{number}" if number else ""}: {what}')
    against = [w for w, there in (('the translated game', lines), ('its texts', texts)) if there]
    print(f'{len(names)} files, {len(bad)} problems' +
          (f'; compared with {" and ".join(against)}' if against else '; no build here to compare with the game'))
    return bool(bad)


if __name__ == '__main__':
    sys.exit(main())
