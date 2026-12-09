"""Make a partial ARM ELF module's already-deduplicated COMDAT groups resident.
Equivalent to force-group-allocation for the old VM binutils, which lacks that option.
No code, symbol values or relocations are removed or changed.
"""
import struct
from pathlib import Path

def normalize(path):
    p=Path(path);data=bytearray(p.read_bytes())
    if data[:6]!=b'\x7fELF\x01\x01' or len(data)<52 or struct.unpack_from('<H',data,18)[0]!=40:raise ValueError('Expected ARM ELF32 little endian')
    offset=struct.unpack_from('<I',data,32)[0];stride,count=struct.unpack_from('<HH',data,46)
    if stride<40 or offset+stride*count>len(data):raise ValueError('Invalid section table')
    n=0
    for i in range(count):
        at=offset+i*stride;kind,flags=struct.unpack_from('<II',data,at+4)
        if kind==17:
            # Group membership is no longer used after this module's partial
            # link selected its single template definition. Retain every member.
            struct.pack_into('<I',data,at,0);struct.pack_into('<I',data,at+4,0)
            struct.pack_into('<I',data,at+20,0);struct.pack_into('<I',data,at+24,0);struct.pack_into('<I',data,at+28,0);n+=1
        if flags&0x200:struct.pack_into('<I',data,at+8,flags&~0x200)
    p.write_bytes(data);return n
if __name__=='__main__':
    import sys
    print('Resident COMDAT groups:',normalize(sys.argv[1]))
