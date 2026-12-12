// 頂点シェーダーのサンプル: 奥へ波打たせる (旗のように)
//   Lua:  load に  wave = { vertex_shader = "Shaders/mesh_wave" }
//         draw で  gfx.scene_3d({ light = true }, function() gfx.mesh{ xyz = …, indices = …, shader = res.wave, params = { 20, 120, 0.6 } } end)
//         (モデルにも: res.robot:draw(x, y, { scale = 200, shader = res.wave, params = { 20, 120, 0.6 } }))
//   params: 1 振れ幅 (px)、2 波の長さ (px)、3 速さ (1 秒に流れる波の数)。
//   画面の空間 (px) で揺らすので、メッシュ・モデルの大きさによらず同じ波になる。細かく分けたメッシュほど滑らかに曲がる
#include "tmg_mesh.hlsli"

TmgOutput vertex(TmgVertex v) {
	const float amplitude = Param(0);
	const float k = 6.2831853 / max(Param(1), 1.0);
	float3 p = TmgToScreen(v.position);
	const float phase = p.x * k - Time * Param(2) * 6.2831853;
	p.z += sin(phase) * amplitude;
	// 法線も、面の傾き (z を x で微分したもの) の分だけ傾ける
	float3 n = TmgNormal(v.normal);
	n = normalize(n + float3(cos(phase) * amplitude * k * -n.z, 0.0, 0.0));
	TmgOutput o;
	o.position = TmgProject(p);
	o.uv = v.uv;
	o.color = TmgShade(v.color, n);
	return o;
}
