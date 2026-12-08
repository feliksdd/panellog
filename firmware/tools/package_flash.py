#!/usr/bin/env python3
"""Package UART migration/recovery artifacts, local converter, OTA test image."""
import argparse
import hashlib
from pathlib import Path
import zipfile
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('build',type=Path);p.add_argument('output',type=Path)
    p.add_argument('--ota',type=Path,help='directory containing higher-version Zigbee OTA and index')
    a=p.parse_args()
    root=Path(__file__).resolve().parents[1]
    names=['bootloader/bootloader.bin','partition_table/partition-table.bin','panellog.bin',
           'flash_args','flasher_args.json','ota_data_initial.bin']
    files={n:(a.build/n).read_bytes() for n in names}
    for n in ['tools/panellog_uart.py','zigbee2mqtt/panellog.mjs','ZIGBEE.md','partitions.csv']:
        files[n.split('/')[-1]]=(root/n).read_bytes()
    if a.ota:
        for f in a.ota.iterdir():
            if f.suffix in ('.zigbee','.json'):files['ota/'+f.name]=f.read_bytes()
    manifest=''.join(f'{hashlib.sha256(v).hexdigest()}  {n}\n' for n,v in sorted(files.items()))
    with zipfile.ZipFile(a.output,'w',zipfile.ZIP_DEFLATED) as z:
        for n,v in files.items():z.writestr(n,v)
        z.writestr('SHA256SUMS',manifest)
if __name__=='__main__':main()
