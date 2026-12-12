// 2D の描画のシェーダー (画像・図形・文字)。色は透明度を掛けた形で返し、ブレンドはその形で重ねる (Graphics.cpp の CreatePipelines)。
// SDL_GPU の決まりに合わせて資源を置く:
//   頂点シェーダーの uniform: space1 (SPIR-V では set 1)
//   ピクセルシェーダーの画像とサンプラー: space2 (set 2。SPIR-V では 1 つの combined image sampler)
//   ピクセルシェーダーの uniform: space3 (set 3)
// 頂点の入力は TEXCOORD0..3 (SDL_GPU の location 0..3)。
//
// ビルド (DXC。compile_shaders.sh が SpriteShaders.h を作る):
//   dxc -T vs_6_0 -E main -D VERTEX ... / dxc -T ps_6_0 -E main -D FRAGMENT ... (SPIR-V は -spirv も付ける)

#ifdef VERTEX

[[vk::binding(0, 1)]]
cbuffer VertexUniforms : register(b0, space1) {
	float2 TargetSize; // 描画先の大きさ (画素)
	float2 Unused;
};

struct Input {
	[[vk::location(0)]] float2 Position : TEXCOORD0; // 画素 (左上が 0)
	[[vk::location(1)]] float2 Uv : TEXCOORD1;
	[[vk::location(2)]] float4 Color : TEXCOORD2;
	[[vk::location(3)]] float4 Add : TEXCOORD3;      // 足す色 (rgb)
};

struct Output {
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 Uv : TEXCOORD0;
	[[vk::location(1)]] float4 Color : TEXCOORD1;
	[[vk::location(2)]] float4 Add : TEXCOORD2;
};

Output main(Input input) {
	Output output;
	float2 ndc = input.Position / TargetSize * 2.0 - 1.0;
	ndc.y = -ndc.y; // 画素の y は下向き、NDC の y は上向き
	output.Position = float4(ndc, 0.0, 1.0);
	output.Uv = input.Uv;
	output.Color = input.Color;
	output.Add = input.Add;
	return output;
}

#endif

#ifdef FRAGMENT

[[vk::combinedImageSampler]] [[vk::binding(0, 2)]]
Texture2D<float4> Image : register(t0, space2);
[[vk::combinedImageSampler]] [[vk::binding(0, 2)]]
SamplerState ImageSampler : register(s0, space2);

[[vk::binding(0, 3)]]
cbuffer FragmentUniforms : register(b0, space3) {
	int TextureAlpha;  // 0: 画像の透明度を無視する (不透明として描く)
	int TestMode;      // 0: 完全に透明な画素は描かない / 1: すべて描く
	int Premultiplied; // 1: 画像の色に透明度が掛かっている (レイヤー・エフェクトの画像)
	int Output;        // 0: 色に透明度を掛けて返す / 1: 掛けずに返す (Copy で写すとき) / 2: 掛けて、透明な分を白にする (比較 (暗))
};

struct Input {
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 Uv : TEXCOORD0;
	[[vk::location(1)]] float4 Color : TEXCOORD1;
	[[vk::location(2)]] float4 Add : TEXCOORD2;
};

float4 main(Input input) : SV_Target0 {
	float4 t = Image.Sample(ImageSampler, input.Uv);
	if (TextureAlpha == 0) { t.a = 1.0; }
	// (透明度の掛かった画像は、透明でも色があれば描く (加算で描いた光))
	const bool empty = Premultiplied != 0 ? all(t <= 0.0) : t.a <= 0.0;
	if (TestMode == 0 && empty) { discard; }
	const float a = t.a * input.Color.a;
	if (Output == 1) { return float4(saturate(t.rgb * input.Color.rgb + input.Add.rgb), a); }
	// 色に透明度を掛けたもの (ブレンドは、どれもこの形で重ねる)
	float3 c = Premultiplied != 0 ? saturate(t.rgb * input.Color.rgb + input.Add.rgb * t.a) : saturate(t.rgb * input.Color.rgb + input.Add.rgb) * t.a;
	c *= input.Color.a;
	if (Output == 2) { c += 1.0 - a; }
	return float4(c, a);
}

#endif
