#pragma once
// 3D のモデルの中身 (Model.cpp・ModelGltf.cpp・ModelFbx.cpp だけが使う)
//
// 読むとき (glTF・FBX) に、ファイルの形から下の描きやすい形に直して、ライブラリのものは捨てる。
// 座標の向きと長さは glTF と同じ (y が上・z が手前・右手系。長さ 1 は 1 m)。FBX も読むときにこれに揃える。
// 描くときに画面の向き (y が下・z が奥) に直す (Model::Draw)。
#include "Sdl/Model.h"

namespace tmg {

class Model::Data {
public:
	using Vec2 = std::array<float, 2>;
	using Vec3 = std::array<float, 3>;
	using Vec4 = std::array<float, 4>;

	// 三角形の集まり 1 つ (材質が 1 つのもの)
	class Primitive {
	public:
		std::vector<Vec3> positions, normals;
		std::vector<Vec2> uvs;
		std::vector<Vec4> colors;                         // 頂点の色 (無ければ空)
		std::vector<std::array<std::uint16_t, 4>> joints; // ボーン (Skin::joints の番号。無ければ空)
		std::vector<Vec4> weights;
		std::vector<std::uint32_t> indices;               // 三角形 (3 つずつ)
		int material = -1;
	};

	class Material {
	public:
		enum class Alpha { Opaque, Mask, Blend };
		Vec4 color{ 1, 1, 1, 1 };
		Texture texture;    // 無ければ無効
		bool repeat = true; // uv を繰り返す
		Alpha alpha = Alpha::Opaque;
		bool hidden = false; // (マスクで、色の濃さがしきい値に届かない)
		bool doubleSided = false;
		bool unlit = false;

		// 画像 (RGBA) を texture にする。マスクなら、濃さが cutoff (0〜1。color の濃さを掛けた後の値) に届くかで、不透明か透明かに分ける
		void SetImage(std::vector<std::uint8_t> rgba, int width, int height, float cutoff);
	};

	class Node {
	public:
		std::string name;
		int parent = -1;
		int mesh = -1;
		int skin = -1;
		bool visible = false; // 場面に出る (描く)
		bool hasMatrix = false;
		Matrix4 matrix;
		Vec3 translation{ 0, 0, 0 };
		Vec4 rotation{ 0, 0, 0, 1 };
		Vec3 scale{ 1, 1, 1 };
	};

	class Skin {
	public:
		std::vector<int> joints;          // ノードの番号
		std::vector<Matrix4> inverseBind; // モデルの空間 → ボーンの空間
	};

	class Sampler {
	public:
		enum class Interpolation { Linear, Step, Cubic };
		Interpolation interpolation = Interpolation::Linear;
		std::vector<float> times;
		std::vector<float> values; // 時刻ごとに components 個 (3 次スプラインは、入る接線・値・出る接線の 3 組)
		int components = 3;
	};

	class Channel {
	public:
		enum class Path { Translation, Rotation, Scale };
		int node = -1;
		Path path = Path::Translation;
		int sampler = -1;
	};

	class Animation {
	public:
		std::vector<Sampler> samplers;
		std::vector<Channel> channels;
		float length = 0;
	};

	// 描くもの 1 つ (Model::Draw)
	class DrawItem {
	public:
		size_t first = 0, count = 0; // vertices の範囲
		const Primitive* primitive = nullptr;
		const Material* material = nullptr;
	};

	// path (UTF-8) のファイルを読んで、下のものを作る。読めなければ false (error に理由)
	bool LoadGltf(const std::string& path, std::string& error);
	bool LoadFbx(const std::string& path, std::string& error);

	// 画像のファイルの中身 (PNG・JPEG など) を RGBA にする。読めなければ false
	static bool DecodeImage(std::span<const unsigned char> bytes, std::vector<std::uint8_t>& rgba, int& width, int& height);
	// モデルのファイル (modelPath) のフォルダから relative の場所にある画像を読む。読めなければ false
	static bool ReadImageFile(const std::string& modelPath, const std::string& relative, std::vector<std::uint8_t>& rgba, int& width, int& height);

	std::vector<std::vector<Primitive>> meshes;
	std::vector<Material> materials;
	std::vector<Node> nodes;
	std::vector<int> order; // 親が先になる順のノード
	std::vector<Skin> skins;
	std::vector<Animation> animations;
	std::vector<std::string> animationNames; // (名前の無いものは空)
	std::vector<std::string> boneNames;      // ボーン (スキンが動かすノード) の名前
	// 描くたびに使う置き場
	std::vector<Vec3> translations, scales;
	std::vector<Vec4> rotations;
	std::vector<Matrix4> globals, joints;
	std::vector<gfx::MeshVertex> vertices;
	std::vector<DrawItem> items;

	// nodes の親子から order を作り、visible を決める (inScene[i] が true の、親の無いノードと、その子孫が場面に出る)
	void SortNodes(const std::vector<bool>& inScene);
};

} // namespace tmg
