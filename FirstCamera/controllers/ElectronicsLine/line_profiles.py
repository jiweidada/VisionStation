"""Generate fixed full-frame RGB line profiles using the virtual camera's GenICam schema."""
from pathlib import Path
import sys

sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'VirtualCameraLab'))
from catalog import Model
from features import write_description

dest=Path(sys.argv[1])
for product,(key,size) in enumerate([('pico',(1440,600)),('charger',(1280,960)),
                                     ('soic16',(1280,800)),('lqfp48',(1024,1024))],1):
    model=Model('LINE-'+key,'VisionStation',f'VS-LINE-{product}',size,size,None,10,
                (100,100000),1,10,('RGB8',))
    model.validate()
    model.write_device(dest/(key+'.ini'))
    write_description(dest/(key+'.xml'),model)
