"""仅在子进程中加入本项目依赖路径。"""
import os
from pathlib import Path
ROOT = Path(__file__).resolve().parent
SIMULATION = ROOT.parent
OUT = ROOT/'build'
WB = Path(os.environ.get('WEBOTS_HOME') or SIMULATION.parent/'Webots').resolve()
PROJECT = SIMULATION/'ProductionLine'
TRAYS = SIMULATION/'ElectronicsTray'
BIN = WB/'msys64/ucrt64/bin'
SDK = OUT/'ucrt64'
ENV = dict(os.environ, WEBOTS_HOME=str(WB))
ENV['PATH'] = os.pathsep.join(map(str,[SDK/'bin', BIN/'cpp', BIN, WB/'lib/controller', WB/'msys64/usr/bin', os.environ['PATH']]))
