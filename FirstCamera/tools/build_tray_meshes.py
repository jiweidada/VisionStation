"""Rebuild only the static OBJ assets. Coordinates in this script are millimetres.
The exported meshes use metres. Requires Python, numpy and scipy only for regeneration.
"""
from pathlib import Path
import numpy as np
from scipy.spatial import Delaunay

OUT = Path(__file__).resolve().parents[1] / 'meshes' / 'pocket_tray'
OUT.mkdir(parents=True, exist_ok=True)
Y = (120, 40, -40, -120)


def circle(radius, z, y=0, n=96):
    return [(radius*np.cos(t), y + radius*np.sin(t), z)
            for t in np.linspace(0, 2*np.pi, n, endpoint=False)]


def outline(inset, z):
    points = []
    for i, (x,y) in enumerate([(60,170),(-60,170),(-60,-170),(60,-170)]):
        for a in np.linspace(i*np.pi/2, (i+1)*np.pi/2, 13):
            points.append((x+(10-inset)*np.cos(a),y+(10-inset)*np.sin(a),z))
    return points


class Mesh:
    def __init__(self):
        self.vertices = {}
        self.faces = []

    def triangle(self, *points):
        ids = [self.vertices.setdefault(tuple(round(float(t),6) for t in p),len(self.vertices)+1)
               for p in points]
        if len(set(ids)) == 3:
            self.faces.append(ids)

    def strip(self, a, b):
        assert len(a) == len(b)
        for i in range(len(a)):
            self.triangle(a[i-1],a[i],b[i])
            self.triangle(a[i-1],b[i],b[i-1])

    def cap(self, points, up=True, holes=False):
        pts = np.array(points)
        for face in Delaunay(pts[:,:2]).simplices:
            x,y = pts[face,:2].mean(axis=0)
            if holes and any(x*x+(y-c)**2 < 28**2 for c in Y):
                continue
            self.triangle(*pts[face if up else face[::-1]])

    def export(self, name):
        with (OUT / (name+'.obj')).open('w',encoding='ascii') as f:
            f.write('# Webots / metres\n')
            for p in self.vertices:
                f.write('v %.9f %.9f %.9f\n' % tuple(t/1000 for t in p))
            # 顶面和内壁共用顶点，但法线分开。否则渲染时平面会被错误地抹成曲面。
            vertices = np.array(list(self.vertices))
            triangles = vertices[np.array(self.faces)-1]
            normals = np.cross(triangles[:,1]-triangles[:,0], triangles[:,2]-triangles[:,0])
            normals /= np.linalg.norm(normals,axis=1)[:,None]
            normal_ids = {}
            for face, normal in zip(self.faces, normals):
                key = tuple(np.round(normal, 7))
                if key not in normal_ids:
                    normal_ids[key] = len(normal_ids)+1
                    f.write('vn %.7f %.7f %.7f\n' % key)
                f.write('f '+' '.join(f'{v}//{normal_ids[key]}' for v in face)+'\n')


def turn(name, profile):
    # Closed axial section: outer wall, top, inner bore, bottom.
    m = Mesh()
    for i in range(len(profile)):
        m.strip(circle(*profile[i-1]),circle(*profile[i]))
    m.export(name)


if __name__ == '__main__':
    plate = Mesh()
    rings = [outline(1,0),outline(0,1),outline(0,24.5),outline(1.5,26)]
    plate.cap(rings[0],False)
    for a,b in zip(rings,rings[1:]):
        plate.strip(a,b)
    surface = rings[-1].copy()
    for y in Y:
        # 0.25 mm 深色防磨垫另装在孔底，装好后支撑面为 z=10 mm。
        opening,wall,base = circle(28,26,y),circle(26,24,y),circle(26,9.75,y)
        surface.extend(opening)
        plate.strip(opening,wall)
        plate.strip(wall,base)
        plate.cap(base)
    plate.cap(surface,holes=True)
    plate.export('plate')
    # 旋转剖面由外向内排列，轴肩底面接触载盘，顶部离台面 40 mm。
    turn('bushing',[(24,-15),(25,-14),(25,1),(27,1),(27,13.8),(25.8,15),
                    (10,15),(8.5,13.5),(8.5,-14),(9.5,-15)])
    turn('light_housing',[(62,-6),(64,-4),(64,6),(45,6),(45,-6)])
    turn('diffuser',[(60,-1),(60,1),(48,1),(48,-1)])
