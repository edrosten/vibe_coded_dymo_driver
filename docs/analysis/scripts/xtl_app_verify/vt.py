import sys,pefile,struct,dnfile
p=sys.argv[1]
pe=pefile.PE(p);base=pe.OPTIONAL_HEADER.ImageBase
for vt in (0x18003fd10,0x18003ffd0):
    d=pe.get_data(vt-base,0x130)
    print(hex(vt),[ (hex(i*8),hex(struct.unpack_from('<Q',d,i*8)[0])) for i in range(0x130//8)])
dn=dnfile.dnPE(p)
want=set(range(0x8540,0x85a0,0x10))|{0x7f10,0x72a0,0x94a0,0x7120}
for r in dn.net.mdtables.MethodDef.rows:
    n=str(r.Name)
    if r.Rva in want or any(k in n for k in ('NativeXTLDevice.','PrinterDevice.')) and r.Rva:
        if 'NativeXTLDevice' in n or 'PrinterDevice' in n: print(hex(r.Rva),n)
