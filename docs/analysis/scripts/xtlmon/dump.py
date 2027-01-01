import pefile,sys,struct
D="/home/edrosten/projects/dymo_linux/third_party/dymo_id_1.6.180/x/attached/msi/PFiles64/DYMO/DYMO ID/Drivers/XTL/"
def load(p): return open(D+p,'rb').read()
for arch in ("i386","amd64"):
    a=load(arch+"/xtl300_mon.dll"); b=load(arch+"/xtl500_mon.dll")
    diffs=[i for i in range(min(len(a),len(b))) if a[i]!=b[i]]
    print(arch,len(a),len(b),"ndiff",len(diffs),[hex(x) for x in diffs[:80]])
    pe=pefile.PE(data=a); pb=pefile.PE(data=b)
    print(" imagebase",hex(pe.OPTIONAL_HEADER.ImageBase),"ts",hex(pe.FILE_HEADER.TimeDateStamp),hex(pb.FILE_HEADER.TimeDateStamp))
    for s in pe.sections: print(" ",s.Name,hex(s.VirtualAddress),hex(s.Misc_VirtualSize),hex(s.PointerToRawData),hex(s.SizeOfRawData))
    for i in diffs:
        print("  off",hex(i),"rva",hex(pe.get_rva_from_offset(i) or 0),hex(a[i]),hex(b[i]))
    for s in pe.sections:
        if s.Name.startswith(b".data"):
            d=s.get_data()[:0xa0]
            print(" .data:",d.hex(' '))
    print(" exports",[(e.name,hex(e.address)) for e in pe.DIRECTORY_ENTRY_EXPORT.symbols])
    print(" imports")
    for e in pe.DIRECTORY_ENTRY_IMPORT:
        print("  ",e.dll,[i.name.decode() if i.name else i.ordinal for i in e.imports])
    # resources
    for name,p in (("300",pe),("500",pb)):
      for t in p.DIRECTORY_ENTRY_RESOURCE.entries:
        tid=t.id
        for n in t.directory.entries:
            for l in n.directory.entries:
                data=p.get_data(l.data.struct.OffsetToData,l.data.struct.Size)
                print("  res",name,"type",tid,t.name,"name",n.id,n.name,"lang",hex(l.id),"size",len(data))
                if tid==6:
                    off=0
                    for k in range(16):
                        ln=struct.unpack_from("<H",data,off)[0]; off+=2
                        s=data[off:off+ln*2].decode('utf-16le'); off+=ln*2
                        if ln: print("     ID",(n.id-1)*16+k,repr(s))
                elif tid==16:
                    txt=data.decode('utf-16le',errors='replace')
                    import re
                    print("     ver strings:",[x for x in re.findall(r'[\x20-\x7e]{3,}',txt)])
