"""訳す文 (鍵) をソースから集めて、Languages/*.json をそろえる。

使い方 (プロジェクトの直下か tools/ で):
    python tools/UpdateLanguageKeys.py          … ja.json を作り直し、ほかの言語に足りない鍵を空で足す
    python tools/UpdateLanguageKeys.py --check  … 何も書かずに、足りない・使われていない鍵の数だけ出す

拾う文 (src/ の .cpp・.h。日本語を含む文字列だけ):
    - lang.Tr("…") の括弧の中の文字列 (lang.Tr(条件 ? "a" : "b") の両方も。ctx_.lang・ctx.lang・lang_・lang-> も)
    - lang.Format("…", …) の最初の引数の文字列
    (並べて書いた文字列 "…" "…" は 1 つにつなぐ)
    - TrKey("…") (文を変数に入れてから訳すもの。設定の表など)
    - Config/GameConfig.cpp の設定の表の行 (Def("名前", …, "短い名前", "説明")) の文字列
ja.json: 全部の鍵を「鍵 = そのままの日本語」で並べる (ほかの言語を作るときのひな形)。
ほかの言語: 足りない鍵を "" (まだ訳していない。画面には日本語で出る) で足す。使われていない鍵は消さずに一覧に出す。
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
# ソースは直下の src (Legacy 移行の前の並びなら refactored/src。tools/MigrateLegacy.ps1)
SRC = os.path.join(ROOT, 'refactored', 'src') if os.path.isdir(os.path.join(ROOT, 'refactored', 'src')) else os.path.join(ROOT, 'src')
LANG_DIR = os.path.join(ROOT, 'Languages')

JP = re.compile('[぀-ヿ一-鿿]')
STRING = re.compile(r'"((?:[^"\\]|\\.)*)"')


def unescape(text):
	# C++ の文字列リテラルの中身 (\" \\ \n \t) を元の文に
	out = []
	i = 0
	while i < len(text):
		c = text[i]
		if c == '\\' and i + 1 < len(text):
			n = text[i + 1]
			out.append({'n': '\n', 't': '\t', '"': '"', '\\': '\\', "'": "'"}.get(n, n))
			i += 2
			continue
		out.append(c)
		i += 1
	return ''.join(out)


def strip_comments(code):
	# // と /* */ のコメントを空白にする (文字列の中は残す)
	out = []
	i = 0
	n = len(code)
	while i < n:
		c = code[i]
		if c == '"':
			j = i + 1
			while j < n and code[j] != '"':
				j += 2 if code[j] == '\\' else 1
			out.append(code[i:j + 1])
			i = j + 1
		elif c == "'" and i + 2 < n:
			j = i + 1
			while j < n and code[j] != "'":
				j += 2 if code[j] == '\\' else 1
			out.append(code[i:j + 1])
			i = j + 1
		elif code.startswith('//', i):
			j = code.find('\n', i)
			i = n if j < 0 else j
		elif code.startswith('/*', i):
			j = code.find('*/', i + 2)
			i = n if j < 0 else j + 2
		else:
			out.append(c)
			i += 1
	return ''.join(out)


def call_args(code, start):
	# code[start] が '(' のとき、対応する ')' までの中身と、最初の引数 (一番外側の ',' まで) を返す
	depth = 0
	i = start
	first_end = None
	n = len(code)
	while i < n:
		c = code[i]
		if c == '"':
			i += 1
			while i < n and code[i] != '"':
				i += 2 if code[i] == '\\' else 1
		elif c in '([{':
			depth += 1
		elif c in ')]}':
			depth -= 1
			if depth == 0:
				inner = code[start + 1:i]
				return inner, inner if first_end is None else code[start + 1:first_end]
		elif c == ',' and depth == 1 and first_end is None:
			first_end = i
		i += 1
	return '', ''


def literals(code):
	# 文字列リテラルの中身。空白 (改行) だけをはさんで並んだもの ("a\n" "b") は C++ と同じく 1 つにつなぐ
	out = []
	last_end = None
	for s in STRING.finditer(code):
		text = unescape(s.group(1))
		if last_end is not None and code[last_end:s.start()].strip() == '':
			out[-1] += text
		else:
			out.append(text)
		last_end = s.end()
	return out


def collect(path, keys):
	code = strip_comments(open(path, encoding='utf-8-sig').read())
	# (訳の表は ctx_.lang・ctx.lang・lang・lang_ (lang-> も) の名前で持つ。FixedText::Format など、ほかの Format は拾わない)
	for m in re.finditer(r'(?:\b(?:lang_?|Lang\(\w+\))(?:\.|->)(Tr|Format)|\b(TrKey))\s*\(', code):
		inner, first = call_args(code, m.end() - 1)
		for text in literals(first if m.group(1) == 'Format' else inner):
			if JP.search(text):
				keys.setdefault(text, os.path.relpath(path, SRC))
	if os.path.basename(path) == 'GameConfig.cpp':
		for line in code.split('\n'):
			if 'Def("' in line:
				for s in STRING.finditer(line):
					text = unescape(s.group(1))
					if JP.search(text):
						keys.setdefault(text, 'Config/GameConfig.cpp')


def main():
	check = '--check' in sys.argv
	keys = {}
	for d, _, names in os.walk(SRC):
		for name in sorted(names):
			if name.endswith(('.cpp', '.h')):
				collect(os.path.join(d, name), keys)
	ordered = sorted(keys)
	print(f'鍵: {len(ordered)} (src: {SRC})')

	if not check:
		os.makedirs(LANG_DIR, exist_ok=True)
	ja = {'Name': '日本語', 'Strings': {k: k for k in ordered}}
	if not check:
		with open(os.path.join(LANG_DIR, 'ja.json'), 'w', encoding='utf-8', newline='\n') as f:
			json.dump(ja, f, ensure_ascii=False, indent='\t')
			f.write('\n')

	for name in sorted(os.listdir(LANG_DIR)) if os.path.isdir(LANG_DIR) else []:
		if not name.endswith('.json') or name == 'ja.json':
			continue
		path = os.path.join(LANG_DIR, name)
		data = json.load(open(path, encoding='utf-8-sig'))
		strings = data.get('Strings', {})
		missing = [k for k in ordered if k not in strings]
		empty = [k for k in ordered if strings.get(k) == '']
		unused = [k for k in strings if k not in keys]
		print(f'{name}: 足りない {len(missing)}・まだ訳していない {len(empty)}・使われていない {len(unused)}')
		for k in unused[:20]:
			print('  (使われていない) ' + k.replace('\n', '\\n')[:100])
		if check or not missing:
			continue
		# 足りない鍵を空で足す (並びは鍵の順。使われていない鍵は後ろに残す)
		merged = {k: strings.get(k, '') for k in ordered}
		for k in unused:
			merged[k] = strings[k]
		data['Strings'] = merged
		with open(path, 'w', encoding='utf-8', newline='\n') as f:
			json.dump(data, f, ensure_ascii=False, indent='\t')
			f.write('\n')


if __name__ == '__main__':
	main()
