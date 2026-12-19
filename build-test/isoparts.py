import struct, sys
for p in sys.argv[1:]:
    d = open(p, 'rb').read()
    size = len(d)
    print("==", p, size, "bytes")
    mbr = d[:512]
    print("  MBR signature:", "55AA" if mbr[510:512] == b'\x55\xaa' else "none")
    for i in range(4):
        e = mbr[446 + i*16: 446 + (i+1)*16]
        boot, typ = e[0], e[4]
        lba, num = struct.unpack_from('<II', e, 8)
        if typ or num:
            print("  part%d type=0x%02x boot=%d start_lba=%d count=%d (end=%d)" % (i, typ, boot, lba, num, lba + num))
    print("  LBA1 'EFI PART':", d[512:520] == b'EFI PART')
    if d[512:520] == b'EFI PART':
        hdr_lba, bak_lba, first_usable, last_usable = struct.unpack_from('<QQQQ', d, 512 + 24)
        n_entries, entry_size = struct.unpack_from('<II', d, 512 + 80)
        entries_lba = struct.unpack_from('<Q', d, 512 + 72)[0]
        print("  GPT hdr_lba=%d backup=%d usable=[%d,%d] entries=%d x %d at lba %d" % (hdr_lba, bak_lba, first_usable, last_usable, n_entries, entry_size, entries_lba))
        off = entries_lba * 512
        for i in range(n_entries):
            e = d[off + i*entry_size: off + (i+1)*entry_size]
            if e[:16] == b'\0' * 16: continue
            import uuid
            tguid = uuid.UUID(bytes_le=e[:16]); pguid = uuid.UUID(bytes_le=e[16:32])
            fl, sl, el = struct.unpack_from('<QQQ', e, 32)
            print("  GPT entry %d: type=%s start=%d end=%d (%d sectors, %d KB) name=%r" % (i, tguid, sl, el, el - sl + 1, (el - sl + 1) // 2, e[56:128].decode('utf-16le').rstrip('\0')))
    # look for FAT boot sectors near the end (ESP)
    fat_offsets = []
    for off in range(0, size - 512, 512):
        bs = d[off:off + 512]
        if bs[510:512] != b'\x55\xaa':
            continue
        # 只认像引导扇区的: 512 字节/扇区、每簇扇区数是 2 的幂、FAT 标记、文件系统类型串
        bps = struct.unpack_from('<H', bs, 11)[0]
        spc = bs[13]
        if bps != 512 or spc == 0 or (spc & (spc - 1)):
            continue
        if bs[21] not in (0xF0, 0xF8, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF):
            continue
        if bs[54:62] not in (b'FAT12   ', b'FAT16   ', b'FAT32   '):
            continue
        fat_offsets.append(off)
    print("  FAT boot sectors at:", ["%d (lba %d)" % (o, o // 512) for o in fat_offsets[:8]])
