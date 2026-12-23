#!/usr/bin/env python3
"""v3.4.7: row-packed pictures. Rewrites the 2 / 4 bpp bitmaps of the animation data files in place (run by gen_anim.py
and gen_anim2.py after writing them; running it again changes nothing). Small ones that do not shrink stay as they are.

A packed bitmap has 0x80 added to its bpp. Every row stands alone, so the 320 x 12 canvas can start at any row and no
picture is ever unpacked into RAM:
  [n] [n bytes]      n = size of the plain packed row: the plain row;  else tokens until the n bytes are used up:
  0 vv rrrrr (2 bpp) / 0 vvvv rrr (4 bpp)   r + 1 pixels of level v
  1 kkkkkkk                                 k + 1 single pixels follow, packed MSB first, padded to a byte
Decoder: CANVAS::AddQBitmap (canvas.cpp). Test: qqs_tools/art_test/run.sh
"""
import os, re, sys
QQS = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'Marlin', 'src', 'lcd', 'tft', 'qqs')
FILES = ['qqs_anim_data.cpp', 'qqs_anim2_data.cpp']
MIN_SAVE = 16

def rows(d, w, h, b):
    rb = (w * b + 7) // 8
    assert len(d) == rb * h, (len(d), w, h, b)
    for y in range(h):
        r = d[y * rb:(y + 1) * rb]
        yield bytes(r), [(r[x * b // 8] >> (8 - b - (x * b) % 8)) & ((1 << b) - 1) for x in range(w)]

def tokens(row, b):                      # shortest split into runs and single pixels (dynamic programming)
    n, mr = len(row), 1 << (7 - b)
    run = [1] * n
    for i in range(n - 2, -1, -1):
        if row[i] == row[i + 1]: run[i] = run[i + 1] + 1
    best, ch = [0] * (n + 1), [None] * n
    for i in range(n - 1, -1, -1):
        best[i] = 1 << 30
        k = min(run[i], mr)
        best[i], ch[i] = 1 + best[i + k], (0, k)
        for k in range(1, min(128, n - i) + 1):
            c = 1 + (k * b + 7) // 8 + best[i + k]
            if c < best[i]: best[i], ch[i] = c, (1, k)
    o, i = bytearray(), 0
    while i < n:
        lit, k = ch[i]
        if lit:
            o.append(0x80 | (k - 1))
            v = 0
            for p in row[i:i + k]: v = v << b | p
            nb = (k * b + 7) // 8
            o += (v << (nb * 8 - k * b)).to_bytes(nb, 'big')
        else: o.append(row[i] << (7 - b) | (k - 1))
        i += k
    return bytes(o)

def pack(d, w, h, b):
    o = bytearray()
    for plain, px in rows(d, w, h, b):
        t = tokens(px, b)
        if len(t) >= len(plain): t = plain
        o.append(len(t)); o += t
    return bytes(o)

ARR = r'(const uint8_t %s\[[^\]]*\](?: PROGMEM)? = \{)([^}]*)(\};?)'
def main():
    tot = [0, 0]
    for f in FILES:
        p = os.path.join(QQS, f); s = open(p, encoding='utf-8').read()
        for m in list(re.finditer(r'(const qqs_bitmap_t (\w+) = \{ (\d+), (\d+), )([24])(, (\w+) \})', s)):
            w, h, b, name = int(m[3]), int(m[4]), int(m[5]), m[7]
            a = re.search(ARR % name, s)
            d = bytes(int(v, 0) for v in re.findall(r'0x[0-9A-Fa-f]+|\d+', re.sub(r'//.*', '', a[2])))
            e = pack(d, w, h, b)
            if len(d) - len(e) < MIN_SAVE: continue
            tot[0] += len(d); tot[1] += len(e)
            txt = ''.join('\n  ' + ','.join(map(str, e[i:i + 40])) + ',' for i in range(0, len(e), 40))
            s = s.replace(a[0], a[1] + txt + '\n' + a[3])
            s = s.replace(m[0], m[1] + '0x80 | ' + m[5] + m[6])
        open(p, 'w', encoding='utf-8').write(s)
    print('pack_art: %d -> %d bytes, saved %d' % (tot[0], tot[1], tot[0] - tot[1]))
if __name__ == '__main__': main()
