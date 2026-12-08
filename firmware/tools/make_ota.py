#!/usr/bin/env python3
"""Build a standard Zigbee OTA wrapper and Z2M local index from the ESP app."""
import argparse
import hashlib
import json
import struct
from pathlib import Path
MANUFACTURER=0xfff1
IMAGE_TYPE=1
SLOT_SIZE=0x1c0000
def pack(app):
    if len(app)>SLOT_SIZE or len(app)<256 or app[0]!=0xe9 or struct.unpack_from('<I',app,32)[0]!=0xabcd5432:
        raise ValueError('Not a PanelLog ESP app or does not fit slot')
    ver=app[48:80].split(b'\0')[0].decode('ascii')
    project=app[80:112].split(b'\0')[0]
    if project!=b'panellog': raise ValueError('Wrong ESP project')
    parts=[int(x) for x in ver.split('.')]
    if len(parts)!=3 or any(not 0<=x<=255 for x in parts): raise ValueError('Expected major.minor.patch')
    version=(parts[0]<<24)|(parts[1]<<16)|(parts[2]<<8)
    hdr=struct.pack('<IHHHHHIH32sI',0x0beef11e,0x0100,56,0,MANUFACTURER,IMAGE_TYPE,version,2,
                    ('PanelLog '+ver).encode('ascii'),56+6+len(app))
    return hdr+struct.pack('<HI',0,len(app))+app,ver,version
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('app',type=Path);p.add_argument('output',type=Path)
    a=p.parse_args();a.output.mkdir(parents=True,exist_ok=True)
    data,ver,version=pack(a.app.read_bytes())
    name=f'PanelLog-{ver}.zigbee'
    (a.output/name).write_bytes(data)
    index=[{'manufacturerCode':MANUFACTURER,'imageType':IMAGE_TYPE,'fileVersion':version,'fileSize':len(data),
            'sha512':hashlib.sha512(data).hexdigest(),'url':name,'modelId':'PanelLog'}]
    (a.output/'panellog-ota-index.json').write_text(json.dumps(index,indent=2)+'\n')
    print(name,len(data),hex(version))
if __name__=='__main__':main()
