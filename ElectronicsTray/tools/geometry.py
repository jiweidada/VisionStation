"""Mesh helpers for the Webots tray. Work in mm, write Wavefront OBJ in m."""
from collections import defaultdict
from functools import lru_cache
from math import cos, sin, pi
from pathlib import Path
import numpy as np

from matplotlib.font_manager import FontProperties
from matplotlib.textpath import TextPath
from shapely import (Polygon, Point, LineString, box, constrained_delaunay_triangles,
                     orient_polygons, union_all)
from shapely.affinity import rotate, translate, scale

ROOT = Path(__file__).resolve().parents[1]
MESHES = ROOT / 'meshes'


def disc(x, y, r, n=16):
    return Point(x, y).buffer(r, quad_segs=n)


def rect(x, y, w, h, radius=0):
    r = min(w / 2 - .00001, h / 2 - .00001, radius)
    p = box(x - w/2 + r, y - h/2 + r, x + w/2 - r, y + h/2 - r)
    return p.buffer(r, quad_segs=6) if r else p


def line(points, width):
    return LineString(points).buffer(width / 2, quad_segs=4)


def regular(x, y, r, n, angle=0):
    return Polygon([(x + r*cos(angle + 2*pi*i/n), y + r*sin(angle + 2*pi*i/n)) for i in range(n)])


def parts(shape):
    if shape.is_empty:
        return
    if shape.geom_type == 'Polygon':
        yield shape
    elif hasattr(shape, 'geoms'):
        for geom in shape.geoms:
            yield from parts(geom)


@lru_cache(None)
def lettering(content):
    # Build real vector contours, including counters in numerals and letters.
    face = FontProperties(family='DejaVu Sans', weight='bold')
    path = TextPath((0, 0), content, size=10, prop=face)
    outline = Polygon()
    for pts in path.to_polygons():
        outline = outline.symmetric_difference(Polygon(pts).buffer(0))
    x0, y0, x1, y1 = outline.bounds
    return translate(outline, -(x0+x1)/2, -(y0+y1)/2)


def label(content, x, y, height, angle=0, width=None):
    g = lettering(content)
    x0, y0, x1, y1 = g.bounds
    sy = height / (y1-y0)
    sx = width / (x1-x0) if width is not None else sy
    g = scale(g, sx, sy, origin=(0, 0))
    if angle:
        g = rotate(g, angle, origin=(0, 0))
    return translate(g, x, y)


class Mesh:
    def __init__(self):
        self.points = {}
        self.faces = []

    def triangle(self, a, b, c):
        p, q, r = (tuple(round(v, 6) for v in xyz) for xyz in (a, b, c))
        if len({p, q, r}) < 3:
            return
        inds = [self.points.setdefault(xyz, len(self.points)+1) for xyz in (p, q, r)]
        self.faces.append(tuple(inds))

    def cap(self, g, z, up=True):
        if g.is_empty:
            return
        tris = orient_polygons(constrained_delaunay_triangles(g), exterior_cw=not up)
        for face in tris.geoms:
            p, q, r = face.exterior.coords[:3]
            self.triangle((*p, z), (*q, z), (*r, z))

    def wall(self, g, z0, z1):
        for pg in parts(orient_polygons(g)):
            for ring in [pg.exterior, *pg.interiors]:
                pts = ring.coords[:]
                for a, b in zip(pts, pts[1:]):
                    self.triangle((*a, z0), (*b, z0), (*b, z1))
                    self.triangle((*a, z0), (*b, z1), (*a, z1))

    def slope(self, outer, inner, z_outer, z_inner):
        # A triangulated 45 degree lead-in, also works with a contoured opening.
        inner_points = {(x, y) for g in parts(inner)
                        for ring in [g.exterior, *g.interiors] for x, y in ring.coords}
        tris = orient_polygons(constrained_delaunay_triangles(outer - inner))
        for face in tris.geoms:
            self.triangle(*[(x, y, z_inner if (x, y) in inner_points else z_outer)
                            for x, y in face.exterior.coords[:3]])

    def extrude(self, g, z0, z1, bevel=0):
        assert z1 > z0
        self.cap(g, z0, False)
        self.wall(g, z0, z1 - bevel)
        if bevel:
            top = g.buffer(-bevel, quad_segs=4)
            assert not top.is_empty
            self.slope(g, top, z1-bevel, z1)
            g = top
        self.cap(g, z1)

    def write(self, file):
        file.parent.mkdir(exist_ok=True, parents=True)
        # Preserve crisp milled edges instead of smoothing the entire flat
        # face into every hole. Cylindrical faces still share normals.
        points = np.array(list(self.points))
        faces = np.array(self.faces)
        a, b, c = points[faces[:,0]-1], points[faces[:,1]-1], points[faces[:,2]-1]
        n = np.cross(b-a, c-a)
        length = np.linalg.norm(n, axis=1)
        valid = length > 1e-12
        faces, n = faces[valid], n[valid] / length[valid, None]
        around = defaultdict(set)
        for face, normal in zip(faces, n.round(6).tolist()):
            for v in face:
                around[v].add(tuple(normal))
        normals, indices = {}, []
        for face, normal in zip(faces, n.round(6).tolist()):
            ids = []
            for v in face:
                candidates = around[v]
                if len(candidates) == 1:
                    avg = tuple(normal)
                else:
                    close = [q for q in candidates if sum(x*y for x,y in zip(normal,q)) > .8829]
                    avg = tuple(sum(components) for components in zip(*close))
                    size = sum(x*x for x in avg)**.5
                    avg = tuple(round(x/size,6) for x in avg)
                ids.append(normals.setdefault(avg,len(normals)+1))
            indices.append(ids)
        with file.open('w', encoding='ascii', newline='\n') as f:
            f.write('# ElectronicsTray / Z up / metres\n')
            for x, y, z in self.points:
                f.write(f'v {x*.001:.9f} {y*.001:.9f} {z*.001:.9f}\n')
            for x, y, z in normals:
                f.write(f'vn {x:.6f} {y:.6f} {z:.6f}\n')
            for (a,b,c),(i,j,k) in zip(faces,indices):
                f.write(f'f {a}//{i} {b}//{j} {c}//{k}\n')


class Part(defaultdict):
    def __init__(self, directory):
        super().__init__(Mesh)
        self.directory = directory
        self.shapes = []

    def add(self, mat, filename):
        self.shapes.append((mat, filename))

    def write(self):
        for mat, mesh in self.items():
            if mesh.faces:
                filename = f'{self.directory}/{mat}.obj'
                mesh.write(MESHES / filename)
                self.add(mat, filename)
        return self.shapes
