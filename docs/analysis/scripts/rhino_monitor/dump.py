import sys, pefile, struct
for p in sys.argv[1:]:
    pe = pefile.PE(p)
    print("==", p[-30:], hex(pe.OPTIONAL_HEADER.ImageBase), "ts", hex(pe.FILE_HEADER.TimeDateStamp), "cksum", hex(pe.OPTIONAL_HEADER.CheckSum))
    for s in pe.sections: print(s.Name, hex(s.VirtualAddress), hex(s.Misc_VirtualSize), hex(s.PointerToRawData))
    for e in pe.DIRECTORY_ENTRY_EXPORT.symbols: print("export", e.name, hex(e.address))
    d = [s for s in pe.sections if s.Name.startswith(b'.data')][0]
    data = d.get_data()[:0xa0]
    is64 = pe.FILE_HEADER.Machine == 0x8664
    n = 8 if is64 else 4
    for i in range(0, len(data)-n+1, n):
        v = int.from_bytes(data[i:i+n], 'little')
        print("  .data+%02x: %x" % (i, v))
    # strings
    if hasattr(pe, 'DIRECTORY_ENTRY_RESOURCE'):
        for t in pe.DIRECTORY_ENTRY_RESOURCE.entries:
            if t.id == 6:
                for blk in t.directory.entries:
                    for lang in blk.directory.entries:
                        rva = lang.data.struct.OffsetToData; size = lang.data.struct.Size
                        b = pe.get_data(rva, size); off = 0
                        for k in range(16):
                            ln = struct.unpack_from('<H', b, off)[0]; off += 2
                            s = b[off:off+2*ln].decode('utf-16le'); off += 2*ln
                            if ln: print("  STR id=%d lang=%x: %r" % ((blk.id-1)*16+k, lang.id, s))
            elif t.id == 16:
                for blk in t.directory.entries:
                    for lang in blk.directory.entries:
                        b = pe.get_data(lang.data.struct.OffsetToData, lang.data.struct.Size)
                        print("  VERSION:", b.decode('utf-16le', 'replace').replace('\x00',' ')[:600])
    if hasattr(pe,'DIRECTORY_ENTRY_IMPORT'):
        for imp in pe.DIRECTORY_ENTRY_IMPORT:
            print(" import", imp.dll, [ (i.name or b'').decode() for i in imp.imports])
