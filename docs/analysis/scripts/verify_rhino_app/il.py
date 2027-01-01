import sys, dnfile, struct
pe = dnfile.dnPE(sys.argv[1])
names = sys.argv[2:]
md = pe.net.mdtables.MethodDef
for row in md:
    n = str(row.Name)
    if any(n == x for x in names):
        rva = row.Rva
        if not rva: continue
        off = pe.get_offset_from_rva(rva)
        d = pe.__data__
        b = d[off]
        if b & 3 == 2:
            size = b >> 2; code = d[off+1:off+1+size]
        else:
            hdr = struct.unpack_from('<HHII', d, off); size = hdr[2]; code = d[off+12:off+12+size]
        print(n, hex(rva), size); print(bytes(code).hex(' '))
