// カスタムシェーダーのサンプル: 横に波打たせる
//   Lua:  load に  wave = { shader = "Shaders/wave" }
//         draw で  image:draw(x, y, { effects = { { "shader", shader = res.wave, params = { 8, 60, 1 }, padding = 8 } } })
//   params: 1 揺れ幅 (px)、2 波の長さ (px)、3 速さ (1 秒に流れる波の数)。padding は揺れ幅と同じにする (はみ出す分)
#include "tmg_effect.hlsli"

float4 effect(float2 uv) {
	const float amplitude = Param(0);
	const float wavelength = max(Param(1), 1.0);
	const float speed = Param(2);
	// (画面の位置で揺らすので、レイヤーの位置・大きさが変わっても波はつながる)
	const float y = ScreenPosition(uv).y;
	const float shift = sin((y / wavelength - Time * speed) * 6.2831853) * amplitude;
	return Source(uv - float2(shift * TexelSize.x, 0.0));
}
