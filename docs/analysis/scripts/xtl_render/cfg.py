import sys,pefile,struct
for a in ('amd64','i386'):
  for n in ('xtl300','xtl500'):
    pe=pefile.PE(f"{sys.argv[1]}/{a}/{n}.dll")
    base=pe.OPTIONAL_HEADER.ImageBase
    img=pe.get_memory_mapped_image()
    i=img.find(b"PrePrintedHeader\0")
    j=(i+17+3)&~3
    print(a,n,"PrePrintedHeader @",hex(base+i),"cfg @",hex(base+j))
    d=img[j:j+0x34]
    print("  ints:",struct.unpack("<13i",d))
    f=img[j+0x34:j+0x34+16]
    print("  flags @",hex(base+j+0x34),f.hex(' '))
    k=img.find("Software".encode('utf-16le'))
    e=img.find(b"\0\0\0",k)
    print("  reg:",img[k:e+1].decode('utf-16le'))
    # wide strings
    import re
    for m in re.finditer(rb'(?:[\x20-\x7e]\x00){4,}',img[:0x5000]):
        print("  W",hex(base+m.start()),m.group().decode('utf-16le'))
    for m in re.finditer(rb'[\x20-\x7e]{5,}',img[0x1000:0x2000] if a=='i386' else img[0x1000:0x1900]):
        pass
