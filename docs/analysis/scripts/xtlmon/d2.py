import pefile,struct
D="/home/edrosten/projects/dymo_linux/third_party/dymo_id_1.6.180/x/attached/msi/PFiles64/DYMO/DYMO ID/Drivers/XTL/"
pe=pefile.PE(D+"amd64/xtl300_mon.dll")
d=pe.get_data(0x4100,0xc0)
print(d.hex(' '))
for i in range(0,0xb0,8): print(hex(0x70004100+i),hex(struct.unpack_from('<Q',d,i)[0]))
p=struct.unpack_from('<Q',d,0xa8)[0]
print(pe.get_data(p-0x70000000,40).decode('utf-16le'))
pe=pefile.PE(D+"i386/xtl300_mon.dll")
print(pe.get_data(0x113c,40).decode('utf-16le'))
for pth in ("i386","amd64"):
    pe=pefile.PE(D+pth+"/xtl300_mon.dll")
    for dbg in getattr(pe,'DIRECTORY_ENTRY_DEBUG',[]):
        print(pth,dbg.entry) if False else print(pth, getattr(dbg.entry,'PdbFileName',None))
