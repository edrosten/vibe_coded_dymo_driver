import pefile,struct,sys
B="/home/edrosten/projects/dymo_linux/third_party/dymo_id_1.6.180/x/attached/msi/PFiles64/DYMO/DYMO ID/Drivers/XTL/"
def rd(pe,va,n): return pe.get_data(va-pe.OPTIONAL_HEADER.ImageBase,n)
for arch,name,hook,blk,strs,dbl in [("i386","xtl300",0x70001040,0x7000152c,0x70004000,0x700014f0),("i386","xtl500",0x70001040,0x7000159c,0x70004000,0x70001570),("amd64","xtl300",0x700010e0,0x700017a4,0x70005100,0x70001750),("amd64","xtl500",0x700010e0,0x70001824,0x70005100,0x700017e0)]:
    pe=pefile.PE(B+arch+"/"+name+".dll")
    print("==",arch,name,hex(pe.OPTIONAL_HEADER.ImageBase))
    ps=4 if arch=="i386" else 8
    h=rd(pe,hook,29*2*ps)
    fmt="<"+("II" if ps==4 else "QQ")*29
    v=struct.unpack(fmt,h)
    print(" hooks:"," ".join("%d:%x->%x"%(i,v[2*i],v[2*i+1]) for i in range(29)))
    b=rd(pe,blk-0x40,0xc0)
    for i in range(0,len(b),16): print("  %08x  %s  %s"%(blk-0x40+i,b[i:i+16].hex(" "),"".join(chr(c) if 32<=c<127 else "." for c in b[i:i+16])))
    d=rd(pe,dbl,16); print(" dbl",struct.unpack("<2d",d))
    p=rd(pe,strs,0x90)
    ptrs=struct.unpack("<%d%s"%(0x90//ps,"I" if ps==4 else "Q"),p)
    for i,x in enumerate(ptrs):
        if 0x70000000<x<0x70010000:
            s=rd(pe,x,40).split(b"\0")[0]
            print("  %x -> %x %r"%(strs+i*ps,x,s))
    print(" imports:",[(e.dll,[i.name for i in e.imports]) for e in pe.DIRECTORY_ENTRY_IMPORT])
