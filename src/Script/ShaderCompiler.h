#pragma once
#include "Platform.h"

namespace tmg {

// スキンのカスタムシェーダーの HLSL (….hlsl) を、ゲームと一緒に配る DXC (ゲームのフォルダの tools/dxc。DirectX Shader Compiler) で、
// 今の GPU のドライバが読める形 (Vulkan なら SPIR-V、Direct3D 12 なら DXIL) にする。
// これで、スキンには .hlsl だけを入れておけばよい (前もって変換した .spv・.dxil があって、.hlsl より新しければ、それを読む)。
//
// 変換したものは Cache/Shaders/<名前>.spv・.dxil に残し、次からは変換しない。名前は、HLSL と、同じフォルダの .hlsl・.hlsli・.h
// (#include するもの) の中身と、変換の仕方から作る (どれかを書き換えると、変換し直す)。
class ShaderCompiler {
public:
	ShaderCompiler() = delete;

	// シェーダーの種類 (ピクセルシェーダー: エフェクト / 頂点シェーダー: メッシュ。tmg_mesh.hlsli を使うもの)
	enum class Stage { Pixel, Vertex };

	// path (拡張子を除いたパス) のシェーダーを読むときの、読むファイルのパス (拡張子を除いたもの。gfx::EffectShader::Load・gfx::VertexShader::Load に渡す)。
	//   - path.hlsl が無いか、前もって変換したもの (path.spv か path.dxil。今の GPU のドライバのもの) が path.hlsl より新しければ、path のまま
	//   - そうでなければ、変換したもの (Cache/Shaders の中。無ければ DXC で変換する) のパス
	// 変換できなければ、前もって変換したものがあれば path のまま (理由はログへ)、無ければ nullopt (error に DXC が出した文など)
	static std::optional<std::string> Prepare(const std::string& path, std::string& error, Stage stage = Stage::Pixel);
};

} // namespace tmg
