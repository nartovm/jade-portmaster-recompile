"""Make the counts the title's threads share change in one step.

The title reads its files through a cache of eight blocks. A block's reference
count is raised by the reading thread and lowered by whoever used the data,
each as load / inc or dec / store, and only the raise is under the cache's
lock. So are the two byte counts of a stream (ready, on the way), which the
end of a read changes against the thread that takes the data. On the Xbox's
one processor a switch had to fall between those instructions; on four cores
a change is lost about once in a hundred loads. A block whose count never
returns to zero is never free again: the eighth read of the queue finds no
block, nothing asks again, and the title waits on LOADING for ever.

The load becomes a fetch-and-add that yields the same old value, the store
goes, everything between them is as lifted. The addition is ordered after the
use of the block's data, as the block may be refilled at once."""
import re

# Changes by function, in the retail lift.
RETAIL = {'sub_00095750': 1, 'sub_00095BE0': 3, 'sub_00095D5D': 1, 'sub_00095FD0': 1, 'sub_00096130': 2,
          'sub_00097CB0': 1, 'sub_00097DD0': 1, 'sub_000993C0': 1, 'sub_00330580': 1}
# +0xC of a stream is the number of its next block, only the game's thread's.
BLOCK_NUMBER = {'sub_00095FD0'}

FUNCTION = re.compile(r'^void (sub_[0-9A-F]{8})\(void\)\n\{.*?^\}', re.M | re.S)


# A statement on the way: any, but no jump, label or call.
PLAIN = r'(?:(?!loc_|[^\n]*(?:goto|return|RECOMP_))[^\n]*\n){0,20}?'
# The reference count of a block, in whichever registers it was lifted.
REFERENCE = re.compile(
    r'    (?P<reg>e\w\w) = MEM32\((?P<at>e\w\w \+ 0xC)\);\n'
    r'(?P<mid>    (?P=reg)(?P<way>--|\+\+);\n' + PLAIN + r')    MEM32\((?P=at)\) = (?P=reg);\n')


def fetch(reg, address, amount):
    return (f'    {reg} = __atomic_fetch_add((uint32_t *)XBOX_PTR({address}), (uint32_t)({amount}), __ATOMIC_SEQ_CST);'
            ' /* shared by threads */\n')


# The stream's counts: the amount is in another register or loaded on the way,
# so each change is spelled out.
BYTES = {
    # The game's thread takes eax bytes: ready -= eax.
    'sub_00095BE0': [('esi', 'ebx', '-eax', r'    esi = MEM32\(ebx\);\n', r'    MEM32\(ebx\) = esi;\n',
                      ['esi = esi - eax;'])],
    # It asks for one more block: on the way += block.
    'sub_00095FD0': [('eax', 'esi + 4', 'MEM32(edi + 0x18)', r'    eax = MEM32\(esi \+ 4\);\n',
                      r'    MEM32\(esi \+ 4\) = eax;\n', ['ecx = MEM32(edi + 0x18);', 'eax = eax + ecx;'])],
    # The end of a read: ready += block, on the way -= block.
    'sub_00096130': [('esi', 'eax', 'edx', r'    esi = MEM32\(eax\);\n', r'    MEM32\(eax\) = esi;\n',
                      ['esi = esi + edx;']),
                     ('edx', 'eax + 4', '-MEM32(ecx + 0x18)', r'    edx = MEM32\(eax \+ 4\);\n',
                      r'    MEM32\(eax \+ 4\) = edx;\n', ['ecx = MEM32(ecx + 0x18);', 'edx = edx - ecx;'])],
}


def repair(text):
    """The text with those changes made in one step, and [function, ...]."""
    done = []

    def function(f):
        name, body = f.group(1), f.group()
        if name not in RETAIL:
            return body

        def reference(m):
            done.append(name)
            return fetch(m['reg'], m['at'], '-1' if m['way'] == '--' else '1') + m['mid']

        if name not in BLOCK_NUMBER:
            body = REFERENCE.sub(reference, body)
        for reg, address, amount, load, store, need in BYTES.get(name, ()):
            m = re.search(load + '(?P<mid>' + PLAIN + ')' + store, body)
            if not m or not all(f'    {s}' in m['mid'] for s in need):
                continue
            done.append(name)
            body = body[:m.start()] + fetch(reg, address, amount) + m['mid'] + body[m.end():]
        return body

    return FUNCTION.sub(function, text), done


def check_retail(done):
    counts = {name: done.count(name) for name in done}
    if counts != RETAIL:
        raise ValueError(f'Counts shared by threads changed: {sorted(set(counts.items()) ^ set(RETAIL.items()))}')
