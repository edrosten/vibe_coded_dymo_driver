import pefile,struct,sys
D="/home/edrosten/projects/dymo_linux/third_party/dymo_id_1.6.180/x/attached/msi/PFiles64/DYMO/DYMO ID/Drivers/Rhino/"
for arch,tab,n,psz,eoj in (("i386",0x70003000,18,4,0x70003048),("amd64",0x70004100,18,8,0x70004190)):
    pe=pefile.PE(D+arch+"/rhino6000mon.dll"); raw=open(D+arch+"/rhino6000mon.dll","rb").read()
    b=pe.OPTIONAL_HEADER.ImageBase
    d=pe.get_data(tab-b,n*psz)
    print(arch,[hex(x) for x in struct.unpack("<%d%s"%(n,"I" if psz==4 else "Q"),d)])
    print(" eoj str:",pe.get_data(eoj-b,24).decode("utf-16le","replace"))
    print(" abs ptr refs to EOJ:",raw.count(struct.pack("<I",eoj)))
    if arch=="amd64":
        # rip-relative refs: scan .text for disp32 hitting eoj
        for s in pe.sections:
            if s.Name.startswith(b".text"):
                t=s.get_data(); va=b+s.VirtualAddress; c=0
                for i in range(len(t)-4):
                    if va+i+4+struct.unpack_from("<i",t,i)[0]==eoj: c+=1; print("  rip ref at",hex(va+i))
                print(" rip refs:",c)
    for e in pe.DIRECTORY_ENTRY_RESOURCE.entries:
        if e.id==6:
            for e2 in e.directory.entries:
                for e3 in e2.directory.entries:
                    dd=pe.get_data(e3.data.struct.OffsetToData,e3.data.struct.Size); o=0
                    for k in range(16):
                        L=struct.unpack_from("<H",dd,o)[0]; o+=2
                        if L: print("  str",(e2.id-1)*16+k,dd[o:o+2*L].decode("utf-16le")[:60])
                        o+=2*L
