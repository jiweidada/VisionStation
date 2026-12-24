"""仅在子进程中加入本项目依赖路径。"""
import os
from pathlib import Path
ROOT = Path(__file__).resolve().parent
LAB = ROOT.parent
OUT = ROOT/'build'
WB = LAB/'Webots'
PROJECT = LAB/'FirstCamera'
BIN = WB/'msys64/ucrt64/bin'
SDK = OUT/'ucrt64'
ENV = dict(os.environ, WEBOTS_HOME=str(WB))
ENV['PATH'] = os.pathsep.join(map(str,[SDK/'bin', BIN/'cpp', BIN, WB/'lib/controller', WB/'msys64/usr/bin', os.environ['PATH']]))
