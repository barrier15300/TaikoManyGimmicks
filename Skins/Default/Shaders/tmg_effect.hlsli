// TaikoManyGimmicks のスキンのカスタムシェーダー (エフェクト) を HLSL で書くためのファイル
//
// 書き方は SKIN_SCRIPT.md の「カスタムシェーダー」を見てください。要点:
//   - このファイルを #include して、float4 effect(float2 uv) を書く (uv: 画像の中の位置。左上 (0, 0)・右下 (1, 1))
//   - 画像は、エフェクトをかけるもの (レイヤーに描いたもの) 1 枚。色は透明度を掛けた形 (premultiplied) で受け取り、同じ形で返す
//   - Source(uv) で元の画像を読む (画像の外は透明)。Size・TexelSize・Origin・Time と、スキンが渡した値 Param(0)〜Param(63) が使える
//   - スキンが渡したほかの画像・キャンバス (images) は、Image1(uv)〜Image3(uv) で読む (大きさは ImageSize(1)〜ImageSize(3))
//   - 同じフォルダの build.ps1 (Windows)・build.sh (Linux) で .spv (Vulkan) と .dxil (Direct3D 12) にして、スキンに両方を入れる
#pragma once

[[vk::combinedImageSampler]] [[vk::binding(0, 2)]]
Texture2D<float4> TmgSource : register(t0, space2);
[[vk::combinedImageSampler]] [[vk::binding(0, 2)]]
SamplerState TmgSampler : register(s0, space2);
// (スキンが渡したほかの画像。使わないシェーダーには入らない)
[[vk::combinedImageSampler]] [[vk::binding(1, 2)]]
Texture2D<float4> TmgImage1 : register(t1, space2);
[[vk::combinedImageSampler]] [[vk::binding(1, 2)]]
SamplerState TmgImageSampler1 : register(s1, space2);
[[vk::combinedImageSampler]] [[vk::binding(2, 2)]]
Texture2D<float4> TmgImage2 : register(t2, space2);
[[vk::combinedImageSampler]] [[vk::binding(2, 2)]]
SamplerState TmgImageSampler2 : register(s2, space2);
[[vk::combinedImageSampler]] [[vk::binding(3, 2)]]
Texture2D<float4> TmgImage3 : register(t3, space2);
[[vk::combinedImageSampler]] [[vk::binding(3, 2)]]
SamplerState TmgImageSampler3 : register(s3, space2);

[[vk::binding(0, 3)]]
cbuffer TmgEffect : register(b0, space3) {
	float2 Size;      // 画像の大きさ (px)
	float2 TexelSize; // 1 / Size (1 px が uv でいくつか)
	float2 Origin;    // 画像の左上の、画面での位置 (px)
	float Time;       // 時刻 (秒。game.now と同じ)
	float TmgUnused;
	float4 TmgParams[16]; // スキンが渡す値 (params。64 個)
	float4 TmgImageRect[3]; // ほかの画像: GPU の画像の中の範囲 (左・上・幅・高さ)
	float4 TmgImageInfo[3]; // 〃: 大きさ (px)・色に透明度が掛かっていれば 1・渡されていれば 1
};

// 元の画像の uv の色 (透明度を掛けた形。画像の外は透明)
float4 Source(float2 uv) {
	if (any(uv < 0.0) || any(uv > 1.0)) { return float4(0.0, 0.0, 0.0, 0.0); }
	return TmgSource.Sample(TmgSampler, uv);
}
// スキンが渡したほかの画像 (images) の i 番目 (1〜3) の大きさ (px。渡されていなければ 0)
float2 ImageSize(int i) { return TmgImageInfo[i - 1].xy; }
// (image (0〜2) の uv の、GPU の画像の中での位置。隣のコマが混ざらないように、縁の画素の真ん中より外へは出さない)
float2 TmgImageUv(int image, float2 uv) {
	const float2 edge = 0.5 / max(TmgImageInfo[image].xy, 1.0);
	return TmgImageRect[image].xy + clamp(uv, edge, 1.0 - edge) * TmgImageRect[image].zw;
}
// (読んだ色を、透明度を掛けた形にする。画像の外・渡されていない画像は透明)
float4 TmgImageColor(int image, float2 uv, float4 color) {
	if (any(uv < 0.0) || any(uv > 1.0) || TmgImageInfo[image].w < 0.5) { return float4(0.0, 0.0, 0.0, 0.0); }
	return TmgImageInfo[image].z < 0.5 ? float4(color.rgb * color.a, color.a) : color;
}
// スキンが渡したほかの画像 (images の 1〜3 番目) の uv の色 (Source と同じ形。画像の外・渡されていない画像は透明)
// (画面と同じ大きさのキャンバスを、画面の同じ位置で読むときは Image1(ScreenPosition(uv) / ImageSize(1)))
float4 Image1(float2 uv) { return TmgImageColor(0, uv, TmgImage1.Sample(TmgImageSampler1, TmgImageUv(0, uv))); }
float4 Image2(float2 uv) { return TmgImageColor(1, uv, TmgImage2.Sample(TmgImageSampler2, TmgImageUv(1, uv))); }
float4 Image3(float2 uv) { return TmgImageColor(2, uv, TmgImage3.Sample(TmgImageSampler3, TmgImageUv(2, uv))); }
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
