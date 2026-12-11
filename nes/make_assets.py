#!/usr/bin/env python3
"""Writes willy.chr.nes (8 KB CHR-ROM) and levels.h for the cc65 (C) NES port
of Willy the Worm.

CHR layout (one pattern table, shared by background and sprites):
  $00       blank
  $01       status-bar separator (a 1-pixel line; also sprite 0)
  $02       solid mask in colour 2 (hides the tile under Willy)
  $20-$7E   ASCII font (font8x8_basic, public domain)
  $80-$FF   the 128 glyphs of willy.chr (0=Willy right, 1=left, 2=present,
            3=ladder, 4=tack, 5=upspring, 6=sidespring, 7=ball, 8=bell,
            51-90=PIPE1-PIPE40, 126=ballpit)

levels.h: for each level, 4 header bytes (start row, start col, pit row,
pit col; pit row $FF = none) then a run-length stream of (count, tile)
pairs covering 26x40 cells, ended by a 0 count.
"""
import json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
FONT = [   # one glyph per line, 8 rows, bit 0 = leftmost pixel
    '0000000000000000',  # ' '
    '183c3c1818001800',  # '!'
    '3636000000000000',  # '"'
    '36367f367f363600',  # '#'
    '0c3e031e301f0c00',  # '$'
    '006333180c666300',  # '%'
    '1c361c6e3b336e00',  # '&'
    '0606030000000000',  # "'"
    '180c0606060c1800',  # '('
    '060c1818180c0600',  # ')'
    '00663cff3c660000',  # '*'
    '000c0c3f0c0c0000',  # '+'
    '00000000000c0c06',  # ','
    '0000003f00000000',  # '-'
    '00000000000c0c00',  # '.'
    '6030180c06030100',  # '/'
    '3e63737b6f673e00',  # '0'
    '0c0e0c0c0c0c3f00',  # '1'
    '1e33301c06333f00',  # '2'
    '1e33301c30331e00',  # '3'
    '383c36337f307800',  # '4'
    '3f031f3030331e00',  # '5'
    '1c06031f33331e00',  # '6'
    '3f3330180c0c0c00',  # '7'
    '1e33331e33331e00',  # '8'
    '1e33333e30180e00',  # '9'
    '000c0c00000c0c00',  # ':'
    '000c0c00000c0c06',  # ';'
    '180c0603060c1800',  # '<'
    '00003f00003f0000',  # '='
    '060c1830180c0600',  # '>'
    '1e3330180c000c00',  # '?'
    '3e637b7b7b031e00',  # '@'
    '0c1e33333f333300',  # 'A'
    '3f66663e66663f00',  # 'B'
    '3c66030303663c00',  # 'C'
    '1f36666666361f00',  # 'D'
    '7f46161e16467f00',  # 'E'
    '7f46161e16060f00',  # 'F'
    '3c66030373667c00',  # 'G'
    '3333333f33333300',  # 'H'
    '1e0c0c0c0c0c1e00',  # 'I'
    '7830303033331e00',  # 'J'
    '6766361e36666700',  # 'K'
    '0f06060646667f00',  # 'L'
    '63777f7f6b636300',  # 'M'
    '63676f7b73636300',  # 'N'
    '1c36636363361c00',  # 'O'
    '3f66663e06060f00',  # 'P'
    '1e3333333b1e3800',  # 'Q'
    '3f66663e36666700',  # 'R'
    '1e33070e38331e00',  # 'S'
    '3f2d0c0c0c0c1e00',  # 'T'
    '3333333333333f00',  # 'U'
    '33333333331e0c00',  # 'V'
    '6363636b7f776300',  # 'W'
    '6363361c1c366300',  # 'X'
    '3333331e0c0c1e00',  # 'Y'
    '7f6331184c667f00',  # 'Z'
    '1e06060606061e00',  # '['
    '03060c1830604000',  # '\\'
    '1e18181818181e00',  # ']'
    '081c366300000000',  # '^'
    '00000000000000ff',  # '_'
    '0c0c180000000000',  # '`'
    '00001e303e336e00',  # 'a'
    '0706063e66663b00',  # 'b'
    '00001e3303331e00',  # 'c'
    '3830303e33336e00',  # 'd'
    '00001e333f031e00',  # 'e'
    '1c36060f06060f00',  # 'f'
    '00006e33333e301f',  # 'g'
    '0706366e66666700',  # 'h'
    '0c000e0c0c0c1e00',  # 'i'
    '300030303033331e',  # 'j'
    '070666361e366700',  # 'k'
    '0e0c0c0c0c0c1e00',  # 'l'
    '0000337f7f6b6300',  # 'm'
    '00001f3333333300',  # 'n'
    '00001e3333331e00',  # 'o'
    '00003b66663e060f',  # 'p'
    '00006e33333e3078',  # 'q'
    '00003b6e66060f00',  # 'r'
    '00003e031e301f00',  # 's'
    '080c3e0c0c2c1800',  # 't'
    '0000333333336e00',  # 'u'
    '00003333331e0c00',  # 'v'
    '0000636b7f7f3600',  # 'w'
    '000063361c366300',  # 'x'
    '00003333333e301f',  # 'y'
    '00003f190c263f00',  # 'z'
    '380c0c070c0c3800',  # '{'
    '1818180018181800',  # '|'
    '070c0c380c0c0700',  # '}'
    '6e3b000000000000',  # '~'
]

EMPTY = 0x20
NAMES = {'PRESENT': 2, 'LADDER': 3, 'TACK': 4, 'UPSPRING': 5,
         'SIDESPRING': 6, 'BALL': 7, 'BELL': 8, 'BALLPIT': 126}

def code(name):
    if name in NAMES:
        return 0x80 + NAMES[name]
    if name.startswith('PIPE'):
        n = int(name[4:])
        assert 1 <= n <= 40
        return 0x80 + 50 + n
    return EMPTY

def tile_1bpp(rows, plane=0):
    z = [0] * 8
    return (list(rows) + z) if plane == 0 else (z + list(rows))

def make_chr():
    chr_ = bytearray(8192)
    def put(i, data):
        chr_[i * 16:i * 16 + 16] = bytes(data)
    put(1, tile_1bpp([0xFF, 0, 0, 0, 0, 0, 0, 0]))
    put(2, tile_1bpp([0xFF] * 8, plane=1))
    for i, g in enumerate(FONT):
        rows = [int(g[k:k + 2], 16) for k in range(0, 16, 2)]
        rows = [int('{:08b}'.format(r)[::-1], 2) for r in rows]  # bit0=left -> bit7=left
        put(0x20 + i, tile_1bpp(rows))
    w = open(os.path.join(HERE, 'willy.chr'), 'rb').read()
    for i in range(128):
        put(0x80 + i, tile_1bpp(w[i * 8:i * 8 + 8]))   # already bit7 = left
    return chr_

def encode_level(lv, pit):
    grid = [[EMPTY] * 40 for _ in range(26)]
    start = (23, 0)
    for r, row in lv.items():
        for c, name in row.items():
            r_, c_ = int(r), int(c)
            if name.startswith('WILLY'):
                start = (r_, c_)
            else:
                grid[r_][c_] = code(name)
    out = [start[0], start[1]]
    if pit and 'PRIMARYBALLPIT' in pit:
        out += list(pit['PRIMARYBALLPIT'])
    else:
        out += [0xFF, 0]
    flat = [t for row in grid for t in row]
    i = 0
    while i < len(flat):
        j = i
        while j < len(flat) and flat[j] == flat[i] and j - i < 255:
            j += 1
        out += [j - i, flat[i]]
        i = j
    out.append(0)
    return out

def pack(fn, prefix):
    d = json.load(open(os.path.join(HERE, fn)))
    n, lines, total = 1, [], 0
    while 'level%d' % n in d:
        data = encode_level(d['level%d' % n], d.get('level%dPIT' % n))
        total += len(data)
        lines.append('static const unsigned char %s%d[] = {' % (prefix, n))
        for k in range(0, len(data), 20):
            lines.append('  ' + ','.join('0x%02X' % b for b in data[k:k + 20]) + ',')
        lines.append('};')
        n += 1
    n -= 1
    lines.append('#define %s_COUNT %d' % (prefix.upper(), n))
    lines.append('static const unsigned char * const %s[%d] = { %s };' % (
        prefix, n, ', '.join('%s%d' % (prefix, i) for i in range(1, n + 1))))
    print('%s: %d levels, %d bytes' % (fn, n, total), file=sys.stderr)
    return lines

if __name__ == '__main__':
    open(os.path.join(HERE, 'willy.chr.nes'), 'wb').write(make_chr())
    out = ['/* generated by make_assets.py from levels.json / original_levels.json */']
    out += pack('levels.json', 'lvnew')
    out += pack('original_levels.json', 'lvold')
    open(os.path.join(HERE, 'levels.h'), 'w').write('\n'.join(out) + '\n')
