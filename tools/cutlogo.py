# Cut the title banner out of a title-screen capture as a transparent logo.
# Usage: python -P tools/cutlogo.py shots/ttl57.png dist/catalog-art/logo.png
# Pure standard library: a small PNG reader and writer, colour keying (banner yellow and letter
# red), hole filling (letter outlines), then the largest connected piece only.
import struct
import sys
import zlib


def read_png(path):
    data = open(path, 'rb').read()
    assert data[:8] == b'\x89PNG\r\n\x1a\n'
    pos = 8
    idat = b''
    while pos < len(data):
        length, kind = struct.unpack('>I4s', data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b'IHDR':
            width, height, depth, colour, _, _, interlace = struct.unpack('>IIBBBBB', body)
            assert depth == 8 and colour in (2, 6) and interlace == 0
            bpp = 3 if colour == 2 else 4
        elif kind == b'IDAT':
            idat += body
    raw = zlib.decompress(idat)
    stride = width * bpp
    rows = []
    prev = bytearray(stride)
    at = 0
    for _ in range(height):
        f = raw[at]
        line = bytearray(raw[at + 1:at + 1 + stride])
        at += 1 + stride
        if f == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif f == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif f == 3:
            for i in range(stride):
                left = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 255
        elif f == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line)
        prev = line
    return width, height, bpp, rows


def write_png(path, width, height, rgba_rows):
    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body))
    raw = b''.join(b'\x00' + bytes(row) for row in rgba_rows)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0))
                           + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


def main():
    source, out = sys.argv[1], sys.argv[2]
    x0, y0, x1, y1 = (int(v) for v in sys.argv[3:7]) if len(sys.argv) >= 7 else (280, 40, 1640, 560)
    width, height, bpp, rows = read_png(source)
    w, h = x1 - x0, y1 - y0

    def pixel(x, y):
        row = rows[y0 + y]
        i = (x0 + x) * bpp
        return row[i], row[i + 1], row[i + 2]

    # 1. Colour key: banner yellow (bright to olive) and letter red.
    mask = [bytearray(w) for _ in range(h)]
    for y in range(h):
        for x in range(w):
            r, g, b = pixel(x, y)
            yellow = r > 105 and g > 90 and b < 110 and r - b > 70 and g - b > 55
            red = r > 100 and g < 90 and b < 90 and r - g > 55
            if yellow or red:
                mask[y][x] = 1

    # 2. Largest connected piece of the key (the banner).
    label = [[0] * w for _ in range(h)]
    best, best_size, count = 0, 0, 0
    for sy in range(h):
        for sx in range(w):
            if mask[sy][sx] and not label[sy][sx]:
                count += 1
                size = 0
                stack = [(sx, sy)]
                label[sy][sx] = count
                while stack:
                    x, y = stack.pop()
                    size += 1
                    for nx, ny in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                        if 0 <= nx < w and 0 <= ny < h and mask[ny][nx] and not label[ny][nx]:
                            label[ny][nx] = count
                            stack.append((nx, ny))
                if size > best_size:
                    best, best_size = count, size
    keep = [bytearray(1 if label[y][x] == best else 0 for x in range(w)) for y in range(h)]

    # 3. Fill holes: everything the outside cannot reach belongs to the banner (letter outlines).
    outside = [bytearray(w) for _ in range(h)]
    stack = [(x, y) for x in range(w) for y in (0, h - 1)] + [(x, y) for y in range(h) for x in (0, w - 1)]
    for x, y in stack:
        outside[y][x] = 0 if keep[y][x] else 1
    stack = [(x, y) for x, y in stack if outside[y][x]]
    while stack:
        x, y = stack.pop()
        for nx, ny in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
            if 0 <= nx < w and 0 <= ny < h and not keep[ny][nx] and not outside[ny][nx]:
                outside[ny][nx] = 1
                stack.append((nx, ny))
    solid = [bytearray(0 if outside[y][x] else 1 for x in range(w)) for y in range(h)]

    # 4. Trim to the banner, soften the edge by one pixel, write.
    xs = [x for y in range(h) for x in range(w) if solid[y][x]]
    ys = [y for y in range(h) for x in range(w) if solid[y][x]]
    left, right, top, bottom = min(xs) - 4, max(xs) + 5, min(ys) - 4, max(ys) + 5
    left, top, right, bottom = max(left, 0), max(top, 0), min(right, w), min(bottom, h)
    out_rows = []
    for y in range(top, bottom):
        row = bytearray()
        for x in range(left, right):
            total = 0
            for dy in (-1, 0, 1):
                for dx in (-1, 0, 1):
                    xx, yy = x + dx, y + dy
                    if 0 <= xx < w and 0 <= yy < h and solid[yy][xx]:
                        total += 1
            r, g, b = pixel(x, y)
            alpha = 255 if total == 9 else (total * 255 // 9 if solid[y][x] else 0)
            row += bytes((r, g, b, alpha))
        out_rows.append(row)
    write_png(out, right - left, bottom - top, out_rows)
    print('%s: %dx%d, banner %d pixels, %d key pieces' % (out, right - left, bottom - top, best_size, count))


main()
