import pefile
pe=pefile.PE("/home/edrosten/projects/dymo_linux/third_party/dymo_id_1.6.180/x/attached/msi/PFiles64/DYMO/DYMO ID/Drivers/Rhino/i386/rhino6000.dll")
for va in (0x700013f0,0x70001400,0x70001408,0x70001370,0x70001384):
    d=pe.get_data(va-0x70000000,24); print(hex(va),d[:d.index(0)])
import struct
print([hex(x) for x in struct.unpack("<26I",pe.get_data(0x14c0,104))])
