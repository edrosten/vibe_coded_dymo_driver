import dnfile,sys
pe=dnfile.dnPE(sys.argv[1]); base=pe.OPTIONAL_HEADER.ImageBase
for r in pe.net.mdtables.MethodDef.rows:
    n=str(r.Name)
    if sys.argv[2] in n:
        print(hex(base+r.Rva), hex(r.ImplFlags.value if hasattr(r.ImplFlags,'value') else 0), n)
