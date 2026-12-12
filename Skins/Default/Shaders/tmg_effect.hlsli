// TaikoManyGimmicks のスキンのカスタムシェーダー (エフェクト) を HLSL で書くためのファイル
//
// 書き方は SKIN_SCRIPT.md の「カスタムシェーダー」を見てください。要点:
//   - このファイルを #include して、float4 effect(float2 uv) を書く (uv: 画像の中の位置。左上 (0, 0)・右下 (1, 1))
//   - 画像は、エフェクトをかけるもの (レイヤーに描いたもの) 1 枚。色は透明度を掛けた形 (premultiplied) で受け取り、同じ形で返す
//   - Source(uv) で元の画像を読む (画像の外は透明)。Size・TexelSize・Origin・Time と、スキンが渡した値 Param(0)〜Param(63) が使える
//   - 同じフォルダの build.ps1 (Windows)・build.sh (Linux) で .spv (Vulkan) と .dxil (Direct3D 12) にして、スキンに両方を入れる
#pragma once

[[vk::combinedImageSampler]] [[vk::binding(0, 2)]]
Texture2D<float4> TmgSource : register(t0, space2);
[[vk::combinedImageSampler]] [[vk::binding(0, 2)]]
SamplerState TmgSampler : register(s0, space2);

[[vk::binding(0, 3)]]
cbuffer TmgEffect : register(b0, space3) {
	float2 Size;      // 画像の大きさ (px)
	float2 TexelSize; // 1 / Size (1 px が uv でいくつか)
	float2 Origin;    // 画像の左上の、画面での位置 (px)
	float Time;       // 時刻 (秒。game.now と同じ)
	float TmgUnused;
	float4 TmgParams[16]; // スキンが渡す値 (params。64 個)
};

// 元の画像の uv の色 (透明度を掛けた形。画像の外は透明)
float4 Source(float2 uv) {
	if (any(uv < 0.0) || any(uv > 1.0)) { return float4(0.0, 0.0, 0.0, 0.0); }
	return TmgSource.Sample(TmgSampler, uv);
}
// スキンが渡した i 番目 (0〜63) の値 (Lua の params の i + 1 番目)
float Param(int i) { return TmgParams[i / 4][i % 4]; }
// uv の、画面での位置 (px)
float2 ScreenPosition(float2 uv) { return Origin + uv * Size; }

// (これを書く)
float4 effect(float2 uv);

struct TmgInput {
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 Uv : TEXCOORD0;
};

float4 main(TmgInput input) : SV_Target0 { return effect(input.Uv); }
