# ゴーゴータイムの始まりの火花 (Skins/Default/Image/Playing/gogosplash.png) を作る
#
# 太鼓さん次郎の gogosplash と同じ形の画像: 1 コマ (幅 W・高さ H) を横に FRAMES 個並べる。
# 下の真ん中から火花が噴き上がり、扇のように広がりながら冷めて (白→黄→橙) 消える。
# gogo_splash.lua が 1 コマ INTERVAL 秒ずつ見せる (FRAMES・INTERVAL は gogo_splash.lua と合わせる)。
# 使い方: python tools/MakeGogoSplash.py [出力先]  (乱数の種は決めてあるので、何度作っても同じ画像になる)
import math, os, random, struct, sys, zlib

W, H = 220, 360        # 1 コマの大きさ (px)
FRAMES = 13
INTERVAL = 0.05        # 1 コマの秒
SPARKS = 130           # 火花の数
GRAVITY = 1500         # 落ちる速さの増え方 (px/秒²)
TRAIL = 0.03           # 筋の長さ (秒。この間の位置を重ねて描く)
SAMPLES = 4

random.seed(20261126)

# 火花: 出る時刻・寿命・速さ・向き・大きさ
sparks = []
for _ in range(SPARKS):
	speed = 820 + random.random() * 330
	tilt = math.radians((random.random() * 2 - 1) * 16)
	sparks.append({
		'x': W / 2 + (random.random() - 0.5) * 10, 'y': H + 4,
		'vx': math.sin(tilt) * speed, 'vy': -math.cos(tilt) * speed,
		'born': random.random() ** 1.5 * 0.22,
		'life': 0.42 + random.random() * 0.14,
		'size': 1.1 + random.random() * 0.9,
	})

def lerp(a, b, k):
	return tuple(x + (y - x) * k for x, y in zip(a, b))

WHITE, YELLOW, ORANGE = (1.0, 0.98, 0.9), (1.0, 0.85, 0.35), (1.0, 0.5, 0.12)

def spark_color(k):
	# 冷めるにつれて白→黄→橙
	return lerp(WHITE, YELLOW, k / 0.45) if k < 0.45 else lerp(YELLOW, ORANGE, (k - 0.45) / 0.55)

class Frame:
	def __init__(self):
		self.a = [0.0] * (W * H)
		self.r = [0.0] * (W * H)
		self.g = [0.0] * (W * H)
		self.b = [0.0] * (W * H)

	# (cx, cy) に、横 sx・縦 sy のぼかしの光を、強さ amount・色 color で足す
	def blob(self, cx, cy, sx, sy, amount, color):
		x0, x1 = max(0, int(cx - 3 * sx)), min(W - 1, int(cx + 3 * sx) + 1)
		y0, y1 = max(0, int(cy - 3 * sy)), min(H - 1, int(cy + 3 * sy) + 1)
		for y in range(y0, y1 + 1):
			dy = (y - cy) / sy
			for x in range(x0, x1 + 1):
				dx = (x - cx) / sx
				v = amount * math.exp(-(dx * dx + dy * dy) / 2)
				if v < 1e-3:
					continue
				i = y * W + x
				self.a[i] += v
				self.r[i] += v * color[0]
				self.g[i] += v * color[1]
				self.b[i] += v * color[2]

	# 1 行ずつの RGBA (重なった光は、濃さを 1 - e^-a でなだらかに頭打ちにする)
	def rows(self):
		for y in range(H):
			row = bytearray()
			for x in range(W):
				i = y * W + x
				a = self.a[i]
				if a <= 0:
					row += b'\xff\xff\xff\x00'
					continue
				alpha = 1 - math.exp(-a * 1.4)
				row += bytes((min(255, round(self.r[i] / a * 255)), min(255, round(self.g[i] / a * 255)),
							  min(255, round(self.b[i] / a * 255)), min(255, round(alpha * 255))))
			yield bytes(row)

def render(t):
	f = Frame()
	# 根元の光 (噴き出した直後がいちばん強く、すぐ引く)
	flame = max(0.0, 1 - abs(t - 0.07) / 0.07) if t < 0.07 else max(0.0, 1 - (t - 0.07) / 0.28)
	if flame > 0:
		f.blob(W / 2, H - 50 - 60 * min(1, t / 0.1), 15, 70, 1.1 * flame, YELLOW)
		f.blob(W / 2, H - 20, 8, 30, 1.5 * flame, WHITE)
	for s in sparks:
		age = t - s['born']
		if age <= 0 or age >= s['life']:
			continue
		k = age / s['life']
		fade = 1 - k ** 2.2 # 終わりの近くまで明るいまま
		for j in range(SAMPLES):
			a2 = age - TRAIL * j / SAMPLES
			if a2 < 0:
				break
			x = s['x'] + s['vx'] * a2
			y = s['y'] + s['vy'] * a2 + GRAVITY * a2 * a2 / 2
			tail = 1 - j / SAMPLES
			size = s['size'] * (0.6 + 0.4 * tail)
			f.blob(x, y, size * 3.2, size * 3.2, 0.3 * fade * tail, lerp(YELLOW, ORANGE, k))  # 外側の光
			f.blob(x, y, size, size, 1.6 * fade * tail, spark_color(k))                      # 芯
	return f

def png(path, frames):
	# コマを横に並べた 1 枚の PNG (RGBA 8bit)
	rows = [b''] * H
	for f in frames:
		for y, row in enumerate(f.rows()):
			rows[y] += row
	raw = b''.join(b'\x00' + r for r in rows)
	def chunk(kind, data):
		return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff)
	with open(path, 'wb') as out:
		out.write(b'\x89PNG\r\n\x1a\n')
		out.write(chunk(b'IHDR', struct.pack('>IIBBBBB', W * len(frames), H, 8, 6, 0, 0, 0)))
		out.write(chunk(b'IDAT', zlib.compress(raw, 9)))
		out.write(chunk(b'IEND', b''))

if __name__ == '__main__':
	root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
	path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, 'Skins', 'Default', 'Image', 'Playing', 'gogosplash.png')
	png(path, [render((i + 0.5) * INTERVAL) for i in range(FRAMES)])
	print(path)
