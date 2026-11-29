from pathlib import Path

out = Path('build/experiments/native-bolse/gen/ground.inc.c')
vertices = []
indices = []
compat_vertices = []
for zcell in range(16):
    for xcell in range(16):
        x0, x1 = -4000 + xcell * 500, -4000 + (xcell + 1) * 500
        z0, z1 = -6000 + zcell * 750, -6000 + (zcell + 1) * 750
        def point(x, z):
            u = 20947 * (x + 4000) / 8000
            t = (-19923 + (z + 6000) * 10474 / 6000 if z <= 0
                 else -9449 + z * 10472 / 6000)
            return f'{{{u:.8f}f, {t:.8f}f, 0xffffffffU, 0, 120, 0, 0, {x}.0f, 0.0f, {z}.0f}}'
        first = len(vertices)
        vertices.extend(point(x, z) for x, z in ((x0,z0),(x1,z0),(x0,z1),(x1,z1)))
        for x, z in ((x0,z0),(x1,z0),(x0,z1),(x1,z1)):
            u = round(20947 * (x + 4000) / 8000)
            t = round(-19923 + (z + 6000) * 10474 / 6000 if z <= 0 else -9449 + z * 10472 / 6000)
            compat_vertices.append(f'    {{{{{{{x}, 0, {z}}}, 0, {{{u}, {t}}}, {{0, 120, 0, 255}}}}}}')
        indices.extend(first+i for i in (0,2,3,0,3,1))
out.write_text('static const PspGfxGuLitVertex sCorneriaGroundVertices[] __attribute__((aligned(16))) = {\n' +
               ',\n'.join(vertices) + '\n};\nstatic const u16 sCorneriaGroundIndices[] __attribute__((aligned(16))) = {\n' +
               ','.join(map(str,indices)) + '\n};\nstatic const Vtx sCorneriaGroundFallback[] = {\n' +
               ',\n'.join(compat_vertices) + '\n};\n')
