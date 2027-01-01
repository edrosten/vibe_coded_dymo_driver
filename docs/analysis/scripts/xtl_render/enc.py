# Re-implementation of the xtl300/xtl500 plug-in logic (from the decompilation) to produce the worked example.
def encode(pages, model='xtl300', presized=False, continuous=True, cut_at_page_end=True,
           align='Centered', preprinted=False, job_id=5, width_dots=99):
    F = {'xtl300': dict(cut=0, f1=1, f2=1, f7=0), 'xtl500': dict(cut=1, f1=1, f2=1, f7=0)}[model]
    out = []; w = lambda *b: out.append(bytes(b))
    page = 1; last_tab = 0xffff
    def blanks(n):
        if n:
            w(1, 0x0a, 0)
            for _ in range(n): w(1, 1)
    for lines in pages:
        empty = 1
        if page < 2:
            w(1, 0x1e); w(1, 8, *job_id.to_bytes(4, 'little'))
        else:
            if F['cut'] and cut_at_page_end: w(1, 5)
            elif continuous: w(1, 7)
            last_tab = 0xffff
        nlines = 0; blank = 0
        for ln in lines:
            nlines += 1
            ln = bytearray(ln)
            pad = (8 - (width_dots & 7)) & 7
            ln[-1] &= (0xff << pad) & 0xff
            buffered = (align == 'LeftAligned') if F['f1'] else (align != 'RightAligned')
            if buffered: continue          # stored, never emitted
            size = len(ln)
            if preprinted and size == 0x4b: size = 0x36
            ln = ln[:size]
            if not any(ln): blank += 1; continue
            empty = 0
            if nlines - 1 == blank:
                v = int(blank * 25.4 / 3.0) if blank else 0
                if not presized: v += 600
                v &= 0xffff
                w(1, 3, v & 0xff, v >> 8, 0, 0)
                w(1, 4, 0x98, 0, 0, 0)
                if page < 2: w(1, 0x0c, min(size, 0xff), 0)
            else:
                blanks(blank)
            blank = 0
            first = next(i for i, b in enumerate(ln) if b)
            trail = next(i for i, b in enumerate(reversed(ln)) if b)
            if first != last_tab:
                last_tab = first; w(1, 0x0b, first & 0xff)
            n = (size - trail - first) & 0xff
            w(1, 0x0a, n, 1, 1); out.append(bytes(ln[first:first + n]))
        # SendPage
        if continuous:
            if F['f2']: blanks(blank)
        elif empty:
            w(1, 3, 0x98, 0, 0, 0, 1, 4, 0x98, 0, 0, 0, 1, 0x0a, 0, 1, 1)
        w(1, 2); page += 1
    # EndDoc (blank is always 0 here)
    if F['cut'] and (not F['f7'] or cut_at_page_end): w(1, 5)
    w(1, 0x1f)
    return out
def line(dots, width=99):
    b = bytearray((width + 7) // 8)
    for d in dots: b[d >> 3] |= 0x80 >> (d & 7)
    return bytes(b)
if __name__ == '__main__':
    W = 99
    for name, top, bottom in (('top = last device pixel (CC270 inference)', W - 1, 0), ('top = first device pixel (alternative)', 0, W - 1)):
        print(name)
        pg = [line(range(W)), line([]), line([top]), line([bottom])]
        for model in ('xtl300', 'xtl500'):
            o = encode([pg], model)
            print(' ', model); [print('    ' + c.hex(' ').upper()) for c in o]
            print('   flat:', b''.join(o).hex(' ').upper())
