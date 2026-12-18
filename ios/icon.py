"""Package the icon already present in the supported PE as iOS PNG sizes."""
from pathlib import Path
import struct
import subprocess
import pefile
pe=pefile.PE('../OpenSA2-input/sonic2app.exe',fast_load=True)
pe.parse_data_directories(directories=[2])
group=next(item for item in pe.DIRECTORY_ENTRY_RESOURCE.entries if item.id==3)
entry=max(group.directory.entries,key=lambda e:e.directory.entries[0].data.struct.Size)
d=entry.directory.entries[0].data.struct
data=pe.get_data(d.OffsetToData,d.Size)
assert struct.unpack_from('<III',data)==(40,256,512)
out=Path('private/generated')
icon=out/'App.ico'
icon.write_bytes(struct.pack('<HHHBBBBHHII',0,1,1,0,0,0,0,1,32,len(data),22)+data)
for name,size in [('Icon60@2x',120),('Icon60@3x',180),('Icon76@2x',152),('Icon83.5@2x',167)]:
    subprocess.run(['sips','-s','format','png','-z',str(size),str(size),icon,'--out',out/(name+'.png')],check=True,stdout=subprocess.DEVNULL)
