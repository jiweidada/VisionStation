"""Validated, data-driven device profiles. One model generates both endpoints of the device."""
from dataclasses import dataclass
from pathlib import Path
import json
import math
import re
import uuid

PFNC = {
    'Mono8': 0x01080001, 'Mono10': 0x01100003, 'Mono12': 0x01100005,
    'BayerRG8': 0x01080009, 'BayerRG10': 0x0110000D, 'BayerRG12': 0x01100011,
    'RGB8': 0x02180014,
}
DEFAULT_MODEL = 'VS-GIGE-1280'

@dataclass(frozen=True)
class Model:
    name: str
    brand: str
    serial: str
    sensor: tuple
    output: tuple
    pitch_um: float | None
    rated_fps: float
    exposure_us: tuple
    gain_units_per_db: int
    gain_max_db: int
    formats: tuple
    gain_max_12_db: int | None = None

    @property
    def identity(self):
        return self.name if self.name == DEFAULT_MODEL else 'VS-'+self.name

    @property
    def increment(self):
        # Keep the RGGB phase invariant when the ROI moves.
        return 2 if any(f.startswith('Bayer') for f in self.formats) else 1

    @property
    def origin(self):
        return tuple((s-d)//2 for s,d in zip(self.sensor,self.output))

    def limit(self, fmt):
        return self.gain_max_12_db if fmt.endswith('12') and self.gain_max_12_db else self.gain_max_db

    def guid(self, revision=False):
        # Separate client-side XML caches even when a serial number is overridden.
        key = self.identity if not revision else 'v2/'+repr(self)
        return str(uuid.uuid5(uuid.NAMESPACE_URL, 'urn:visionstation:camera:'+key)).upper()

    def fov(self, base):
        if self.pitch_um is None:
            return base
        # Keep the simulated lens and distance fixed. The Hikrobot sensor spans 6.144 mm.
        return 2*math.atan(math.tan(base/2)*self.sensor[0]*self.pitch_um/(1280*4.8))

    def validate(self):
        def require(ok, detail):
            if not ok:
                raise ValueError(f'{self.name}: invalid {detail}')
        require(re.fullmatch('[A-Za-z0-9_-]{1,28}',self.name) and
                re.fullmatch('[A-Za-z0-9_-]{1,15}',self.serial) and
                re.fullmatch('[A-Za-z0-9_-]{1,15}',self.brand), 'identity')
        require(self.formats and len(set(self.formats))==len(self.formats) and
                all(f in PFNC for f in self.formats), 'formats')
        require(len(self.sensor)==len(self.output)==2 and all(
            type(s) is int and type(d) is int and 0<d<=s<=4096 and not s%self.increment and
            not d%self.increment and (s-d)%(2*self.increment)==0
            for s,d in zip(self.sensor,self.output)), 'geometry or Bayer phase')
        require(self.pitch_um is None or 0<self.pitch_um<=100, 'pitch')
        require(5<=self.rated_fps<=1000, 'frame rate')
        require(len(self.exposure_us)==2 and all(type(t) is int for t in self.exposure_us)
                and 0<self.exposure_us[0]<=10000<=self.exposure_us[1]<=10000000, 'exposure range')
        require(self.gain_units_per_db in (1,10) and type(self.gain_max_db) is int and
                0<self.gain_max_db<=60 and (self.gain_max_12_db is None or
                type(self.gain_max_12_db) is int and 0<self.gain_max_12_db<=self.gain_max_db), 'gain')

    def write_device(self, file):
        values = dict(identity=self.identity, brand=self.brand, reference=self.name,
                      sensorWidth=self.sensor[0], sensorHeight=self.sensor[1],
                      width=self.output[0], height=self.output[1], increment=self.increment,
                      exposureMin=self.exposure_us[0], exposureMax=self.exposure_us[1],
                      gainScale=self.gain_units_per_db, minPeriod=int(1_000_000/self.rated_fps),
                      formats=';'.join(str(PFNC[f]) for f in self.formats),
                      gainLimits=';'.join(str(self.limit(f)*self.gain_units_per_db) for f in self.formats))
        file.write_text('[camera]\n'+''.join(f'{k}={v}\n' for k,v in values.items()),encoding='ascii')


def load_catalog(path=Path(__file__).parent/'models'/'catalog.json'):
    result={}
    for row in json.loads(path.read_text(encoding='utf-8')):
        for key in ('formats','sensor','output','exposure_us'):
            row[key]=tuple(row[key])
        model=Model(**row)
        model.validate()
        if any(x.name.casefold()==model.name.casefold() or x.serial==model.serial for x in result.values()):
            raise ValueError('Duplicate model or serial '+model.name)
        result[model.name]=model
    if DEFAULT_MODEL not in result:
        raise ValueError('Missing default profile')
    return result

MODELS=load_catalog()
