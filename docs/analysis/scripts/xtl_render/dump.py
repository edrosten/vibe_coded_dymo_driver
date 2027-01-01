import sys, pefile
path, start, n = sys.argv[1], int(sys.argv[2],16), int(sys.argv[3],0)
pe = pefile.PE(path)
base = pe.OPTIONAL_HEADER.ImageBase
d = pe.get_data(start-base, n)
for o in range(0,len(d),16):
    c = d[o:o+16]
    print(f"{start+o:08x}: {c.hex(' '):<48} {''.join(chr(b) if 32<=b<127 else '.' for b in c)}")
