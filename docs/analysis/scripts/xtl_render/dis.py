import sys, pefile, capstone
path, start, end = sys.argv[1], int(sys.argv[2],16), int(sys.argv[3],16)
pe = pefile.PE(path)
base = pe.OPTIONAL_HEADER.ImageBase
is64 = pe.FILE_HEADER.Machine == 0x8664
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64 if is64 else capstone.CS_MODE_32)
data = pe.get_data(start-base, end-start)
imports = {}
if hasattr(pe,'DIRECTORY_ENTRY_IMPORT'):
    for e in pe.DIRECTORY_ENTRY_IMPORT:
        for i in e.imports:
            imports[i.address] = (i.name or b'?').decode()
for i in md.disasm(data, start):
    print(f"{i.address:08x}: {i.bytes.hex():<24} {i.mnemonic} {i.op_str}")
