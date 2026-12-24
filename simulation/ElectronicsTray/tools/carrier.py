"""Four independent nests. Z=0 is the top face of the removable plate."""
from geometry import Part, rect, disc, label, regular, line, Polygon, union_all

# DEF name, X, Y, contact datum Z, yaw in degrees. Positions in mm.
SLOTS = [
    ('PICO_BOARD',     .6, 13.05, -.82, 90),
    ('CHARGER_BOARD', -17, -11.7, -.93, 0),
    ('SOIC_16',       4.6, -11.7, -.64, 90),
    ('LQFP_48',      20.7, -11.7, -.64, 0),
]


def opening(n, x, y, compact=False):
    # USB clearance and opposed finger recesses for the two boards.
    if n == 0:
        # A pair of Pico boards needs an unbroken rib between the long sides.
        # Offset the left access scallop from the USB connector.
        access = [disc(x-25.73, y+7.35, 2.22)] if compact else [
            disc(x+5.2, y+10.65, 2.45), disc(x+5.2, y-10.65, 2.45)]
        return union_all([rect(x, y, 51.56, 21.56, .66),
                          rect(x-26.2, y, 3.3, 9.05, .6),
                          disc(x+25.95, y, 2.85), *access])
    if n == 1:
        return union_all([rect(x, y, 22.56, 17.56, .48),
                          rect(x-11.5, y, 3.15, 9.05, .6),
                          disc(x+11.1, y, 2.05), disc(x, y+8.66, 2.15)])
    # SOIC has no pins on its ends. The QFP has no pins at its corners.
    if n == 2:
        return union_all([rect(x, y, 10.5, 6.65, .42), disc(x-5.2, y, 1.1), disc(x+5.2, y, 1.1)])
    return union_all([rect(x, y, 9.65, 9.65, .42),
                      disc(x-4.46, y-4.46, 1.12), disc(x+4.46, y+4.46, 1.12)])


def plate(directory, slots, kinds, compact=False):
    """Mill a common outer envelope. Each slot has its own process datum."""
    part = Part(directory)
    shell, bevel, liner = part['anodized'], part['cut'], part['well']
    base = rect(0, 0, 72, 56, 3.8) - Polygon([(-37, 22), (-30, 29), (-37, 29)])
    shoulders = base.buffer(-.48)
    pockets = [opening(i, x, y, compact) for i, (_, x, y, _, _) in zip(kinds, slots, strict=True)]
    screws = [(-31.15, 23.35), (-32, -24), (32, 24), (32, -24)]
    holes = [disc(x, y, 1.88) for x, y in screws]
    mouths = [p.buffer(.29, quad_segs=6) for p in pockets+holes]
    for i, p in enumerate(mouths):
        assert shoulders.contains(p) and not any(p.intersects(q) for q in mouths[:i]), i
    ports = [disc(x, y, 1.25 if i < 2 else .65)
             for i, (_, x, y, _, _) in zip(kinds, slots)]
    channels = union_all(ports)
    # Outer shell, registration edge, edge break, stepped removable bottom.
    shell.cap(shoulders - union_all(mouths), 0)
    bevel.slope(base, shoulders, -.48, 0)
    shell.wall(base, -3.46, -.48)
    shell.cap(base - channels, -3.46, False)
    part['rubber'].extrude(base.buffer(-.38) - channels, -3.75, -3.46)
    part['skirt'].extrude(base - channels, -5, -3.75, .14)
    for port in ports:
        liner.wall(port, -2.34, -3.46)

    for j, (i, (_, x, y, z, _)) in enumerate(zip(kinds, slots)):
        opening_g, port = pockets[j], ports[j]
        bevel.slope(mouths[j], opening_g, 0, -.29)
        liner.wall(opening_g, -.29, -2.34)
        liner.cap(opening_g - port, -2.34)
        if i < 2:
            # Stepped edge supports. The USB plug, solder pads and fingers
            # clear the ledge. The two boards do not share the same floor Z.
            w, h = [(50.74, 20.7), (21.7, 16.7)][i]
            rim = rect(x, y, w, h, .8) - rect(x, y, w-4.8, h-4.2, .88)
            rim -= rect(x-w/2, y, 6.25, 9.25, .45)
            rim -= disc(x+w/2, y, 2.94 if i == 0 else 2.25)
            if i == 0 and compact:
                rim -= disc(x-25.73, y+7.35, 2.35)
            elif i == 0:
                rim -= disc(x+5.2, y+h/2, 2.54)
                rim -= disc(x+5.2, y-h/2, 2.54)
            else:
                rim -= disc(x, y+h/2, 2.28)
            part['support'].extrude(rim, -2.34, z, .09)
            for dx in (-w*.25, w*.25):
                part['support'].extrude(disc(x+dx, y, 1.36), -2.34, z, .12)
        else:
            # KiCad gull-wing leads touch z=0 in local coordinates. Epoxy
            # undersides are 0.09906 mm higher. Carry only the moulded body.
            w, h = [(8.62, 3.12), (5.8, 5.8)][i-2]
            pedestal = rect(x, y, w, h, .35) - port
            part['support'].extrude(pedestal, -2.34, z+.09906, .10)
            part['amber'].cap(Polygon([(x-5.6, y-4.15), (x-4.45, y-4.15), (x-5.6, y-5.3)]) if i == 2
                              else Polygon([(x-6.54, y+5.65), (x-6.54, y+4.5), (x-5.39, y+5.65)]), .012)

    for i, (x, y) in enumerate(screws):
        bevel.slope(mouths[len(pockets)+i], holes[i], 0, -.29)
        liner.wall(holes[i], -.29, -1.3)
        liner.cap(holes[i], -1.3)
        socket = regular(x, y, .78, 6, .18+i*.53)
        part['hardware'].extrude(disc(x, y, 1.68) - socket, -1.3, -.14, .13)
        part['rubber'].cap(socket, -.81)
    # Optical marks use an asymmetric triangle, with one unique ring at the origin corner.
    for i, (x, y) in enumerate([(-32.3, 7.6), (32.3, 7.6), (32.3, -17.2)]):
        part['ivory'].cap(disc(x, y, 1.38), .011)
        part['ink'].cap(disc(x, y, .80), .026)
        if i == 0:
            part['ivory'].cap(disc(x, y, .34), .041)
    for side in (-1, 1):
        for i in range(5):
            part['rubber'].cap(rect(33.35*side, -2.8+i*.99, 2.65, .51, .22), .012)
    return part


def carrier():
    part = plate('carrier', SLOTS, list(range(4)))
    # Printed slot IDs and part numbers are geometry on the physical plate.
    for i, (x, y, caption, w) in enumerate([(-18.3, 25.8, 'PICO', 5.8),
                                           (-17.2, -23.95, '4056  PCB', 11.3),
                                           (5.03, -23.95, 'SOIC-16', 8.3),
                                           (20.75, -23.95, 'LQFP-48', 10)]):
        part['amber'].cap(label('0'+str(i+1), x-w/2-1.45, y, 1.26, width=2.12), .018)
        part['ivory'].cap(label(caption, x+1.50, y, 1.23, width=w), .018)
    part['ivory'].cap(label('AOI   /   E-04', 20.4, 25.76, 1.12, width=12.85), .018)
    for i in range(3):
        part['amber'].cap(line([(10.6+.8*i, 25.17), (11.16+.8*i, 26.39)], .38), .016)
    # Fine recessed part boundaries on the lower row.
    for x in (-1.85, 12.36):
        part['cut'].cap(rect(x, -10.93, .10, 20.12, .04), .012)
    for x, w in ((-13.72, 22.4), (19.2, 19)):
        part['cut'].cap(rect(x, .08, w, .11, .04), .012)
    return part.write()
