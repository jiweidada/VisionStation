"""Populate the nests. The blue 4056 board is a dimensioned visual approximation."""
import shutil
from geometry import (ROOT, MESHES, Part, Mesh, rect, disc, label, line, Polygon,
                      union_all, rotate, translate)


def source_assets():
    # Copy only original geometry. The inspection project runs on its own.
    if (MESHES / 'KiCad/SOIC-16/body.obj').exists() and (MESHES / 'Pico/components.csv').exists():
        return
    research = ROOT.parents[1] / 'docs' / '项目规划与调研'
    chips = next(research.glob('12-*/Webots-OBJ'))
    pico = next(research.glob('13-*/Pico/Webots-OBJ'))
    for chip in ('SOIC-16', 'LQFP-48'):
        shutil.copytree(chips / chip, MESHES / 'KiCad' / chip, dirs_exist_ok=True,
                        ignore=shutil.ignore_patterns('leads.obj'))
    shutil.copy2(chips.parent / 'KiCad/LICENSE.md', MESHES / 'KiCad/LICENSE.md')
    shutil.copytree(pico, MESHES / 'Pico', dirs_exist_ok=True)


def chip(count):
    name = {16:'SOIC-16', 48:'LQFP-48'}[count]
    prefix = 'KiCad/' + name
    ic = Part(name)
    ic.add('epoxy', f'{prefix}/body.obj')
    ic.add('dot', f'{prefix}/pin1_mark.obj')
    for i in range(1, count+1):
        ic.add('tin', f'{prefix}/single-leads/pin_{i:02}.obj')
    if count == 16:
        ic['laser'].cap(label('SOIC16', .48, -.25, .87, -90, 4.98), 1.761)
        ic['laser'].cap(label('AL   2612', -.66, -.25, .57, -90, 4.37), 1.761)
    else:
        ic['laser'].cap(label('LQFP48', 0, .81, .84, width=4.71), 1.512)
        ic['laser'].cap(label('AL   2612', 0, -.43, .55, width=3.91), 1.512)
        ic['laser'].cap(label('P 0.50', 0, -1.44, .46, width=2.55), 1.512)
    return ic.write()


def passive(p, x, y, z, length, width, height, material, vertical=False, text='', pads=None):
    def at(cx, w, h, r=.04):
        g = rect(cx, 0, w, h, r)
        return translate(rotate(g, 90, origin=(0, 0)) if vertical else g, x, y)
    end = length*.19
    p[material].extrude(at(0, length-1.6*end, width*.95), z+.045, z+height, .035)
    for sign in (-1, 1):
        p['tin'].extrude(at(sign*(length-end)*.5, end, width), z+.03, z+height+.03, .035)
        (p if pads is None else pads)['pad'].extrude(at(sign*length*.44, end*1.75, width+.13), z+.006, z+.09, .027)
    if text:
        p['ivory'].cap(label(text, x, y, width*.49, 90 if vertical else 0, length*.55), z+height+.015)


def silk_outline(p, x, y, z, w, h, width=.14):
    p['ivory'].cap(rect(x, y, w, h, .10) - rect(x, y, w-2*width, h-2*width, .05), z)


def usb_socket(p):
    # Micro USB opening faces -X. The shell has an actual cavity and a five-pin tongue.
    outside = [(-3.95, 1.31), (3.95, 1.31), (3.95, 3.08), (3.22, 3.97),
               (-3.22, 3.97), (-3.95, 3.08)]
    inner = [(-3.68, 1.55), (3.68, 1.55), (3.68, 3.00), (3.05, 3.76),
             (-3.05, 3.76), (-3.68, 3.00)]
    shell = p['hardware']
    for i in range(6):
        j = (i+1) % 6
        def quad(a, b, c, d):
            shell.triangle(a, b, c)
            shell.triangle(a, c, d)
        for ring, a, b in [(outside, -12.22, -6.68), (inner, -6.68, -12.22)]:
            quad((a,*ring[i]), (a,*ring[j]), (b,*ring[j]), (b,*ring[i]))
        quad((-12.22,*outside[j]), (-12.22,*outside[i]), (-12.22,*inner[i]), (-12.22,*inner[j]))
    p['rubber'].extrude(rect(-7.03, 0, .75, 7.1), 1.43, 3.72)
    p['ink'].extrude(rect(-9.28, 0, 4.1, 5.64, .09), 2.09, 2.58)
    for i in range(5):
        y = (i-2)*.68
        p['gold'].extrude(rect(-9.12, y, 4, .29), 2.58, 2.69)
        p['tin'].extrude(rect(-6.3, y, .99, .32), 1.29, 1.54, .05)
    for side in (-1, 1):
        g = rect(-10.1, 2.22*side, 1.46, .57, .10) | rect(-10.52, 2.22*side, .57, .97, .07)
        p['ink'].cap(g, 3.982)
        p['hardware'].extrude(rect(-10.03, 2.22*side, .91, .4, .04), 3.983, 4.086, .045)
        p['pad'].extrude(rect(-9.15, side*4.14, 2.11, 1.21, .14), 1.27, 1.44, .05)


def charger(separate=False):
    p = Part('inspection/charger/base' if separate else 'charger')
    capacitor = Part('inspection/charger/capacitor') if separate else p
    ic = Part('inspection/charger/ic') if separate else p
    # Reference: VisA pcb4 normal 0593.JPG. This is a 22 x 17 mm mock-up.
    pcb = rect(0, 0, 22, 17, .25)
    holes = [(sx*8.97, sy*6.43) for sx in (-1, 1) for sy in (-1, 1)]
    drills = [disc(x, y, .84) for x, y in holes]
    drills += [disc(-6.19, y, .41) for y in (-2.37, 2.37)]
    pcb -= union_all(drills)
    p['fr4'].extrude(pcb, 0, 1.21)
    p['blue'].extrude(pcb.buffer(-.08), 1.21, 1.26)
    for (x, y), hole in zip(holes, drills):
        p['pad'].extrude(rect(x, y, 2.61, 2.61, .09) - hole, 1.245, 1.315, .023)
        p['gold'].wall(hole.buffer(-.029), 1.315, .01)
        p['hardware'].cap(hole.buffer(.12)-hole.buffer(-.03), 1.324)
    for sign in (-1, 1):
        p['pad'].extrude(rect(-3.62, sign*4.22, 1.68, 1.68, .07), 1.26, 1.39, .045)
    tracks = [
        ([(-9, 6.42), (-1.9, 6.42), (-1.9, 1.55), (2.3, 1.55)], .86),
        ([(-7.6, 1.42), (-3.13, 1.42), (-3.13, -1.39), (.22,-1.39)], 1.96),
        ([(8.98, 6.32), (7.61, 6.32), (7.61, .9), (4.98, .9)], 1.02),
        ([(9.05,-6.37), (9.05,-3.31), (5.2,-3.31)], 1.29),
        ([(3.55,-5.7), (3.55,-7), (0,-7)], .54),
        ([(6.03, 6.71), (6.03, 1.58), (5.36, .86)], .45),
        ([(3.51, 6.71), (3.51, 1.58), (3.89, .86)], .45),
        ([(-8.9, -6.42),(-8.9,-3.45),(-3.42,-3.45),(-3.42,-4.5)], .55)]
    p['blue_trace'].cap(union_all([line(v, w) for v,w in tracks]) & pcb.buffer(-.12), 1.271)
    for tx, ty, text in [(-5.99, 6.81, 'IN+'), (-5.99,-6.63,'IN-'),
                         (8.83, 4.41, 'BAT+'), (8.84,-4.61,'BAT-')]:
        p['ivory'].cap(label(text, tx, ty, .94, width=3.12 if tx>0 else 2.52), 1.285)
    for x,y in [(-5.12,-5),(-6.49,-5),(.13,.52),(6.7,-7.3),(6.64,-6.78),(-.14,1.08)]:
        p['blue_trace'].cap(disc(x,y,.21), 1.286)
        p['rubber'].cap(disc(x,y,.112), 1.294)
    silk_outline(p,-5.85,0,1.283,6.31,5.97,.17)
    usb_socket(p)
    for y in (-1.57, 1.57):
        p['tin'].extrude(rect(-2.7,y,1.65,.51,.04),1.26,1.47,.074)
    for x, y, length, width, thick, mat, is_vert, marking in [
        (0, 4.96, 4.39, 1.6, .61, 'epoxy', True,'R400'),
        (.01,-2.05,4.61,1.66,1.21,'ceramic',True,''),
        (8.71,-.93,4.11,1.61,1.18,'ceramic',True,''),
        (-.36,-6.98,2.12,.95,.51,'epoxy',False,'221'),
        (3.39,3.06,2.27,.92,.49,'epoxy',True,'102'),
        (5.92,3.06,2.27,.92,.49,'epoxy',True,'201'),
        (3.39,6.51,2.49,.98,.73,'porcelain',True,''),
        (5.92,6.51,2.49,.98,.73,'porcelain',True,'')]:
        w, h = (width,length) if is_vert else (length,width)
        silk_outline(p,x,y,1.287,w+.91,h+1.02,.20)
        # 缺件时保留 PCB 上的焊盘和丝印，仅移除元件及其端头。
        passive(capacitor if x==.01 and y==-2.05 else p,
                x,y,1.27,length,width,thick,mat,is_vert,marking,pads=p)
    for x, color in [(3.39, 'red'), (5.92, 'lime')]:
        p[color].extrude(rect(x,6.51,.78,1.28,.19), 2,2.29,.095)
    # Eight individual gull-wing leads on the small charging IC.
    cx, cy = 4.33, -2.66
    ic['epoxy'].extrude(rect(cx, cy, 4.88, 3.87, .19), 1.40, 2.97, .21)
    ic['laser'].cap(label('TC4056A', cx,cy+.55,.60,width=3.52), 2.981)
    ic['laser'].cap(label('CKCM11', cx,cy-.31,.50,width=3.12), 2.981)
    ic['dot'].cap(disc(cx-1.61,cy-1.07,.20), 2.983)
    for sign in (-1,1):
        for i in range(4):
            x = cx+(i-1.5)*1.27
            p['pad'].extrude(rect(x,cy+sign*2.88,.74,1.33,.075),1.26,1.37,.037)
            cross = [(1.83,2.06),(2.17,2.06),(2.48,1.36),(3.12,1.36),
                     (3.12,1.52),(2.6,1.52),(2.27,2.24),(1.83,2.24)]
            lead = Mesh()
            lead.extrude(Polygon(cross), -.22, .22)
            pts = [(x+sign*dx,cy+sign*dy,z) for dy,z,dx in lead.points]
            for f in lead.faces:
                ic['tin'].triangle(*(pts[k-1] for k in f))
    return p.write() + (capacitor.write() + ic.write() if separate else [])


def pico(separate=False):
    p = Part('inspection/pico/base' if separate else 'pico_finish')
    button = Part('inspection/pico/button') if separate else p
    for name, mat in [('pcb','pcb_green'), ('micro_usb','hardware'), ('microcontroller','epoxy'),
                      ('boot_switch','porcelain'), ('led','porcelain'), ('onsemi','epoxy'),
                      ('bourns','inductor'), ('murata_1','ceramic'), ('murata_2','ceramic'),
                      ('richtek','epoxy'), ('diodes','ink'), ('ael','hardware'), ('winbond','epoxy')]:
        p.add(mat, 'Pico/'+name+'.obj')
    # STEP provides the hole centres. Keep the drills open in all surface layers.
    outline = rect(0,0,21,51,.5)
    for sign in (-1,1):
        for i in range(20):
            x,y = 8.89*sign, 24.13-i*2.54
            drill, castellation = disc(x,y,.50,8),disc(10.49*sign,y,.50,8)
            pad = disc(x,y,.826,8) | rect(9.695*sign,y,1.61,1.651)
            if i in (2,7,12,17):
                pad |= rect(x,y,1.65,1.65,.085)
            p['gold'].cap((pad & outline) - (drill | castellation), 1.026)
            p['gold'].wall(disc(x,y,.489,8),1.027,0)
            n = 1+i if sign==-1 else 40-i
            p['ivory'].cap(label(str(n),7.58*sign,y,.45,-90),1.029)
        for sign2 in (-1,1):
            x,y = sign*5.7,sign2*23.5
            p['gold'].cap(disc(x,y,1.49) - disc(x,y,1.05),1.027)
            p['ivory'].cap(disc(x,y,1.76)-disc(x,y,1.616),1.031)
    for x in [-2.54,0,2.54]:
        pad = disc(x,-23.9,.81) | rect(x,-24.7,1.62,1.6)
        p['gold'].cap(pad - disc(x,-23.9,.5) - disc(x,-25.5,.5),1.028)
        p['gold'].wall(disc(x,-23.9,.489),1.028,0)
    # Subtle solder-mask routing to the controller, avoiding the drilled region.
    traces = []
    for s in (-1,1):
        for i in range(15):
            y = 19.05-i*2.54
            y2 = 2.42-i*.415
            x1 = 6.6-abs(i-7)*.335
            traces.append(line([(8.13*s,y),(7.1*s,y), (x1*s,y2+(2 if i<7 else -2)),(3.4*s,y2)],.115))
    p['green_trace'].cap(union_all(traces),1.011)
    for s in (-1,1):
        for i in range(14):
            along = (i-6.5)*.45
            p['tin'].cap(rect(s*3.57,along-.5,.3,.21,.038),1.062)
            p['tin'].cap(rect(along,s*3.57-.5,.21,.3,.035),1.062)
    p['laser'].cap(label('RP2040',0,-.44,.9,-90,4.84),1.914)
    p['laser'].cap(label('ARM   M0+',-1.35,-.44,.48,-90,3.78),1.914)
    p['laser'].cap(label('RPI',1.42,-.44,.71,-90,1.97),1.914)
    p['dot'].cap(disc(-2.79,2.26,.28),1.919)
    button['epoxy'].extrude(rect(-3.5,13.5,1.26,2.34,.60),3.49,3.60,.045)
    p['lime'].extrude(rect(-5.7,20.7,.87,.66,.12),1.60,1.76,.045)
    for y in (12.1,17.1):
        for sign in (-1,1):
            p['tin'].extrude(rect(2.9+sign*.86,y,.39,1.27,.05),1.04,2.29,.042)
    p['laser'].cap(label('2R2',6,14.6,.66,-90,1.80),2.218)
    p['laser'].cap(label('25Q',-3.8,6.4,.58,-90,1.94),1.615)
    p['laser'].cap(label('12.0',-2.3,-9.05,.61,-90,1.83),1.614)
    for i in range(4):
        for s in (-1,1):
            p['tin'].extrude(rect(-3.8+s*1.17,5.35+.695*i,.49,.29,.04),1.03,1.32,.04)
    for x,y,content,h,w in [(-5.95,13.48,'BOOTSEL',.69,5.8),(-5.7,18.5,'LED',.60,1.95),
                             (5.77,-15.04,'Raspberry Pi Pico',1.06,12.65),
                             (0,-21.93,'DEBUG',.76,4.64),(-5.74,-17.36,'PICO',1.03,4.1)]:
        p['ivory'].cap(label(content,x,y,h,0 if content=='DEBUG' else -90,w),1.032)
    silk_outline(p,-3.5,13.5,1.031,3.97,4.96,.12)
    silk_outline(p,0,-.50,1.038,7.97,7.97,.112)
    for x,y in ((-5.45,1.28),(-5.45,-.44),(-5.45,-2.16), (5.46,1.23),
                (5.46,-1.36),(-4.94,-5.21),(-2.59,-5.21),(2.62,-5.21),
                (1.64,5.35),(1.64,7.12),(1.64,8.9),(-3.67,9.36),
                (-1.59,18.44),(-1.59,17.1),(3.27,19.64),(-5.58,-9.05)):
        passive(p,x,y,1.035,1.39,.72,.53,'ceramic' if x>0 or y<0 else 'epoxy')
    for x, y in ((.37,-9.03),(1.86,-9.03),(3.35,-9.03),(-4.38,-12.17),(-2.71,-12.17)):
        passive(p,x,y,1.035,1.52,.77,.58,'epoxy' if x<0 else 'ceramic',True)
    for x in (-2.65,0,2.65):
        for y in (-15.5, -18.53):
            p['gold'].cap(disc(x,y,.63),1.029)
            p['ivory'].cap(disc(x,y,.87)-disc(x,y,.79),1.030)
    for i, (x,y) in enumerate([(-5.85,4.49),(6.45,-3.90),(5.85,-6.38),
                                (-5.76,-7.15),(1.7,10.43),(-.31,10.43),
                                (-6.21,-13.4),(-5.37,-13.4),(-4.56,-13.4)]):
        p['green_trace'].cap(disc(x,y,.255),1.027)
        p['ink'].cap(disc(x,y,.099),1.039)
    return p.write() + (button.write() if separate else [])
