# RgbToNv12.comp を SPIR-V にして、C++ の配列 (RgbToNv12.h) に書く。
# ビルドには要らない (できた RgbToNv12.h を使う)。シェーダーを変えたときだけ、Vulkan SDK の glslangValidator で実行する:
#   python compile_shaders.py [glslangValidator の場所]
import os
import struct
import subprocess
import sys
import tempfile

here = os.path.dirname(os.path.abspath(__file__))
validator = sys.argv[1] if len(sys.argv) > 1 else 'glslangValidator'
with tempfile.TemporaryDirectory() as work:
	spv = os.path.join(work, 'RgbToNv12.spv')
	subprocess.check_call([validator, '-V', '--target-env', 'vulkan1.3', os.path.join(here, 'RgbToNv12.comp'), '-o', spv])
	data = open(spv, 'rb').read()
words = struct.unpack('<%dI' % (len(data) // 4), data)
lines = ['// RgbToNv12.comp を compile_shaders.py で変換したもの (手で書き換えない)', '#pragma once', '#include <cstdint>', '',
	'namespace tmg::shaders {', '', 'inline constexpr std::uint32_t RgbToNv12[] = {']
for i in range(0, len(words), 8):
	lines.append('\t' + ', '.join('0x%08x' % w for w in words[i:i + 8]) + ',')
lines += ['};', '', '} // namespace tmg::shaders', '']
open(os.path.join(here, 'RgbToNv12.h'), 'w', encoding='utf-8', newline='\n').write('\n'.join(lines))
print('words', len(words))
