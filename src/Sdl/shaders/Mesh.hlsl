// メッシュ (gfx::DrawMesh・3D の描画) の組み込みの頂点シェーダー。ピクセルシェーダーは Sprite.hlsl のものを使う (出力をそれに合わせる)。
// uniform は Graphics.cpp の MeshUniforms・スキンの tmg_mesh.hlsli の TmgMesh と同じ並び (行列は行ごと。点は右から掛ける)。
// 頂点の入力は TEXCOORD0..3 (SDL_GPU の location 0..3。Graphics.h の MeshVertex と同じ並び)。
//
// ビルド (DXC。compile_shaders.sh が MeshShaders.h を作る): dxc -T vs_6_0 -E main ...

[[vk::binding(0, 1)]]
cbuffer MeshUniforms : register(b0, space1) {
	row_major float4x4 Model;               // 頂点 → 画面の空間 (x 右・y 下・z 奥。px)
	row_major float4x4 View;                // 画面の空間 → カメラから見た空間
	row_major float4x4 Projection;          // → クリップ空間
	row_major float4x4 ModelViewProjection; // Projection × View × Model
	row_major float4x4 NormalMatrix;        // 法線を頂点 → 画面の空間へ (Model の逆の転置)
	float4 Tint;           // 明るさ (rgb) と濃さ (a)
	float4 AddColor;       // 加える色 (rgb)
	float4 LightDirection; // 光の進む向き (xyz。長さ 1) と、光を当てるか (w が 1)
	float4 LightColor;     // 光の色 (rgb) と環境光の割合 (a)
	float4 TargetSize;     // 描画先の大きさ (xy・px)・時刻 (z・秒)・遠近感なしのカメラなら 1 (w)
	float4 ClipAdjust;     // レイヤーの画像に付け替えたときの、クリップ空間の x・y の倍率 (xy) と足す値 (zw。w を掛けて足す)
	float4 Params[16];
};

struct Input {
	[[vk::location(0)]] float3 Position : TEXCOORD0;
	[[vk::location(1)]] float2 Uv : TEXCOORD1;
	[[vk::location(2)]] float4 Color : TEXCOORD2;
	[[vk::location(3)]] float3 Normal : TEXCOORD3;
};

struct Output {
	float4 Position : SV_Position;
	[[vk::location(0)]] float2 Uv : TEXCOORD0;
	[[vk::location(1)]] float4 Color : TEXCOORD1;
	[[vk::location(2)]] float4 Add : TEXCOORD2;
};

Output main(Input input) {
	Output output;
	const float4 p = mul(ModelViewProjection, float4(input.Position, 1.0));
	output.Position = float4(p.xy * ClipAdjust.xy + ClipAdjust.zw * p.w, p.zw);
	float4 color = input.Color * Tint;
	if (LightDirection.w > 0.5) {
		const float3 n = mul((float3x3)NormalMatrix, input.Normal);
		const float len = length(n);
		const float lambert = len > 0.0 ? saturate(dot(n / len, -LightDirection.xyz)) : 1.0;
		color.rgb *= LightColor.rgb * (LightColor.a + (1.0 - LightColor.a) * lambert);
	}
	output.Uv = input.Uv;
	output.Color = color;
	output.Add = float4(AddColor.rgb, 0.0);
	return output;
}
