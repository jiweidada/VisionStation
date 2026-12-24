"""Fast offline checks. From VirtualCameraLab: python -m unittest discover -s tests"""
import configparser
from dataclasses import replace
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET
import numpy as np

from catalog import MODELS, DEFAULT_MODEL, PFNC, load_catalog
from capture import demosaic_rg
from features import write_description
from run import choose_model


class Profiles(unittest.TestCase):
    def test_device_and_xml_agree(self):
        guids=set()
        with tempfile.TemporaryDirectory() as folder:
            xml=Path(folder)/'camera.xml'
            ini=Path(folder)/'camera.ini'
            for p in MODELS.values():
                with self.subTest(model=p.name):
                    write_description(xml,p)
                    p.write_device(ini)
                    cfg=configparser.ConfigParser()
                    cfg.read(ini)
                    c=cfg['camera']
                    root=ET.parse(xml).getroot()
                    self.assertEqual(root.get('ModelName'),c['identity'])
                    self.assertNotIn(root.get('VersionGuid'),guids)
                    guids.add(root.get('VersionGuid'))
                    nodes={obj.get('Name'):obj for obj in root}
                    for n in root.iter():
                        tag=n.tag.split('}')[-1]
                        if tag in ('pValue','pVariable','pFeature','pIsLocked','pMax','pPort'):
                            self.assertIn(n.text,nodes)
                    def value(key,child='Value'):
                        return nodes[key].find('{*}'+child).text
                    for key in ('SensorWidth','SensorHeight','DefaultHeight','DefaultWidth'):
                        self.assertEqual(int(value(key)),int(c[key.removeprefix('Default')]))
                    self.assertEqual(int(value('GainUnitsPerDb')),int(c['gainScale']))
                    self.assertEqual(int(value('ExposureTime','Min')),int(c['exposureMin']))
                    self.assertEqual(int(value('ExposureTime','Max')),int(c['exposureMax']))
                    self.assertEqual(int(value('DefaultPixelFormat')),PFNC[p.formats[0]])
                    self.assertEqual([int(v) for v in c['formats'].split(';')],
                                     [int(el.find('{*}Value').text) for el in nodes['PixelFormat'].findall('{*}EnumEntry')])
                    self.assertEqual(int(value('OffsetX','Inc')),p.increment)
                    self.assertEqual(int(value('OffsetY','Inc')),p.increment)

    def test_sensor_geometry(self):
        self.assertEqual(MODELS['acA2440-20gc'].origin,(8,4))
        self.assertEqual(MODELS['MER2-503-23GC'].origin,(0,0))
        self.assertAlmostEqual(MODELS['MV-CA013-A0GM'].fov(0.08),0.08)
        self.assertGreater(MODELS['acA2440-20gc'].fov(0.08),0.08)

    def test_validation(self):
        p=MODELS['MER2-503-23GC']
        for kw in [dict(formats=('Unknown',)),dict(formats=()),dict(gain_units_per_db=0),
                   dict(exposure_us=(20,1)),dict(output=(3000,2048)),dict(output=(2446,2048)),
                   dict(serial='too long' * 6),dict(sensor=(-1,2)),dict(gain_max_12_db=25)]:
            with self.subTest(kw=kw),self.assertRaises(ValueError):
                replace(p,**kw).validate()
        with tempfile.TemporaryDirectory() as folder:
            path=Path(folder)/'bad.json'
            path.write_text(json.dumps([vars(p),vars(p)]))
            with self.assertRaisesRegex(ValueError,'Duplicate'):
                load_catalog(path)

    def test_mosaic_no_channel_swap(self):
        raw=np.tile(np.array([[213,70],[70,14]],np.uint8),(5,6))
        result=demosaic_rg(raw)
        self.assertEqual(result.shape,(10,12,3))
        self.assertTrue((result==[213,70,14]).all())

    def test_selection(self):
        with patch('builtins.print'):
            for i,name in enumerate(MODELS):
                with patch('builtins.input',side_effect=['wrong',str(i)]):
                    self.assertEqual(choose_model(),name)
            with patch('builtins.input',return_value=''):
                self.assertEqual(choose_model(),DEFAULT_MODEL)


if __name__=='__main__':
    unittest.main()
