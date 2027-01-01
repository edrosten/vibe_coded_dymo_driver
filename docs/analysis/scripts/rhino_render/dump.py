import pefile, struct, sys
D="/home/edrosten/projects/dymo_linux/third_party/dymo_id_1.6.180/x/attached/msi/PFiles64/DYMO/DYMO ID/Drivers/Rhino/"
def load(arch,name):
    pe=pefile.PE(D+arch+"/"+name); return pe
def rd(pe,va,n):
    return pe.get_data(va-pe.OPTIONAL_HEADER.ImageBase,n)
for arch in ("i386","amd64"):
    for name in ("rhino6000.dll","rhino6500.dll"):
        pe=load(arch,name)
        print("=====",arch,name,hex(pe.OPTIONAL_HEADER.ImageBase),hex(pe.FILE_HEADER.TimeDateStamp))
        for s in pe.sections: print("  ",s.Name,hex(s.VirtualAddress),hex(s.Misc_VirtualSize))
        if arch=="i386":
            d=rd(pe,0x7000153c,0x60)
            names=["53c","540","544","548","54c","550","554","558","55c","560","564","568","56c","570","574","578","57c","580","584","588"]
            for i,n in enumerate(names): print("  DAT_70001%s = %d"%(n,struct.unpack_from("<i",d,i*4)[0]))
            print("  bytes 158c..1598:",d[0x50:0x5d].hex(" "))
            print("  hooks table 0x70001090:")
            t=rd(pe,0x70001090,0x1d*8)
            for i in range(0x1d):
                a,b=struct.unpack_from("<II",t,i*8); print("    idx %d -> %08x"%(a,b))
            for vt,n in ((0x700014c0,26),(0x70001528,5)):
                print("  vtable",hex(vt),[hex(x) for x in struct.unpack("<%dI"%n,rd(pe,vt,4*n))])
            for g in (0x7000148c,0x7000149c,0x700014ac,0x700015cc,0x700015dc):
                print("  guid",hex(g),rd(pe,g,16).hex())
            p=rd(pe,0x70004000,0x90)
            for i in range(0,0x88,4):
                a=struct.unpack_from("<I",p,i)[0]
                if 0x70001000<=a<0x70005000:
                    s=rd(pe,a,48)
                    if s[1]==0: t=s.decode("utf-16le").split("\0")[0]; k="W"
                    else: t=s.split(b"\0")[0].decode("latin1"); k="A"
                    print("  ptr %08x -> %08x %s %r"%(0x70004000+i,a,k,t))
