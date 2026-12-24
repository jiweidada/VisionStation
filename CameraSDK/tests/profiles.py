"""Compare SDK frames to the Webots sensor, including all catalogue formats."""
import argparse
import csv
import json
import traceback
from fixture import stage, camera, call
from accept_models import compare
from catalog import MODELS
from PIL import Image

def test(run,ip,profile,count):
    p=profile
    with camera(model=p.name,host=ip,test=True,slot=6) as (d,_):
        log=call(d,[run/'CameraTests.exe','profile',ip,p.serial,str(count)],timeout=90+2*count)
    assert f'{p.identity} gain={p.gain_max_db} ' in log and f'formats={len(p.formats)}' in log
    assert f'exp={p.exposure_us[0]}..{p.exposure_us[1]:g}' in log
    gain='accepted' if p.gain_max_db>=20 else 'rejected'
    assert 'gain20='+gain in log
    with (d/'frames.csv').open(newline='') as f:
        frames=list(csv.DictReader(f))
    by_time={r['simulation_ns']:r for r in frames}
    assert len(frames)==len(by_time)
    assert all(r['sent']=='1' and int(r['capture_latency_us'])>0 for r in frames)
    assert int(frames[0]['exposure_us'])==2500
    assert abs(float(frames[0]['gain_db'])-1/p.gain_units_per_db)<1e-6
    checks={}
    for i,fmt in enumerate(p.formats):
        assert f'{fmt} gainMax={p.limit(fmt)}' in log
        folder=d/fmt
        checks[fmt]=compare(d,folder,p,fmt)
        with Image.open(folder/'capture.png') as verified:
            assert verified.convert('RGB').tobytes()==(folder/'rgb.bin').read_bytes(),fmt
        with (folder/'shot.csv').open(newline='') as f:
            shots=list(csv.DictReader(f))
        assert len(shots)==(1 if i else count)
        for row in shots:
            ref=by_time[row['simulation_ns']]
            assert ref['frame']==row['frame'] and int(ref['exposure_us'])==10000
            assert float(ref['gain_db'])==0
        print('PASS raw and RGB',fmt,checks[fmt],flush=True)
    assert len(frames)==count+len(p.formats)+11, 'Unexpected extra exposures'
    events=(d/'camera.log').read_text()
    assert 'SEND_ERROR' not in events and 'SENSOR_TIMEOUT' not in events
    return dict(model=p.name,serial=p.serial,scene=str(d),formats=checks,
                matched_default=count,gain20=gain,triggered=len(frames)-10,preview=10)

if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--model',action='append',choices=list(MODELS))
    parser.add_argument('--address',default='127.0.0.1')
    parser.add_argument('--count',type=int,default=100)
    parser.add_argument('--fail-fast',action='store_true')
    args=parser.parse_args()
    if not 1<=args.count<=10000:
        parser.error('count must be 1..10000')
    run=stage('profiles')
    result={}
    for key in args.model or list(MODELS):
        print('Testing',key,flush=True)
        try:
            result[key]=test(run,args.address,MODELS[key],args.count)
        except Exception as exc:
            traceback.print_exc()
            result[key]=dict(error=str(exc) or type(exc).__name__)
            if args.fail_fast:
                raise
        finally:
            (run/'profiles.json').write_text(json.dumps(result,indent=2))
    failed=[key for key,row in result.items() if 'error' in row]
    if failed:
        raise SystemExit('Failed: '+', '.join(failed))
    print('PASS profiles',len(result),'formats',sum(len(row['formats']) for row in result.values()))
