import pefile, sys, struct
base="/home/edrosten/projects/dymo_linux/third_party/dymo_id_1.6.180/x/attached/msi/PFiles64/DYMO/DYMO ID/Drivers/XTL/"
for arch,mon,ptr in (("i386",0x70003000,4),("amd64",0x70004100,8)):
    a=open(base+arch+"/xtl300_mon.dll","rb").read(); b=open(base+arch+"/xtl500_mon.dll","rb").read()
    print(arch,len(a),len(b),"diffs:",[(hex(i),a[i],b[i]) for i in range(min(len(a),len(b))) if a[i]!=b[i]])
    pe=pefile.PE(data=a)
    print(" exports",[(e.name,hex(e.address+pe.OPTIONAL_HEADER.ImageBase)) for e in pe.DIRECTORY_ENTRY_EXPORT.symbols])
    d=pe.get_data(mon-pe.OPTIONAL_HEADER.ImageBase, 4+(4 if ptr==8 else 0)+17*ptr)
    print(" size",hex(struct.unpack_from("<I",d)[0]), [hex(x) for x in struct.unpack_from("<17"+("I" if ptr==4 else "Q"),d,ptr)])
    for s in pe.sections: print("  ",s.Name,hex(s.VirtualAddress),hex(s.Misc_VirtualSize))
    # strings
    for e in pe.DIRECTORY_ENTRY_RESOURCE.entries:
        if e.id==6:
            for blk in e.directory.entries:
                for lang in blk.directory.entries:
                    data=pe.get_data(lang.data.struct.OffsetToData,lang.data.struct.Size); o=0
                    for i in range(16):
                        n=struct.unpack_from("<H",data,o)[0]; o+=2
                        if n: print("  str",(blk.id-1)*16+i,hex(lang.id),repr(data[o:o+2*n].decode("utf-16le")))
                        o+=2*n
    # data section wide strings
    for s in pe.sections:
        if s.Name.startswith(b".data") or s.Name.startswith(b".text") or s.Name.startswith(b".rdata"):
            dd=s.get_data(); import re
            for m in re.finditer(rb"(?:[\x20-\x7e]\x00){5,}",dd):
                print("  w",s.Name.strip(b"\0"),hex(pe.OPTIONAL_HEADER.ImageBase+s.VirtualAddress+m.start()),m.group().decode("utf-16le"))
    print(" imports",[(i.dll,[x.name for x in i.imports]) for i in pe.DIRECTORY_ENTRY_IMPORT])
