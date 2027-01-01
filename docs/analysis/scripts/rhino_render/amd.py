import pefile,struct
D="/home/edrosten/projects/dymo_linux/third_party/dymo_id_1.6.180/x/attached/msi/PFiles64/DYMO/DYMO ID/Drivers/Rhino/amd64/"
for n in ("rhino6000.dll","rhino6500.dll"):
    pe=pefile.PE(D+n)
    va=pe.get_rva_from_offset(0xbe0)-8
    d=pe.get_data(va,0x60)
    print(n,hex(va+pe.OPTIONAL_HEADER.ImageBase),struct.unpack("<20i",d[:80]),d[80:93].hex(" "))
