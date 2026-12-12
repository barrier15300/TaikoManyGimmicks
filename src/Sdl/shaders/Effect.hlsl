// エフェクトのシェーダー (レイヤーの画像 1 枚を、同じ大きさの画像 1 枚にする。Graphics.cpp の EndLayer)。
// 画像の色には透明度が掛かっている (premultiplied)。資源の置き方は Sprite.hlsl と同じ:
//   ピクセルシェーダーの画像とサンプラー: space2 (set 2。SPIR-V では 1 つの combined image sampler)
//   ピクセルシェーダーの uniform: space3 (set 3)。形はスキンのカスタムシェーダー (Skins/Default/Shaders/tmg_effect.hlsli) と同じ
// 頂点シェーダーは画面全体を覆う三角形 1 つ (頂点の入力なし。3 頂点を描く)。
//
// ビルド (DXC。compile_shaders.sh が EffectShaders.h を作る):
//   dxc -T vs_6_0 -E main -D VERTEX ... / dxc -T ps_6_0 -E <BlurMain など> -D FRAGMENT ...

#ifdef VERTEX

struct Output {
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 Uv : TEXCOORD0;
};

Output main(uint id : SV_VertexID) {
	// (0, 0)・(2, 0)・(0, 2) の三角形で、uv の 0〜1 (画面全体) を覆う
	const float2 uv = float2((float)((id << 1) & 2), (float)(id & 2));
	Output output;
	output.Position = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
	output.Uv = uv;
	return output;
}

#endif

#ifdef FRAGMENT

[[vk::combinedImageSampler]] [[vk::binding(0, 2)]]
Texture2D<float4> Source : register(t0, space2);
[[vk::combinedImageSampler]] [[vk::binding(0, 2)]]
SamplerState SourceSampler : register(s0, space2);

[[vk::binding(0, 3)]]
cbuffer EffectUniforms : register(b0, space3) {
	float2 Size;      // 画像の大きさ (px)
	float2 TexelSize; // 1 / Size
	float2 Origin;    // 画像の左上の、画面での位置 (px)
	float Time;       // 秒
	float Unused;
	float4 Params[4]; // エフェクトごとの値
};

struct Input {
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 Uv : TEXCOORD0;
};

// 画像の外は透明
float4 Fetch(float2 uv) {
	if (any(uv < 0.0) || any(uv > 1.0)) { return float4(0.0, 0.0, 0.0, 0.0); }
	return Source.Sample(SourceSampler, uv);
}

// ---- ぼかし (縦か横の 1 方向。2 回で縦横) ----
// Params[0]: x 半径 (px)、yz 向き ((1, 0) か (0, 1))
// Params[1]: 影の色 (rgb) と濃さ (a)。a が 0 より大きければ、透明度だけを使ってこの色の影にする
float4 Silhouette(float4 c) { return Params[1].a > 0.0 ? float4(Params[1].rgb, 1.0) * (c.a * Params[1].a) : c; }

float4 BlurMain(Input input) : SV_Target0 {
	const float radius = Params[0].x;
	const float2 direction = Params[0].yz * TexelSize;
	// (半径の 3 分の 1 を標準偏差にした正規分布。片側 32 点までにし、それより広ければ間をあけて (補間で) 読む)
	const int n = (int)min(ceil(radius), 32.0);
	if (n <= 0) { return Silhouette(Fetch(input.Uv)); }
	const float step = radius / n;
	const float sigma = radius / 3.0;
	float4 sum = float4(0.0, 0.0, 0.0, 0.0);
	float total = 0.0;
	[loop] for (int i = -n; i <= n; ++i) {
		const float x = i * step;
		const float w = exp(-x * x / (2.0 * sigma * sigma));
		sum += Fetch(input.Uv + direction * x) * w;
		total += w;
	}
	return Silhouette(sum / total);
}

// ---- 発光の元 (明るい所だけを取り出す) ----
// Params[0]: x しきい値 (明るさ 0〜1。これより暗い所は光らない)、y 1 なら光の色を使う
// Params[1]: 光の色 (rgb。明るさを掛けて使う)
static const float3 kLuma = float3(0.2126, 0.7152, 0.0722);

float4 ThresholdMain(Input input) : SV_Target0 {
	const float4 c = Fetch(input.Uv);
	if (c.a <= 0.0) { return float4(0.0, 0.0, 0.0, 0.0); }
	const float luma = dot(c.rgb / c.a, kLuma);
	// (しきい値の 0.1 手前から明るくなる)
	const float k = saturate((luma - Params[0].x) * 10.0 + 1.0);
	if (Params[0].y > 0.5) { return float4(Params[1].rgb * (luma * c.a * k), c.a * k); }
	return c * k;
}

// ---- 縁取り (形のふちからの距離。横・縦の 2 回) ----
// 透明度 a の画素は、真ん中から (a - 0.5) だけはみ出す形とみなす (a = 1 なら画素のふちまで)。
// 横の回: 同じ行で一番近い形までの横の距離 (+ 0.5) を、2 バイトにして書く (無ければ 256)
// Params[0]: x 縁の太さ (px)
float4 Encode(float d) {
	const float q = round(saturate(d / 256.0) * 65535.0);
	const float hi = floor(q / 256.0);
	return float4(hi / 255.0, (q - hi * 256.0) / 255.0, 0.0, 1.0);
}
float Decode(float4 c) { return (round(c.r * 255.0) * 256.0 + round(c.g * 255.0)) / 65535.0 * 256.0; }

float4 DistanceHMain(Input input) : SV_Target0 {
	const int n = (int)min(ceil(Params[0].x) + 1.0, 130.0);
	float best = 256.0;
	[loop] for (int i = -n; i <= n; ++i) {
		const float a = Fetch(input.Uv + float2(i * TexelSize.x, 0.0)).a;
		if (a > 0.0) { best = min(best, abs(i) + 1.0 - a); }
	}
	return Encode(best);
}

// 縦の回: 横の距離と縦の距離から形までの距離を出し、太さの中を色で塗る (透明度を掛けた色)
// Params[0]: x 縁の太さ (px)。Params[1]: 色 (rgb) と濃さ (a)
float4 DistanceVMain(Input input) : SV_Target0 {
	const float size = Params[0].x;
	const int n = (int)min(ceil(size) + 1.0, 130.0);
	float d = 256.0;
	[loop] for (int i = -n; i <= n; ++i) {
		const float2 uv = input.Uv + float2(0.0, i * TexelSize.y);
		if (uv.y < 0.0 || uv.y > 1.0) { continue; }
		const float s = Decode(Source.Sample(SourceSampler, uv));
		if (s < 255.0) { d = min(d, sqrt(s * s + (float)(i * i))); }
	}
	// (d - 0.5 が形のふちからの距離)
	const float coverage = saturate(size + 1.0 - d);
	return float4(Params[1].rgb, 1.0) * (coverage * Params[1].a);
}

// ---- 色の行列 (色調補正・単色化) ----
// Params[0..2]: 出す r・g・b の行 (xyz が元の rgb に掛ける値、w が足す値)
float4 MatrixMain(Input input) : SV_Target0 {
	const float4 c = Fetch(input.Uv);
	const float3 m = float3(dot(Params[0].xyz, c.rgb), dot(Params[1].xyz, c.rgb), dot(Params[2].xyz, c.rgb)) +
		float3(Params[0].w, Params[1].w, Params[2].w) * c.a;
	// (透明度を掛けた色なので、透明度まで。加算で描いた光 (透明で色があるもの) は、その明るさまで)
	return float4(clamp(m, 0.0, max(c.a, max(c.r, max(c.g, c.b)))), c.a);
}

#endif
