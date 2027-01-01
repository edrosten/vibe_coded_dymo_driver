import pefile, struct, sys
base="/home/edrosten/projects/dymo_linux/third_party/dymo_id_1.6.180/x/attached/msi/PFiles64/DYMO/DYMO ID/Drivers/Rhino/"
def rd(pe,va,n): return pe.get_data(va-pe.OPTIONAL_HEADER.ImageBase,n)
def wstr(pe,va):
    s=b''
    while True:
        c=rd(pe,va,2)
        if c==b'\0\0': break
        s+=c; va+=2
    return s.decode('utf-16le')
def astr(pe,va):
    s=rd(pe,va,64); return s[:s.index(0)].decode('latin1')
for arch,tab,ptrs,psz in (("i386",0x7000153c,0x70004004,4),("amd64",0x700017d8,None,8)):
  for m in ("rhino6000","rhino6500"):
    pe=pefile.PE(base+arch+"/"+m+".dll")
    d=rd(pe,tab,0x5d)
    print(arch,m,"ints",struct.unpack("<20I",d[:80]),"flags",d[80:88].hex(" "),"codes",d[88:93].hex(" "))
    print("  imports",[(e.dll.decode(),[i.name.decode() if i.name else i.ordinal for i in e.imports]) for e in pe.DIRECTORY_ENTRY_IMPORT])
    print("  exports",[(hex(pe.OPTIONAL_HEADER.ImageBase+e.address),e.name) for e in pe.DIRECTORY_ENTRY_EXPORT.symbols])
    if ptrs:
        for va in range(0x70004004,0x70004088,4):
            p=struct.unpack("<I",rd(pe,va,4))[0]
            try:
                b=rd(pe,p,4)
                s=wstr(pe,p) if b[1]==0 else astr(pe,p)
            except Exception as e: s="?"+str(e)
            print("   ",hex(va),hex(p),repr(s))
        # hook table
        ht=struct.unpack("<58I",rd(pe,0x70001090,232))
        print("  hooks",[(ht[i],hex(ht[i+1])) for i in range(0,58,2)])
