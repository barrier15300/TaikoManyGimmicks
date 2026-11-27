// 2D の描画のシェーダー (画像・図形・文字)。SDL_GPU の決まりに合わせて資源を置く:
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
	int TextureAlpha; // 0: 画像の透明度を無視する (不透明として描く)
	int TestMode;     // 0: 完全に透明な画素は描かない / 1: すべて描く
	int Unused0;
	int Unused1;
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
	if (TestMode == 0 && t.a <= 0.0) { discard; }
	return float4(saturate(t.rgb * input.Color.rgb + input.Add.rgb), t.a * input.Color.a);
}

#endif
