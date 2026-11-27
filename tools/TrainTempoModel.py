"""BPM 推定の候補の選び方を学習する (譜面エディターの BPM 推定。src/Editor/TempoEstimate)

使い方:
  1. 譜面エディターを、環境変数 TMG_TEMPO_FEATURES=ファイル を付けて開き、BPM 推定のパネルを出すと、
     窓ごとの候補の特徴と、その時刻の譜面の BPM が、そのファイルに書き足される (曲ごとに開き直して集める)
  2. python tools/TrainTempoModel.py 特徴のファイル [...] [--write src/Editor/TempoModel.h]  (リポジトリの直下で)
     - 曲を 1 つずつ外して学習し、外した曲で確かめる (交差検証)。規則だけの選び方 (自己相関 × 好みの重み × 説明のつき方) と比べて出す
     - --write を付けると、全部の曲で学習した重みを C++ のヘッダーに書く (TempoEstimate が使う)
     - --no-cv: 曲を外して確かめるのを飛ばす (重みを書くだけ)
     - --check ヘッダー: 学習はせず、書き出した C++ のモデルの点 (最後の列) が、そのヘッダーの重みでの点と合うかを確かめる
     - --stride 秒: 曲ごとに、この秒数に 1 つの窓だけを使う (既定 0.5。隣どうしの窓はほとんど同じ音を見ているので、間引いて軽くする。0 なら全部)

モデル: 窓ごとの候補の中から 1 つを選ぶ条件付きロジット (候補の点 = 重み・特徴。窓の中でソフトマックス)。
正解: その時刻の譜面の BPM の ±3% に入る候補 (窓の前後で譜面の BPM が 1% 以上変わる窓・正解の候補が無い窓は学習に使わない)。
外の道具 (numpy など) は使わない。
"""
import math
import random
import re
import sys
from collections import defaultdict

NOTE_VALUE_COUNT = 10
# 特徴の名前 (C++ の TempoEstimate::ModelFeatures と同じ順)
FEATURES = [
	'log_correlation', 'log_beat_fit', 'log_sixteenth_fit', 'log_contrast', 'rhythm', 'rejected',
	'octave', 'octave_sq', 'log_intervals',
] + ['share_%d' % i for i in range(NOTE_VALUE_COUNT)]
TOLERANCE = 0.03
OCTAVE_CENTER = 150.0  # (BPM の高さの特徴: この BPM から何オクターブか)


def features_of(c):
	octave = math.log2(c['bpm'] / OCTAVE_CENTER)
	return [
		math.log(max(c['correlation'], 1e-4)),
		math.log(max(c['beat_fit'], 1e-4)),
		math.log(max(c['sixteenth_fit'], 1e-4)),
		math.log(max(min(c['contrast'], 100.0), 1e-4)),
		c['rhythm'],
		1.0 if c['rejected'] else 0.0,
		octave,
		octave * octave,
		math.log(c['intervals'] + 1.0),
	] + c['shares']


def load(paths, stride=0.0):
	windows = defaultdict(dict)  # (song, time) -> {bpm key: candidate}
	meta = {}
	for path in paths:
		names = None
		for line in open(path, encoding='utf-8', errors='replace'):
			f = line.rstrip('\n').split('\t')
			if f[0] == 'song':
				names = f  # (列の名前の行)
				continue
			if names is None or len(f) != len(names):
				continue
			row = dict(zip(names, f))
			song, time = row['song'], float(row['time'])
			chart, low, high = float(row['chart']), float(row['low']), float(row['high'])
			c = {name: float(row[name]) for name in ('bpm', 'correlation', 'beat_fit', 'sixteenth_fit', 'contrast', 'rhythm', 'prior')}
			c['intervals'] = int(row['intervals'])
			c['rejected'] = row['rejected'] == '1'
			c['shares'] = [float(row['share_%d' % i]) for i in range(NOTE_VALUE_COUNT)]
			if 'model' in row:
				c['model'] = float(row['model'])  # (C++ のモデルの点。重みを書いた後の確かめ用)
			key = (song, round(time, 3))
			windows[key][round(c['bpm'], 2)] = c
			meta[key] = (chart, low, high)
	out = []
	buckets = set()  # (曲, stride の何番目) のうち、もう使ったもの
	for key, cands in sorted(windows.items()):
		if stride > 0:
			bucket = (key[0], math.floor(key[1] / stride))
			if bucket in buckets:
				continue
			buckets.add(bucket)
		chart, low, high = meta[key]
		cands = list(cands.values())
		for c in cands:
			c['x'] = features_of(c)
			c['positive'] = abs(c['bpm'] / chart - 1) < TOLERANCE
		out.append({'song': key[0], 'time': key[1], 'chart': chart, 'stable': high / max(low, 1e-9) < 1.01, 'cands': cands})
	return out


def rule_pick(w, use_rhythm=True):
	best, best_score = None, 0.0
	for c in w['cands']:
		score = 0.0 if c['rejected'] else c['correlation'] * c['prior'] * (c['rhythm'] if use_rhythm else 1.0)
		if score > best_score:
			best, best_score = c, score
	return best


def standardize(windows):
	n = len(FEATURES)
	total, count = [0.0] * n, 0
	for w in windows:
		for c in w['cands']:
			for i in range(n):
				total[i] += c['x'][i]
			count += 1
	mean = [t / max(count, 1) for t in total]
	var = [0.0] * n
	for w in windows:
		for c in w['cands']:
			for i in range(n):
				var[i] += (c['x'][i] - mean[i]) ** 2
	scale = [math.sqrt(v / max(count, 1)) or 1.0 for v in var]
	return mean, scale


def score(weight, mean, scale, x):
	return sum(weight[i] * (x[i] - mean[i]) / scale[i] for i in range(len(weight)))


def train(windows, epochs=150, rate=0.05, l2=0.05, seed=1, balanced=True):
	usable = [w for w in windows if w['stable'] and any(c['positive'] for c in w['cands'])]
	# (曲ごとの重み: 窓の多い曲に引っぱられないよう、どの曲も合わせて同じ重みに)
	per_song = defaultdict(int)
	for w in usable:
		per_song[w['song']] += 1
	mean, scale = standardize(usable)
	n = len(FEATURES)
	weight = [0.0] * n
	# (Adam)
	m, v = [0.0] * n, [0.0] * n
	beta1, beta2, eps = 0.9, 0.999, 1e-8
	rng = random.Random(seed)
	data = []
	for w in usable:
		xs = [[(c['x'][i] - mean[i]) / scale[i] for i in range(n)] for c in w['cands']]
		target = min((c for c in w['cands'] if c['positive']), key=lambda c: abs(c['bpm'] / w['chart'] - 1))
		share = len(usable) / (len(per_song) * per_song[w['song']]) if balanced else 1.0
		data.append((xs, w['cands'].index(target), share))
	step = 0
	batch = 64
	for epoch in range(epochs):
		rng.shuffle(data)
		for start in range(0, len(data), batch):
			grad = [l2 * wi for wi in weight]
			for xs, t, share in data[start:start + batch]:
				scores = [sum(weight[i] * x[i] for i in range(n)) for x in xs]
				top = max(scores)
				exps = [math.exp(s - top) for s in scores]
				z = sum(exps)
				for k, x in enumerate(xs):
					p = (exps[k] / z - (1.0 if k == t else 0.0)) * share
					if p != 0.0:
						for i in range(n):
							grad[i] += p * x[i] / batch
			step += 1
			for i in range(n):
				m[i] = beta1 * m[i] + (1 - beta1) * grad[i]
				v[i] = beta2 * v[i] + (1 - beta2) * grad[i] ** 2
				mh = m[i] / (1 - beta1 ** step)
				vh = v[i] / (1 - beta2 ** step)
				weight[i] -= rate * mh / (math.sqrt(vh) + eps)
	return weight, mean, scale


def accuracy(windows, pick):
	stable = [w for w in windows if w['stable']]
	hit = sum(1 for w in stable if (lambda c: c is not None and c['positive'])(pick(w)))
	return hit, len(stable)


def model_pick(weight, mean, scale, skip_rejected):
	def pick(w):
		cands = [c for c in w['cands'] if not (skip_rejected and c['rejected'])]
		if not cands:
			return None
		return max(cands, key=lambda c: score(weight, mean, scale, c['x']))
	return pick


def read_header(path):
	text = open(path, encoding='utf-8').read()
	values = {}
	for name in ('Mean', 'Scale', 'Weight'):
		m = re.search(r'double %s\[FeatureCount\] = \{([^}]*)\}' % name, text)
		values[name] = [float(v) for v in m.group(1).split(',')]
	return values['Weight'], values['Mean'], values['Scale']


def check(windows, header):
	# C++ が書き出したモデルの点 (最後の列) と、ヘッダーの重みでここで求めた点を比べる (特徴は書き出しで丸めてあるので少しずれる)
	weight, mean, scale = read_header(header)
	worst, same, total = 0.0, 0, 0
	for w in windows:
		cands = [c for c in w['cands'] if 'model' in c]
		if not cands:
			continue
		for c in cands:
			worst = max(worst, abs(score(weight, mean, scale, c['x']) - c['model']))
		total += 1
		same += max(cands, key=lambda c: c['model']) is max(cands, key=lambda c: score(weight, mean, scale, c['x']))
	print('check: windows %d, same pick %d, max score diff %.4f' % (total, same, worst))


def main():
	args = sys.argv[1:]
	out = None
	header = None
	if '--write' in args:
		i = args.index('--write')
		out = args[i + 1]
		del args[i:i + 2]
	cv = '--no-cv' not in args
	if not cv:
		args.remove('--no-cv')
	if '--check' in args:
		i = args.index('--check')
		header = args[i + 1]
		del args[i:i + 2]
	stride = 0.5
	if '--stride' in args:
		i = args.index('--stride')
		stride = float(args[i + 1])
		del args[i:i + 2]
	windows = load(args, 0.0 if header else stride)
	if header:
		check(windows, header)
		return
	songs = sorted(set(w['song'] for w in windows))
	print('windows', len(windows), 'stable', sum(1 for w in windows if w['stable']), 'songs', len(songs))
	if cv:
		cross_validate(windows, songs)
	if out:
		write_header(out, windows, songs)


def cross_validate(windows, songs):
	# 列: 聞き分けを使わない規則 (自己相関 × 好みの重み) / 規則 (× 説明のつき方) / モデル / モデル (捨てた候補を除く)
	names = ('base', 'rule', 'model', 'model*')
	print('%-40s' % 'song (held out)' + ''.join('%8s' % n for n in names))
	hits, count = [0] * len(names), 0
	for song in songs:
		train_set = [w for w in windows if w['song'] != song]
		test_set = [w for w in windows if w['song'] == song]
		weight, mean, scale = train(train_set)
		results = [
			accuracy(test_set, lambda w: rule_pick(w, False)),
			accuracy(test_set, rule_pick),
			accuracy(test_set, model_pick(weight, mean, scale, False)),
			accuracy(test_set, model_pick(weight, mean, scale, True)),
		]
		for i, (hit, n) in enumerate(results):
			hits[i] += hit
		count += results[0][1]
		print('%-40s' % song[:40] + ''.join('%7.0f%%' % (100 * hit / max(n, 1)) for hit, n in results) + '  (%d)' % results[0][1])
	print('%-40s' % 'total' + ''.join('%7.1f%%' % (100 * hit / max(count, 1)) for hit in hits) + '  (%d)' % count)
	print('(base: 聞き分けを使わない規則 / rule: 規則 / model*: リズムが合わないとして捨てた候補を除いて選ぶ)')


def write_header(out, windows, songs):
	weight, mean, scale = train(windows)
	with open(out, 'w', encoding='utf-8', newline='\n') as f:
		f.write('#pragma once\n')
		f.write('// BPM 推定の候補の選び方の、学習した重み (tools/TrainTempoModel.py が書いたもの。手で書き換えない)\n')
		f.write('// 特徴の順: %s\n' % ', '.join(FEATURES))
		f.write('// 学習した曲: %d 曲・%d 窓\n\n' % (len(songs), sum(1 for w in windows if w['stable'])))
		f.write('namespace tmg::TempoModel {\n\n')
		f.write('inline constexpr int FeatureCount = %d;\n' % len(FEATURES))
		f.write('inline constexpr double OctaveCenter = %.9g;\n' % OCTAVE_CENTER)
		for name, values in (('Mean', mean), ('Scale', scale), ('Weight', weight)):
			f.write('inline constexpr double %s[FeatureCount] = { %s };\n' % (name, ', '.join('%.9g' % v for v in values)))
		f.write('\n} // namespace tmg::TempoModel\n')
	print('wrote', out)


if __name__ == '__main__':
	main()
