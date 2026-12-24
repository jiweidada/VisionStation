"""从原有四孔线生成四个独立的电子件工位。只写 *_line.wbt，不改模板和产品 PROTO。"""
import csv
from math import acos, atan, sin, cos, radians, sqrt, tan
from pathlib import Path
import re

PROJECT = Path(__file__).resolve().parents[1]
WORLD = PROJECT / "worlds"
MODELS = PROJECT.parent / "ElectronicsTray"
LINES = (
    ("pico", "PicoScanTray", "Pico", 1511),
    ("charger", "ChargerScanTray", "4056 PCB", 1512),
    ("soic16", "Soic16ScanTray", "SOIC-16", 1513),
    ("lqfp48", "Lqfp48ScanTray", "LQFP-48", 1514),
)
# 固定光心。横向视场单位 mm，纵向按传感器宽高比确定。
OPTICS = {"pico": (1440,600,58), "charger": (1280,960,27),
          "soic16": (1280,800,13.2), "lqfp48": (1024,1024,11.2)}
# D 盘旋转芯片，E 盘用超差几何，F 盘让单根引脚绕根部弯曲或让 USB 偏位。
# 缺件由控制器在装盘时隐藏独立的元件节点，判定端只读取相机图像。
VARIATIONS = {
    "pico": {"E":"scale02 1 0.985 1", "F":"usbShift01 0.00044 0 0"},
    "charger": {"D":"turn02 0 0 1 3.14159265359", "E":"scale03 1 0.96 1"},
    "soic16": {"D":"orientation06 0 0 1 -1.57079632679", "E":"scale04 0.93 1 1",
               "F":"turn16 0 0 1 0.44"},
    "lqfp48": {"D":"orientation06 0 0 1 1.57079632679", "E":"scale04 0.94 1 1",
               "F":"turn12 0 0 1 0.19"}
}
NUMBER = r"([+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][-+]?\d+)?)"
VECTOR = re.compile(r"\b(translation|size|location)" + (r"\s+" + NUMBER) * 3)
DISTANCE = re.compile(r"\b(radius|height|maxPosition|maxVelocity|minStop|maxStop)\s+" + NUMBER)


def fmt(value):
    return f"{value:.10g}"


def fit(block, y_scale=.4):
    """只变换机架和执行机构的长度量。保持轴向、材料、旋转角和产品网格不变。"""
    def vector(m):
        values = [float(m[i + 2]) * k for i, k in enumerate((.4, y_scale, .4))]
        return m[1] + " " + " ".join(map(fmt, values))

    block = VECTOR.sub(vector, block)
    return DISTANCE.sub(lambda m: m[1] + " " + fmt(float(m[2]) * .4), block)


def station():
    src = (WORLD / "tray_pockets.wbt").read_text(encoding="utf-8")
    def section(start, end):
        i = src.index(start)
        return src[i:src.index(end, i)]

    # 盘宽 140 -> 56，带面节距 480 -> 120，六盘只向出料口移动一次。
    base = fit(section("DEF WORKTABLE Pose", "DEF CONVEYOR Pose"))
    base += fit(section("DEF CONVEYOR Pose", "# One-way feed"), .25)
    # 保持两侧夹紧面和盘的宽度相符，NG 位沿输送方向缩短成 96 mm 中心距。
    ng = fit(section("# Empty NG table", "DEF CAMERA_MOUNT Pose"), .2)
    mount = section("DEF CAMERA_MOUNT Pose", "DEF INSPECTION_NEST Pose")
    for z in ("0.371", "0.364"):
        old = "Pose {\n      translation 0 0 " + z + "\n"
        assert mount.count(old) == 1
        mount = mount.replace(old, old.replace("Pose", "Transform") + "      scale 0.4 0.4 0.4\n")
    # 载台缩短，四个气缸仍用圆形活塞和 8 mm 有效行程。
    nest = section("DEF INSPECTION_NEST Pose", "DEF CYL_FRONT_LEFT_BODY Pose")
    split = nest.index("Pose {", nest.index("translation 0.295 0.068 0.01457"))
    nest = fit(nest[:split]) + fit(nest[split:], .2)
    bodies = section("DEF CYL_FRONT_LEFT_BODY Pose", "DEF TRANSFER_ARM Pose")
    for end in ("FRONT", "REAR"):
        for side, offset in (("LEFT", "-0.054"), ("RIGHT", "0.054")):
            name = f"DEF CYL_{end}_{side}_BODY Pose {{\n      translation 0 0 0"
            assert name in bodies
            bodies = bodies.replace(name, name[:-3] + offset + " 0")
    # 夹爪沿长边夹持。保留导向杆直径和手指厚度，只缩短横梁及开闭间距。
    arm = section("DEF TRANSFER_ARM Pose", "DEF TOOL_YAW Pose")
    hand = section("DEF TOOL_YAW Pose", "DEF CAMERA_STATION Robot")
    for old, new in (("0.309","0.129"),("0.298","0.118"),("0.3","0.12"),
                     ("0.154","0.064"),("0.185","0.095"),("0.209","0.119")):
        hand = re.sub(r"(?<=[ -])" + re.escape(old) + r"(?= )", new, hand)
    rig = section("DEF CAMERA_STATION Robot", "DEF TOP_CAMERA Camera")
    rig = rig.replace("0.106 0.110", "0.052 0.110")
    return base, ng + xy_platform(fit(mount), nest + fit(bodies), fit(arm+hand), fit(rig))


def xy_platform(mount, nest, arm, rig):
    """镜头与立柱留在固定支架上。原气缸、传感器、定位块随上层滑板移动。"""
    # 立柱外移 12 mm，镜头光心不变。保证滑台最远位置仍有间隙。
    def column(m):
        field,x,y,z=m[1],float(m[2]),m[3],m[4]
        if field=="translation":
            if .07<x<.13:
                x+=.012
            elif .045<x<=.06:
                x+=.006
        elif field=="size" and x in (.11,.1092,.074):
            x+=.012
        return f"{field} {fmt(x)} {y} {z}"
    mount=VECTOR.sub(column,mount)
    # 按安装面高度分开底座和动平台。去掉原四个固定支柱，换成交叉直线导轨。
    starts=list(re.finditer(r"^    (?:DEF (\w+) )?Pose \{\s+translation (\S+) (\S+) (\S+)",nest,re.M))
    end=nest.rindex("\n  ]")
    fixed, moving=[],[]
    for i,m in enumerate(starts):
        chunk=nest[m.start():starts[i+1].start() if i+1<len(starts) else end]
        if i<17:
            fixed.append(VECTOR.sub(column,chunk).replace("size 0.0496 0.0624","size 0.046 0.0624"))
        elif not m[1] and float(m[4])<.025:
            if float(m[4])<.0076:
                fixed.append(chunk)
        else:
            moving.append(chunk)
    assert len(starts)>100 and len([m for m in starts if m[1]])==4
    def block(x,y,z,w,h,t,material):
        return (f'    Pose {{ translation {x} {y} {z} children [ Shape {{ appearance USE {material} '
                f'geometry Box {{ size {w} {h} {t} }} }} ] }}\n')
    # 两层轴向导轨、滑块、滚珠丝杆和橙色零位标识。单位 m。
    slide=[block(0,0,.016,.104,.126,.004,"NEST_RAIL")]
    for side in (-1,1):
        fixed.append(block(0,side*.032,.0094,.134,.007,.0044,"HARDENED"))
        fixed.append(block(side*.064,0,.009,.005,.017,.0036,"SAFETY"))
        slide.append(block(0,side*.032,.0128,.076,.012,.0024,"GUIDE"))
        slide.append(block(side*.038,0,.0196,.007,.123,.0032,"HARDENED"))
        slide.append(block(0,side*.058,.0195,.018,.006,.003,"SAFETY"))
        moving.append(block(side*.038,0,.0232,.013,.072,.004,"GUIDE"))
    fixed.append(block(0,0,.010,.128,.004,.004,"ALLOY"))
    slide.append(block(0,0,.020,.004,.12,.004,"ALLOY"))
    header,joints=rig.split('    DEF CYL_FRONT_LEFT SliderJoint',1)
    return (mount+'DEF SCAN_BASE Pose { translation 0.156 0 0 children [\n'+''.join(fixed)+'  ]\n}\n'
            +'DEF XY_X Pose { translation 0.156 0 0 children [\n'+''.join(slide)+'  ]\n}\n'
            +arm+header+'    DEF XY_DECK Solid {\n      translation 0 0 0\n      children [\n'
            +'    DEF INSPECTION_NEST Pose { translation 0.156 0 0 children [\n'+''.join(moving)
            +'\n    ] }\n    DEF CYL_FRONT_LEFT SliderJoint'+joints
            +'  ]\n      name "XY clamping deck"\n    }\n    ')


def overview():
    # 与原工位相同的斜俯视，右侧是出料口，近端为 NG 暂存区。
    a, b = radians(27), radians(51)
    dist = 1.19 / (2 * tan(.71 / 2))
    pos = (-.023-dist*cos(b)*cos(a), .076-dist*cos(b)*sin(a), .039+dist*sin(b))
    w = cos(a/2)*cos(b/2)
    xyz = (-sin(a/2)*sin(b/2), cos(a/2)*sin(b/2), sin(a/2)*cos(b/2))
    rot = [v/sqrt(1-w*w) for v in xyz] + [2*acos(w)]
    return " ".join(map(fmt, pos)), " ".join(map(fmt, rot))


def build(key, proto, title, port, frame, machine, positions):
    pos, rot = overview()
    assert (MODELS / "protos" / (proto + ".proto")).exists()
    slots = [s for s in positions if s["product"] == key]
    assert len(slots) > 1
    header = f'''#VRML_SIM R2027a utf8
# Generated by simulation/ProductionLine/tools/build_electronics_lines.py
EXTERNPROTO "../../ElectronicsTray/protos/{proto}.proto"

WorldInfo {{
  basicTimeStep 32
  title "{title} | {len(slots)} positions per tray | AOI line"
  info [ "XY scan | one exposure per slot. D: local demo. P: pause. Modbus TCP on 127.0.0.1:{port}." ]
}}
DEF LINE_VIEW Viewpoint {{
  position {pos}
  orientation {rot}
  fieldOfView 0.71
  near 0.012
  far 4
  bloomThreshold -1
}}
Background {{ skyColor [ 0.48 0.54 0.61 ] }}
DirectionalLight {{
  direction -0.47 -0.35 -1
  color 1 0.967 0.907
  ambientIntensity 0.35
  intensity 2.05
  castShadows TRUE
}}
DirectionalLight {{
  direction 0.39 0.67 -0.64
  color 0.80 0.89 1
  intensity 1.24
}}
DirectionalLight {{
  direction 0.97 -0.16 -0.32
  color 0.98 0.99 1
  intensity 0.74
}}
PointLight {{
  location 0.156 0 0.182
  intensity 0.38
  attenuation 0 0 52
  radius 0.28
}}
'''
    # 相机本地向左为世界 +Y。将盘绕 Z 旋转 -90°，所得照片与专用盘预览同向。
    carriers = "".join(f'''DEF CARRIER_{name} Pose {{
  translation 0 {fmt(i*.120)} 0
  children [
    DEF INSERT_{name} {proto} {{
      translation 0 0 0.005
      rotation 0 0 1 -1.5707963267948966
      {VARIATIONS[key].get(name,"")}
    }}
  ]
}}
''' for i, name in enumerate("ABCDEF"))
    # 槽位中心只交给运动控制器做逐槽定位。视觉算法不读取场景真值。
    width,height,fov = OPTICS[key]
    xy = " ".join(f'"{s["x_mm"]}" "{s["y_mm"]}"' for s in slots)
    tail = f'''DEF TOP_CAMERA Camera {{
      name "camera"
      translation 0.156 0 0.204
      rotation 0 1 0 1.5707963267948966
      width {width}
      height {height}
      fieldOfView {fmt(2*atan(fov*.5/159))}
      near 0.01
      far 0.235
      antiAliasing TRUE
      bloomThreshold -1
    }}
  ]
  name "CameraStation"
  supervisor TRUE
  controller "ElectronicsLine"
  controllerArgs [ "{key}" "{port}" "{len(slots)}" {xy} ]
}}
'''
    world = WORLD / f"{key}_line.wbt"
    text = header + frame + carriers + machine + tail
    assert text.count("{") == text.count("}") and text.count("[") == text.count("]")
    assert text.count("DEF CARRIER_") == 6 and text.count("DEF NG_SLOT_") == 6
    assert text.count(" SliderJoint {") == 4 and "pocket_tray/plate" not in text
    world.write_text(text, encoding="utf-8")
    layout = WORLD / ("." + world.stem + ".wbproj")
    if not layout.exists():
        base = (WORLD / ".tray_pockets.wbproj").read_text(encoding="utf-8").splitlines()
        layout.write_text("\n".join(base[:8]) + "\ntextFiles: -1\n"
                          "renderingDevicePerspectives: CameraStation:camera;1;0.14;0;0\n", encoding="utf-8")
    print(world.name, len(slots), "slots x 6 trays | port", port)


if __name__ == "__main__":
    frame, machine = station()
    with (MODELS / "slots.csv").open(encoding="utf-8-sig") as fp:
        positions = list(csv.DictReader(fp))
    for line in LINES:
        build(*line, frame, machine, positions)
