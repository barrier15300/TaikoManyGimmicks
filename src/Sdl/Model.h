#pragma once
// 3D のモデル。glTF 2.0 (.glb・.gltf と、glTF でできている .vrm) は third_party/cgltf.h で、FBX (.fbx) は third_party/ufbx で読む
//
// 読むもの: メッシュ (位置・法線・uv・頂点の色・三角形)、材質 (色・画像・透明の扱い・両面)、ノードの親子、スキン (ボーンとウェイト)、
// アニメーション (位置・回転・大きさ。線形・段階・3 次スプライン)。モーフ (シェイプキー)・カメラ・ライトは読まない。
// FBX は読むときに glTF と同じ向き・長さ (y が上・z が手前・長さ 1 が 1 m) に直す (ModelFbx.cpp)。
// 座標は glTF の向きを画面の向き (y が下・z が奥) に直す (x の軸で 180 度回す)。1 の長さを 1 px とする。
// ボーンで動かす (スキニング) のは CPU で、描くたびに行う。描くのは gfx::DrawMesh (3D の場面の中ならそのカメラで)。
#include "Sdl/Graphics.h"

#include <string_view>

namespace tmg {

class Model {
public:
	// ノード (ボーン) 1 つの姿勢の上書き (アニメーションの後に、そのノードの向きで掛ける)。
	// 角度はラジアンで、向きは画面と同じ (正面を向いたモデルの、軸が傾いていないボーンなら: rz の正で画面の時計回り)。
	// 位置のずれはモデルの長さ (モデル全体の大きさが 1 なら px)
	class Pose {
	public:
		float rx = 0, ry = 0, rz = 0;
		float x = 0, y = 0, z = 0;
		float scale = 1;
	};
	class DrawOptions {
	public:
		Matrix4 transform;   // モデルの全体に掛ける行列 (位置・回転・大きさ)
		int animation = -1;  // アニメーションの番号 (0 から。-1 なら動かさない)
		double time = 0;     // アニメーションの時刻 (秒)
		bool loop = true;    // 長さを超えたら初めに戻る (でなければ終わりで止まる)
		std::vector<std::pair<int, Pose>> poses; // ノードの番号と、その姿勢の上書き
		gfx::VertexShader shader;                // 頂点シェーダー (無効なら組み込みのもの)
		std::array<float, gfx::kEffectParams> params{};
		float shaderTime = 0;
		bool lit = true;     // 場面の光を当てる (材質が光を受けないもの (KHR_materials_unlit) を除く)
	};

	// path (UTF-8) のモデルを読む。読めなければ nullptr (error に理由)
	static std::shared_ptr<Model> Load(const std::string& path, std::string& error);

	// 今の描画の設定 (ブレンド・明るさなど) で描く。不透明な材質を先に、半透明の材質を後に描く
	void Draw(const DrawOptions& options);

	// アニメーションの名前 (名前の無いものは空)・長さ (秒)・名前からの番号 (無ければ -1)
	const std::vector<std::string>& Animations() const;
	double AnimationLength(int index) const;
	int FindAnimation(std::string_view name) const;
	// ノードの名前からの番号 (無ければ -1)・ノードの数。ボーン (スキンが動かすノード) の名前の並び
	int FindNode(std::string_view name) const;
	int NodeCount() const;
	const std::vector<std::string>& Bones() const;

	class Data;
	Model();
	~Model();
	Model(const Model&) = delete;
	Model& operator=(const Model&) = delete;

private:
	void DrawItems(const DrawOptions& options); // (Draw で作った頂点を描く)

	std::unique_ptr<Data> data_;
};

} // namespace tmg
