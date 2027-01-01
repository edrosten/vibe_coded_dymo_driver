import pefile,sys,uuid
pe=pefile.PE(sys.argv[1]); base=pe.OPTIONAL_HEADER.ImageBase
for a in sys.argv[2:]:
    d=pe.get_data(int(a,16)-base,16)
    print(a, d.hex(), str(uuid.UUID(bytes_le=d)))
