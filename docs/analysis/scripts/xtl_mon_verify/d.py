import pefile
base="/home/edrosten/projects/dymo_linux/third_party/dymo_id_1.6.180/x/attached/msi/PFiles64/DYMO/DYMO ID/Drivers/XTL/"
for arch,va,n in (("i386",0x70003040,0x30),("amd64",0x70004180,0x40)):
    pe=pefile.PE(base+arch+"/xtl300_mon.dll"); d=pe.get_data(va-0x70000000,n)
    for i in range(0,n,16): print(arch,hex(va+i),d[i:i+16].hex(' '))
    raw=open(base+arch+"/xtl300_mon.dll","rb").read()
    import struct
    for t in (0x70003048,0x70004190):
        print(" ptr refs to",hex(t),[hex(i) for i in range(len(raw)-4) if raw[i:i+4]==struct.pack("<I",t)])
