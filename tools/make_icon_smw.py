# Generates src/app/smw.ico for the standalone Super Mario World build:
# an original design matching app.ico (rounded tile) - a green-spotted egg
# on a sky-blue tile above a green hill.
# Usage: python make_icon_smw.py OUT.ico [PREVIEW.png]
import math, struct, zlib, sys

def png(w, h, px):
    raw = b''.join(b'\x00' + bytes(px[y*w*4:(y+1)*w*4]) for y in range(h))
    def chunk(t, d):
        c = struct.pack('>I', len(d)) + t + d
        return c + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))

EX, EY, EB = 0.5, 0.50, 0.33  # egg centre and half height

def egg_dist(x, y):
    # <1 inside. Narrower towards the top.
    dy = (y - EY) / EB
    a = 0.235 * (1.0 + 0.16 * dy)
    return math.hypot((x - EX) / a, dy)

SPOTS = [(0.40, 0.36, 0.085), (0.60, 0.50, 0.10), (0.41, 0.64, 0.09), (0.63, 0.27, 0.055)]

def colour(fx, fy, n):
    # outline width grows at small sizes so the egg stays readable
    ow = max(0.022, 1.3 / n)
    # sky tile
    g = fy
    col = (int(70 + 70 * g), int(130 + 70 * g), int(240 - 10 * g))
    # hill
    hill = 0.80 + 0.05 * math.cos((fx - 0.5) * 3.2) - 0.07
    if fy > hill + 0.03 * math.sin(fx * 9):
        col = (40, 168, 56) if fy < 0.88 else (30, 136, 46)
    d = egg_dist(fx, fy)
    edge = ow / EB / 0.9
    if d <= 1.0:
        if d > 1.0 - edge:
            return (26, 34, 40)
        # white shell with soft shading (light from upper left)
        sh = 1.0 - 0.22 * max(0.0, (fx - EX) * 2.2 + (fy - EY) * 1.4)
        col = (int(250 * sh), int(250 * sh), int(244 * sh))
        if n >= 32 and math.hypot(fx - 0.47, fy - 0.235) < 0.035:
            return (255, 255, 255)
        for sx, sy, r in SPOTS:
            ds = math.hypot(fx - sx, fy - sy)
            if ds < r:
                if ds > r - max(0.012, 0.8 / n):
                    return (20, 96, 32)
                return (int(58 * sh + 10), int(184 * sh), int(68 * sh))
    return col

def render(n):
    ss = 4
    px = []
    for y in range(n):
        for x in range(n):
            acc = [0, 0, 0, 0]
            for sy in range(ss):
                for sx in range(ss):
                    fx = (x + (sx + 0.5) / ss) / n
                    fy = (y + (sy + 0.5) / ss) / n
                    m = 0.06; rad = 0.2
                    qx = max(abs(fx - 0.5) - (0.5 - m - rad), 0)
                    qy = max(abs(fy - 0.5) - (0.5 - m - rad), 0)
                    dq = math.hypot(qx, qy)
                    if dq > rad:
                        continue
                    col = colour(fx, fy, n)
                    if dq > rad - max(0.012, 0.9 / n):  # dark tile rim
                        col = (24, 52, 110)
                    acc[0] += col[0]; acc[1] += col[1]; acc[2] += col[2]; acc[3] += 255
            k = ss * ss
            a = acc[3] // k
            if a:
                cnt = acc[3] // 255
                px += [acc[0] // cnt, acc[1] // cnt, acc[2] // cnt, a]
            else:
                px += [0, 0, 0, 0]
    return png(n, n, px)

sizes = [16, 24, 32, 48, 64, 128, 256]
imgs = [render(s) for s in sizes]
out = struct.pack('<HHH', 0, 1, len(sizes))
off = 6 + 16 * len(sizes)
for s, d in zip(sizes, imgs):
    out += struct.pack('<BBBBHHII', s % 256, s % 256, 0, 0, 1, 32, len(d), off)
    off += len(d)
out += b''.join(imgs)
open(sys.argv[1], 'wb').write(out)
if len(sys.argv) > 2:
    open(sys.argv[2], 'wb').write(imgs[-1])
