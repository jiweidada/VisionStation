"""Trigger an independent simulated GigE camera. Keep the original payload beside the PNG."""
import argparse
from datetime import datetime
import json
import subprocess
import uuid
import numpy as np
from PIL import Image

from paths import OUT
from run import HOST, check_host, tool


def demosaic_rg(mosaic):
    """Bilinear RGGB preview. Original wire bytes are preserved separately."""
    h,w=mosaic.shape
    if w%2 or h%2:
        raise ValueError("Expected even BayerRG dimensions")
    data=np.pad(mosaic.astype(np.uint16),1,mode='reflect')
    rgb=np.empty((h,w,3),dtype=np.uint8)
    for y,x in [(0,0),(0,1),(1,0),(1,1)]:
        def at(dy,dx):
            return data[y+1+dy:h+1+dy:2,x+1+dx:w+1+dx:2]
        out=rgb[y::2,x::2]
        lr=at(0,-1)+at(0,1)
        ud=at(-1,0)+at(1,0)
        if y==x:
            out[:,:,y*2]=at(0,0)
            out[:,:,1]=(lr+ud+2)//4
            out[:,:,2-y*2]=(at(-1,-1)+at(-1,1)+at(1,-1)+at(1,1)+2)//4
        else:
            out[:,:,1]=at(0,0)
            out[:,:,y*2]=(lr+1)//2
            out[:,:,2-y*2]=(ud+1)//2
    return rgb


def preview(folder):
    meta=json.loads((folder/'frame.json').read_text(encoding='utf-8'))
    w,h=meta['width'],meta['height']
    fmt=meta['pixel_format']
    raw=(folder/'received.raw').read_bytes()
    if len(raw)!=meta['payload']:
        raise ValueError('Received byte count differs from frame metadata')
    if fmt=='RGB8':
        pixels=np.frombuffer(raw,np.uint8).reshape(h,w,3)
    else:
        if not fmt.startswith(('Mono','BayerRG')):
            raise ValueError('Unsupported format '+fmt)
        if fmt.endswith('8'):
            pixels=np.frombuffer(raw,np.uint8).reshape(h,w)
        else:
            bits=int(fmt[-2:])
            words=np.frombuffer(raw,{'big':'>u2','little':'<u2'}[meta['byte_order']]).reshape(h,w)
            maximum=(1<<bits)-1
            if words.max()>maximum:
                raise ValueError('Unpacked pixel exceeds bit depth')
            pixels=((words.astype(np.uint32)*255+maximum//2)//maximum).astype(np.uint8)
        if fmt.startswith('BayerRG'):
            pixels=demosaic_rg(pixels)
    output=folder/'capture.png'
    Image.fromarray(pixels).save(output)
    return output


def snapshot(host,exposure,gain,pixel_format='auto'):
    check_host(host)
    folder=OUT/'shots'/(datetime.now().strftime('%Y%m%d-%H%M%S-')+uuid.uuid4().hex[:6])
    folder.mkdir(parents=True)
    tool(folder,[OUT/'CameraProbe.exe','--shot',host,str(exposure),str(gain),pixel_format])
    output=preview(folder)
    print('Received image:',output,flush=True)
    return output


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--address',default=HOST)
    parser.add_argument('--exposure',type=int,default=10000,help='Manual exposure in microseconds')
    parser.add_argument('--gain',type=float,default=0,help='Manual gain in dB')
    parser.add_argument('--format',default='auto',help='Use a supported PFNC format, e.g. BayerRG12')
    args=parser.parse_args()
    try:
        snapshot(args.address,args.exposure,args.gain,args.format)
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        parser.exit(1,f'Capture failed: {error}\n')
