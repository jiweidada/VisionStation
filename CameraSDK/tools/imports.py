"""Make x64 import libraries from the C exports in the selected MSYS2 binaries."""
from pathlib import Path
import re
import subprocess
import sys

link,lib,root,out=sys.argv[1:]
for name in ('libaravis-0.8-0','libglib-2.0-0','libgobject-2.0-0'):
    dll=Path(root)/'bin'/(name+'.dll')
    lines=subprocess.check_output([link,'/dump','/exports',dll]).decode('ascii',errors='replace')
    exports=re.findall(r'^\s*\d+\s+[a-fA-F0-9]+\s+[a-fA-F0-9]+\s+((?:arv_|g_)\w+)\b',lines,re.M)
    if not exports:
        raise SystemExit('No C exports from '+str(dll))
    dest=Path(out)
    definition=dest/(name+'.def')
    definition.write_text('LIBRARY '+dll.name+'\nEXPORTS\n'+'\n'.join(exports)+'\n',encoding='ascii')
    subprocess.run([lib,'/nologo','/machine:x64','/def:'+str(definition),'/out:'+str(dest/(name+'.lib'))],
                   stdout=subprocess.DEVNULL,check=True)
