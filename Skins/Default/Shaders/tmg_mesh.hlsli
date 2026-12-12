// TaikoManyGimmicks のスキンの頂点シェーダー (メッシュ・3D のモデルの頂点を動かす) を HLSL で書くためのファイル
//
// 書き方は SKIN_SCRIPT.md の「頂点シェーダー」を見てください。要点:
//   - このファイルを #include して、TmgOutput vertex(TmgVertex v) を書く
//   - TmgDefault(v) が組み込みのものと同じ (頂点を Model・View・Projection で画面に写し、光を当てる)。v.position などを変えてから渡すと、動かした形で描ける
//   - 座標は画面と同じく x が右・y が下 (px) で、z は奥 (画面の向こうが正)
//   - Time と、スキンが渡した値 Param(0)〜Param(63) が使える
//   - Lua では load に { vertex_shader = "Shaders/名前" } と書いて読み、gfx.mesh・モデルの draw の shader に渡す
//   - 同じフォルダの build.ps1 (Windows)・build.sh (Linux) で .spv (Vulkan) と .dxil (Direct3D 12) にできる
//     (このファイルを #include したものは、頂点シェーダー (vs_6_0) として変換する)
#pragma once

[[vk::binding(0, 1)]]
cbuffer TmgMesh : register(b0, space1) {
	row_major float4x4 Model;               // 頂点 → 画面の空間 (gfx.mesh の x・y・z・rx・ry・rz・scale)
	row_major float4x4 View;                // 画面の空間 → カメラから見た空間 (gfx.begin_3d のカメラ)
	row_major float4x4 Projection;          // カメラから見た空間 → クリップ空間
	row_major float4x4 ModelViewProjection; // Projection × View × Model
	row_major float4x4 NormalMatrix;        // 法線を頂点 → 画面の空間へ (Model の逆行列の転置)
	float4 Tint;           // 明るさ (rgb。gfx.bright) と濃さ (a。alpha)
	float4 AddColor;       // 加える色 (rgb。gfx.add_color)
	float4 LightDirection; // 光の進む向き (xyz。長さ 1) と、光を当てるか (w が 1)
	float4 LightColor;     // 光の色 (rgb) と、環境光の割合 (a)
	float2 TargetSize;     // 描画先の大きさ (px)
	float Time;            // 時刻 (秒。game.now と同じ)
	float Ortho;           // 遠近感の無いカメラなら 1
	float4 TmgClipAdjust;  // (本体が使う)
	float4 TmgParams[16];  // スキンが渡す値 (params。64 個)
};

// スキンが渡した i 番目 (0〜63) の値 (Lua の params の i + 1 番目)
float Param(int i) { return TmgParams[i / 4][i % 4]; }

// 頂点 1 つ (メッシュ・モデルの値)
struct TmgVertex {
	float3 position; // 位置 (メッシュの座標。Model を掛ける前)
	float2 uv;       // 画像の中の位置
	float4 color;    // 色と濃さ (0〜1)
	float3 normal;   // 法線 (面の表の向き)
};

// 頂点シェーダーが返すもの
struct TmgOutput {
	float4 position; // クリップ空間の位置 (TmgProject で作る)
	float2 uv;
	float4 color;    // 色と濃さ (Tint と光を掛けたもの)
};

// 頂点の位置 → 画面の空間 (Model を掛ける)
float3 TmgToScreen(float3 position) { return mul(Model, float4(position, 1.0)).xyz; }
// 画面の空間の位置 → クリップ空間 (カメラで写す)
float4 TmgProject(float3 screen) { return mul(Projection, mul(View, float4(screen, 1.0))); }
// 法線 → 画面の空間 (長さ 1)
float3 TmgNormal(float3 normal) {
	const float3 n = mul((float3x3)NormalMatrix, normal);
	const float len = length(n);
	return len > 0.0 ? n / len : float3(0.0, 0.0, -1.0);
}
// 色に Tint と光 (画面の空間の法線 normal に当たる分) を掛ける
float4 TmgShade(float4 color, float3 normal) {
	color *= Tint;
	if (LightDirection.w > 0.5) {
		const float lambert = saturate(dot(normal, -LightDirection.xyz));
		color.rgb *= LightColor.rgb * (LightColor.a + (1.0 - LightColor.a) * lambert);
	}
	return color;
}
// 組み込みのものと同じ変換
TmgOutput TmgDefault(TmgVertex v) {
	TmgOutput o;
	o.position = TmgProject(TmgToScreen(v.position));
	o.uv = v.uv;
	o.color = TmgShade(v.color, TmgNormal(v.normal));
	return o;
}

// (これを書く)
TmgOutput vertex(TmgVertex v);

struct TmgInput {
	[[vk::location(0)]] float3 Position : TEXCOORD0;
	[[vk::location(1)]] float2 Uv : TEXCOORD1;
	[[vk::location(2)]] float4 Color : TEXCOORD2;
	[[vk::location(3)]] float3 Normal : TEXCOORD3;
};

struct TmgVsOutput {
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 Uv : TEXCOORD0;
	[[vk::location(1)]] float4 Color : TEXCOORD1;
	[[vk::location(2)]] float4 Add : TEXCOORD2;
};

TmgVsOutput main(TmgInput input) {
	TmgVertex v;
	v.position = input.Position;
	v.uv = input.Uv;
	v.color = input.Color;
	v.normal = input.Normal;
	const TmgOutput o = vertex(v);
	TmgVsOutput output;
	// (レイヤーの画像に描くときの付け替え)
	output.Position = float4(o.position.xy * TmgClipAdjust.xy + TmgClipAdjust.zw * o.position.w, o.position.zw);
	output.Uv = o.uv;
	output.Color = o.color;
	output.Add = float4(AddColor.rgb, 0.0);
	return output;
}
