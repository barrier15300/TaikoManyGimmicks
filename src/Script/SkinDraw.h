#pragma once
#include "Platform.h"
#include "Script/ScriptResources.h"
#include "Util/MathEx.h"
#include <span>

namespace tmg {

class ClickArea;
class SkinElements;

// 描き方 (Lua の { alpha = 128, scale = 2 } などや、WebAssembly の構造体を読んだもの)
class SkinDrawOptions {
public:
	enum class Align { Left, Center, Right };
	int frame = 0;
	int alpha = 255;
	double scaleX = 1, scaleY = 1;
	double angle = 0;                    // (度)
	double anchorX = 0.5, anchorY = 0.5; // 画像のどこを (x, y) に置くか (0〜1)
	std::optional<std::array<double, 4>> rect; // 画像の一部 (x, y, 幅, 高さ)
	std::optional<double> step;          // 数字の間隔 (px)
	double stretch = 0;                  // 数字を上へ伸ばす量 (高さの何倍か)
	std::optional<Align> align;
	std::optional<Color> color, edge;
	std::optional<Color> barline, branchBarline; // 小節線の色
	bool fill = true;
	double thickness = 1;
	std::optional<gfx::Blend> blend;  // 重ね方 (無ければ gfx.blend で決めたもの)
	std::vector<gfx::Effect> effects; // エフェクト (あれば、描いたものにかけてから重ねる。SkinDraw::ToEffect で作ったもの)
};

// エフェクト 1 つ (Lua の { "glow", strength = 2 } や、WebAssembly の tmg::Effect を読んだもの。省いた値は既定)
class SkinEffect {
public:
	// (並びは SkinDraw::EffectNames・tmg_skin.h の EffectKind と同じ)
	enum class Kind { Blur, Glow, Shadow, Outline, Color, Mono, Shader };
	Kind kind = Kind::Blur;
	std::optional<double> radius, strength, threshold, x, y, size, alpha, brightness, contrast, saturation, hue, padding;
	std::optional<Color> color;
	bool only = false;
	const ScriptShader* shader = nullptr;
	std::array<float, gfx::kEffectParams> params{};
	std::array<const ScriptImage*, gfx::kEffectImages> images{}; // シェーダーに渡す、ほかの画像
};

// 要素が開いているレイヤー・3D の場面・キャンバス (gfx.begin_layer・gfx.begin_3d・gfx.begin_canvas)
class SkinLayer {
public:
	enum class Kind { Layer, Scene3D, Canvas };
	Kind kind = Kind::Layer;
	// Layer・Scene3D: 閉じるときにかけるエフェクトと重ね方
	std::vector<gfx::Effect> effects;
	gfx::Blend blend = gfx::Blend::Normal;
	int alpha = 255;
	// Canvas: 描いているキャンバスと、開く前の描く設定 (壊すと戻る)
	const ScriptImage* canvas = nullptr;
	std::unique_ptr<gfx::StateScope> before;
};

// キャンバスの開き方 (gfx.begin_canvas)
class SkinCanvasMode {
public:
	bool keep = false;          // 前の絵を残したまま描き足す (でなければ、消してから描く)
	std::optional<double> fade; // 前の絵を、この秒数ごとに半分の濃さになるように薄めてから描き足す (書けば、keep は見ない)
};

// 3D の置き方 (Lua の x・y・z・rx・ry・rz・scale… や、WebAssembly の構造体を読んだもの。角度は度)
class SkinTransform {
public:
	double x = 0, y = 0, z = 0;
	double rx = 0, ry = 0, rz = 0;
	double scaleX = 1, scaleY = 1, scaleZ = 1;
	// 大きさ → x の軸の回転 → y → z → 位置 の順にかける行列
	Matrix4 Matrix() const;
	bool IsFinite() const;
};

// メッシュ (gfx.mesh) を読んだもの
class SkinMesh {
public:
	std::vector<gfx::MeshVertex> vertices;
	std::vector<std::uint32_t> indices; // (0 から。空なら頂点を 3 つずつ)
	bool hasNormals = false;            // (無ければ、奥行きのある (xyz の) メッシュは面の向きから作る)
	bool hasDepth = false;              // 頂点に z がある
	const ScriptImage* image = nullptr;
	int frame = 0;
	bool repeat = false;
	SkinTransform transform;
	const ScriptVertexShader* shader = nullptr;
	std::array<float, gfx::kEffectParams> params{};
	gfx::Mesh::Cull cull = gfx::Mesh::Cull::None;
	bool depth = true;      // 奥行きで前後を決める
	bool depthWrite = true; // 奥行きを残す
	bool lit = true;

	// 頂点を作る。positions は dimensions (2 か 3) 個ずつ、uvs は 2 個ずつ、normals は 3 個ずつ、colors (0xRRGGBB)・alphas (0〜255) は 1 個ずつ
	// (空なら無い。数は読む側が確かめたもの)。color: colors が無いときの色
	void SetVertices(int dimensions, std::span<const double> positions, std::span<const double> uvs, std::span<const double> normals,
		std::span<const double> colors, std::span<const double> alphas, Color color);
};

// 3D のモデルの描き方 (モデル:draw) を読んだもの
class SkinModelDraw {
public:
	SkinTransform transform;
	int animation = -1; // (0 から。-1 なら動かさない)
	double time = 0;
	bool loop = true;
	std::vector<std::pair<int, Model::Pose>> poses; // ノードの番号と姿勢 (角度はラジアン)
	const ScriptVertexShader* shader = nullptr;
	std::array<float, gfx::kEffectParams> params{};
	bool lit = true;
};

// このフレームに描く音符 1 つ (SkinDraw::NextNote。位置は画面の座標)
class ScriptNote {
public:
	char type = '0';
	double x = 0, y = 0, size = 1;
	std::optional<int> name;           // 音符の名前 (SeNotes の番号)
	std::optional<double> endX, endY;  // 連打 (5・6) の終わり
};

// スキンの要素が描く処理・読むもの (Lua (ScriptApi) と WebAssembly (WasmElement) で共通。引数を読んだ後のもの)。
// 描く関数は、要素の draw の中でだけ呼ぶ (呼ぶ側が SkinElements::IsDrawing で確かめる)
class SkinDraw {
public:
	SkinDraw() = delete;

	static inline constexpr double kMaxCoordinate = 1e6;  // これより大きい座標は描かない (画面のはるか外)
	static inline constexpr int kMaxSheet = 4096;         // 画像を分ける数の上限 (縦・横それぞれ)
	static inline constexpr int kMaxFontSize = 1024;
	static inline constexpr size_t kMaxClickAreas = 4096;
	static inline constexpr int kMaxBoxes = 201;          // 選曲画面で一度に並べる箱の数の上限
	static inline constexpr size_t kMaxEffects = 16;      // 1 つに並べるエフェクトの数の上限
	static inline constexpr int kMaxLayers = 32;          // 入れ子にできるレイヤーの数の上限
	static inline constexpr int kMaxCanvasSize = 4096;    // キャンバスの縦・横の大きさの上限 (px)
	static inline constexpr size_t kMaxMeshVertices = 1 << 20; // メッシュ 1 つの頂点の数の上限
	static inline constexpr size_t kMaxMeshIndices = 3 << 20;  // メッシュ 1 つの頂点の番号の数の上限

	// 座標など。数でない・無限大・大きすぎる値があれば false (描かない)
	static bool Finite(std::initializer_list<double> values);
	// 整数 (小数は切り捨て。範囲に収める。数でない値 (NaN) は最小)
	static int ToInt(double value, int low, int high);

	// ---- 読むもの (要素を読むときだけ) ----
	// relative: スキンのフォルダの中のパス。フォルダの外を指す・おかしな書き方なら nullptr。
	// 読めなければ空の画像 (描いても何も出ない) を返し、loaded を false にする
	static const ScriptImage* LoadImage(SkinElements& elements, std::string_view relative, int dx, int dy,
		std::optional<double> width, std::optional<double> height, bool& loaded);
	// file: フォントのファイル (空なら、名前のフォントか既定のフォント)。thick は 12 が標準 (半分にして使う)
	static const ScriptFont* LoadFont(SkinElements& elements, std::string_view file, const std::string& name,
		double size, double thick, double edge, double space, bool& loaded);
	// relative: スキンのフォルダの中のパス (拡張子 .hlsl・.spv・.dxil は省いてよい。GPU のドライバに合わせて .spv か .dxil を読む)。
	// フォルダの外を指す・おかしな書き方なら nullptr。読めなければ無効なもの (エフェクトをかけない) を返し、error に理由
	static const ScriptShader* LoadShader(SkinElements& elements, std::string_view relative, std::string& error);
	// 頂点シェーダー (メッシュ・3D のモデルに使う)。パスと返すものは LoadShader と同じ
	static const ScriptVertexShader* LoadVertexShader(SkinElements& elements, std::string_view relative, std::string& error);
	// 3D のモデル (.glb・.gltf・.vrm・.fbx)。フォルダの外を指す・おかしな書き方なら nullptr。読めなければ model が空のもの (描いても何も出ない。error に理由)
	static const ScriptModel* LoadModel(SkinElements& elements, std::string_view relative);
	// キャンバス (描いた絵をためておく画像)。width・height を省くと画面の大きさ。同じ名前なら、ほかの要素・画面が作ったものと同じもの。
	// 大きさがおかしい・同じ名前で大きさが違うなら nullptr (error に理由)
	static const ScriptImage* LoadCanvas(SkinElements& elements, const std::string& name, std::optional<double> width, std::optional<double> height, std::string& error);

	// ---- 重ね方・エフェクト ----
	// 重ね方の名前 ("normal"・"add"・"subtract"・"multiply"・"screen"・"lighten"・"darken"・"mask"・"erase")。番号は tmg_skin.h の Blend と同じ
	static std::span<const char* const> BlendNames();
	static gfx::Blend BlendAt(int index);
	// エフェクトの名前 (SkinEffect::Kind の順) と、種類ごとに書ける値の名前 (空白区切り)
	static std::span<const char* const> EffectNames();
	static std::string_view EffectKeys(SkinEffect::Kind kind);
	// 描くときのエフェクトにする (省いた値は既定にし、範囲に収める)。now: シェーダーに渡す時刻 (秒)
	static gfx::Effect ToEffect(const SkinEffect& effect, double now);

	// ---- 描く ----
	static void Image(const ScriptImage& image, double x, double y, const SkinDrawOptions& o);
	// 0〜9 のコマの画像で数を描く
	static void Number(const ScriptImage& image, double value, double x, double y, const SkinDrawOptions& o);
	// x, y は左上 (そろえが center・right なら、上の真ん中・右上)
	static void Text(const ScriptFont& font, const std::string& text, double x, double y, const SkinDrawOptions& o);
	static int TextWidth(const ScriptFont& font, const std::string& text);
	// 既定のフォント (16px)
	static void DefaultText(const std::string& text, double x, double y, Color color, int alpha);
	static void Rect(double x1, double y1, double x2, double y2, Color color, const SkinDrawOptions& o);
	static void Line(double x1, double y1, double x2, double y2, Color color, const SkinDrawOptions& o);
	static void Circle(double x, double y, double radius, Color color, const SkinDrawOptions& o);
	static void Bright(int r, int g, int b);
	static void AddColor(int r, int g, int b);
	static void Clip(double x1, double y1, double x2, double y2);
	static void ResetClip();
	// 以後の重ね方 (要素の draw の間。初めは "normal")
	static void SetBlend(gfx::Blend blend);
	// レイヤー (gfx.begin_layer・end_layer): 閉じるまでに描いたものに o.effects をかけて、o.blend (無ければ今の重ね方)・o.alpha で重ねる。
	// 入れ子が多すぎれば false。閉じるレイヤーが無ければ false
	static bool BeginLayer(SkinElements& elements, SkinDrawOptions o);
	// kind: 閉じるものの種類 (一番後に開いたものが違う種類なら、閉じずに false。省くとどれでも閉じる)
	static bool EndLayer(SkinElements& elements, std::optional<SkinLayer::Kind> kind = std::nullopt);
	// 3D の場面 (gfx.begin_3d・end_3d): 閉じるまでに描いたものを camera のカメラ・light の光で描き、o.effects をかけて o.blend・o.alpha で重ねる。
	// 入れ子が多すぎれば false
	static bool Begin3D(SkinElements& elements, gfx::Camera camera, const gfx::Light& light, SkinDrawOptions o);
	// キャンバス (gfx.begin_canvas・end_canvas): 閉じるまでに描いたものを、画面の代わりに canvas (LoadCanvas) に描く。座標はキャンバスの px で、
	// 描く設定は初めの状態から始まる (閉じると元に戻る)。描けなければ、理由の文を返す (描けたら nullopt)
	static std::optional<std::string> BeginCanvas(SkinElements& elements, const ScriptImage& canvas, const SkinCanvasMode& mode);
	// 今までに画面に描いたもの (開いているレイヤーは除く) を、canvas の大きさに伸び縮みさせて写す。写せなければ、理由の文を返す
	static std::optional<std::string> CopyScreen(SkinElements& elements, const ScriptImage& canvas);
	// メッシュ (3D の場面の中ならそのカメラで、外なら x・y がそのまま画素で)。頂点の数などは読む側が確かめたもの
	static void Mesh(SkinElements& elements, SkinMesh& mesh, const SkinDrawOptions& o);
	// 3D のモデル
	static void DrawModel(SkinElements& elements, const ScriptModel& model, const SkinModelDraw& d, const SkinDrawOptions& o);
	// このフレームの音符・小節線を全部描く (本体が速く描く)
	static void Notes(SkinElements& elements, const ScriptImage& image, const SkinDrawOptions& o);
	// 描く設定 (濃さ・明るさ・加える色・補間・描く範囲) を初めの状態にする
	static void ResetState();

	// ---- 読む ----
	// このフレームに描く音符を奥から順に: next 番目から探して、範囲の中の次の音符 (無ければ nullopt)。next は次に探す番号になる。
	// 連打は、頭から終わりまでのどこかが x の範囲に入るもの。小節線だけのものは除く
	static std::optional<ScriptNote> NextNote(const SkinElements& elements, size_t& next, double x1, double y1, double x2, double y2);
	// クリックできる範囲を足す (選曲画面・一時停止の画面。座標がおかしい・多すぎるものは足さない)
	static void AddClickArea(SkinElements& elements, const ClickArea& area);
	// 動きの緩急 (0〜1 を 0〜1 に)。mode・curve は EaseModeNames・EaseCurveNames の番号
	static double Ease(double rate, int mode, int curve);
	static std::span<const char* const> EaseModeNames();  // "in"・"out"・"inout"・"outin"
	static std::span<const char* const> EaseCurveNames(); // "linear"・"sine"・…
};

} // namespace tmg
