#!/usr/bin/env python3
"""Measure allocated sections of successfully compiled, unlinked ARM objects.
This is a residency inventory before garbage collection, not a runtime RAM claim.
"""
import json
from pathlib import Path
import struct
HERE=Path(__file__).resolve().parent.parent
def sections(path):
    data=path.read_bytes()
    if data[:6]!=b'\x7fELF\x01\x01' or struct.unpack_from('<H',data,18)[0]!=40:
        raise ValueError(f'Expected ARM ELF32 LE: {path}')
    offset=struct.unpack_from('<I',data,32)[0]
    stride,count=struct.unpack_from('<HH',data,46)
    total={'code':0,'readonly':0,'data':0,'bss':0}
    for i in range(count):
        _,kind,flags,_,_,size=struct.unpack_from('<6I',data,offset+i*stride)
        if flags&2:
            key='bss' if kind==8 else 'code' if flags&4 else 'data' if flags&1 else 'readonly'
            total[key]+=size
    return total
def main():
    root=HERE/'generated/engine-check';report=json.loads((root/'report.json').read_text())
    result={'engine_linked':False,'measurement':'unlinked object allocated sections before linker garbage collection; not actual Zeebo RAM use',
            'compiled':report['compiled'],'failed':report['failed'],'missing_units':[],'totals':dict.fromkeys(('code','readonly','data','bss'),0),'objects':[]}
    seen=set()
    for row in report['results']:
        if not row['ok']:
            result['missing_units'].append({'source':row['source'],'log':row['log']});continue
        if row['object'] in seen:continue
        seen.add(row['object']);sizes=sections(Path(row['object']))
        for key,value in sizes.items():result['totals'][key]+=value
        result['objects'].append({'source':row['source'],'object':row['object'],**sizes})
    result['objects'].sort(key=lambda j:sum(j[k] for k in result['totals']),reverse=True)
    (root/'memory_inventory.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps({k:v for k,v in result.items() if k not in ('objects','missing_units')},indent=2))
    for row in result['objects'][:8]:print(Path(row['source']).name,{k:row[k] for k in result['totals']})
if __name__=='__main__':main()
