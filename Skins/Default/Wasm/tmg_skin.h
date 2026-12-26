// TaikoManyGimmicks のスキンの要素を C++ (WebAssembly) で書くためのヘッダー
//
// 書き方は SKIN_SCRIPT.md の「WebAssembly で書く」を見てください。要点:
//   - 要素 1 つは .wasm 1 つ。skinconfig.json の "elems" に Lua (.lua) と並べて書ける
//   - TMG_EXPORT_LOAD などで書いた関数を、本体が呼ぶ (load・start・update・hit・draw。書かないものは呼ばない)
//   - 画像・フォント・シェーダー・3D のモデルは tmg::load_image などで、TMG_EXPORT_LOAD の中で読む
//   - 描く関数は TMG_EXPORT_DRAW の中でだけ使える
//   - 本体の値は tmg::Value("combo") のように名前で探し (読み込みのときに 1 回)、毎フレーム .number() などで読む
//   - 時刻は tmg::now() (本体の時計) を使うと、録画の書き出しでも同じ絵になる。乱数は tmg::random() (譜面ごとに決まった並び)
//
// ビルド (WASI SDK の clang++。build.ps1・build.sh も見てください):
//   clang++ --target=wasm32-wasip1 -mexec-model=reactor -std=c++20 -O2 -fno-exceptions -fno-rtti -Wl,--strip-all -o element.wasm element.cpp
//   (-mexec-model=reactor: 読むときに本体が _initialize を呼び、C++ のグローバル変数を初期化する)
//   WASI は、害の無いものだけを本体が用意する: printf・std::cout など標準出力に書いたものは Skin.log へ、時計 (time・clock_gettime) は本体の時計、
//   乱数 (getentropy など) は tmg::random と同じ並び。ファイルは開けない (fopen などを使うと読めません)
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <string>
#include <string_view>

#define TMG_IMPORT(name) __attribute__((import_module("tmg"), import_name(#name)))

extern "C" {
// ---- 読むもの (TMG_EXPORT_LOAD の中だけ) ----
TMG_IMPORT(tmg_load_image) int32_t tmg_load_image(const char* path, int32_t path_size, int32_t dx, int32_t dy, double width, double height);
TMG_IMPORT(tmg_load_canvas) int32_t tmg_load_canvas(const char* name, int32_t name_size, int32_t width, int32_t height);
TMG_IMPORT(tmg_load_font) int32_t tmg_load_font(const char* file, int32_t file_size, const char* name, int32_t name_size,
	double size, double thick, double edge, double space);
TMG_IMPORT(tmg_image_width) double tmg_image_width(int32_t image);
TMG_IMPORT(tmg_image_height) double tmg_image_height(int32_t image);
TMG_IMPORT(tmg_image_frames) int32_t tmg_image_frames(int32_t image);
TMG_IMPORT(tmg_font_size) int32_t tmg_font_size(int32_t font);
TMG_IMPORT(tmg_load_shader) int32_t tmg_load_shader(const char* path, int32_t path_size);
TMG_IMPORT(tmg_load_vertex_shader) int32_t tmg_load_vertex_shader(const char* path, int32_t path_size);
TMG_IMPORT(tmg_shader_valid) int32_t tmg_shader_valid(int32_t shader);
TMG_IMPORT(tmg_vertex_shader_valid) int32_t tmg_vertex_shader_valid(int32_t shader);
TMG_IMPORT(tmg_load_model) int32_t tmg_load_model(const char* path, int32_t path_size);
TMG_IMPORT(tmg_model_count) int32_t tmg_model_count(int32_t model, int32_t which);
TMG_IMPORT(tmg_model_name) int32_t tmg_model_name(int32_t model, int32_t which, int32_t index, char* buffer, int32_t capacity);
TMG_IMPORT(tmg_model_animation) int32_t tmg_model_animation(int32_t model, const char* name, int32_t size);
TMG_IMPORT(tmg_model_node) int32_t tmg_model_node(int32_t model, const char* name, int32_t size);
TMG_IMPORT(tmg_model_length) double tmg_model_length(int32_t model, int32_t animation);
TMG_IMPORT(tmg_load_sound) int32_t tmg_load_sound(const char* path, int32_t path_size, int32_t voices);
// ---- 音 (読んだ後ならいつでも) ----
TMG_IMPORT(tmg_sound_play) void tmg_sound_play(int32_t sound, double volume, double speed, int32_t loop);
TMG_IMPORT(tmg_sound_stop) void tmg_sound_stop(int32_t sound);
TMG_IMPORT(tmg_sound_playing) int32_t tmg_sound_playing(int32_t sound);
TMG_IMPORT(tmg_sound_length) double tmg_sound_length(int32_t sound);
// ---- 描く (TMG_EXPORT_DRAW の中だけ) ----
TMG_IMPORT(tmg_image_draw) void tmg_image_draw(int32_t image, double x, double y, int32_t frame);
TMG_IMPORT(tmg_image_draw_ex) void tmg_image_draw_ex(int32_t image, double x, double y, const void* params, int32_t size);
TMG_IMPORT(tmg_image_number) void tmg_image_number(int32_t image, double value, double x, double y, const void* params, int32_t size);
TMG_IMPORT(tmg_font_draw) void tmg_font_draw(int32_t font, const char* text, int32_t size, double x, double y,
	int32_t color, int32_t edge, int32_t align, int32_t alpha);
TMG_IMPORT(tmg_font_width) int32_t tmg_font_width(int32_t font, const char* text, int32_t size);
TMG_IMPORT(tmg_text) void tmg_text(const char* text, int32_t size, double x, double y, int32_t color, int32_t alpha);
TMG_IMPORT(tmg_rect) void tmg_rect(double x1, double y1, double x2, double y2, int32_t color, int32_t alpha, int32_t fill);
TMG_IMPORT(tmg_line) void tmg_line(double x1, double y1, double x2, double y2, int32_t color, int32_t alpha, double thickness);
TMG_IMPORT(tmg_circle) void tmg_circle(double x, double y, double radius, int32_t color, int32_t alpha, int32_t fill, double thickness);
TMG_IMPORT(tmg_bright) void tmg_bright(int32_t r, int32_t g, int32_t b);
TMG_IMPORT(tmg_add_color) void tmg_add_color(int32_t r, int32_t g, int32_t b);
TMG_IMPORT(tmg_clip) void tmg_clip(double x1, double y1, double x2, double y2);
TMG_IMPORT(tmg_clip_reset) void tmg_clip_reset();
TMG_IMPORT(tmg_draw_notes) void tmg_draw_notes(int32_t image, int32_t barline, int32_t branch_barline);
TMG_IMPORT(tmg_clickable) void tmg_clickable(double x1, double y1, double x2, double y2, int32_t kind, int32_t value);
TMG_IMPORT(tmg_blend) void tmg_blend(int32_t blend);
TMG_IMPORT(tmg_layer_begin) void tmg_layer_begin(const void* effects, int32_t count, int32_t effect_size, int32_t blend, int32_t alpha);
TMG_IMPORT(tmg_layer_end) void tmg_layer_end();
TMG_IMPORT(tmg_canvas_begin) void tmg_canvas_begin(int32_t canvas, int32_t keep, double fade);
TMG_IMPORT(tmg_canvas_end) void tmg_canvas_end();
TMG_IMPORT(tmg_copy_screen) void tmg_copy_screen(int32_t canvas);
TMG_IMPORT(tmg_mesh) void tmg_mesh(const void* mesh, int32_t size);
TMG_IMPORT(tmg_model_draw) void tmg_model_draw(int32_t model, const void* params, int32_t size);
TMG_IMPORT(tmg_begin_3d) void tmg_begin_3d(const void* camera, int32_t camera_size, const void* effects, int32_t count, int32_t effect_size, int32_t blend, int32_t alpha);
TMG_IMPORT(tmg_end_3d) void tmg_end_3d();
// ---- 読む ----
TMG_IMPORT(tmg_notes_from) int32_t tmg_notes_from(int32_t from, double x1, double y1, double x2, double y2, void* out, int32_t size);
TMG_IMPORT(tmg_box) int32_t tmg_box(int32_t index, void* out, int32_t size);
TMG_IMPORT(tmg_box_text) int32_t tmg_box_text(int32_t index, int32_t which, char* buffer, int32_t capacity);
TMG_IMPORT(tmg_value) int32_t tmg_value(const char* name, int32_t size);
TMG_IMPORT(tmg_value_kind) int32_t tmg_value_kind(int32_t id);
TMG_IMPORT(tmg_value_number) double tmg_value_number(int32_t id);
TMG_IMPORT(tmg_value_string) int32_t tmg_value_string(int32_t id, char* buffer, int32_t capacity);
TMG_IMPORT(tmg_value_field) double tmg_value_field(int32_t id, const char* key, int32_t size);
TMG_IMPORT(tmg_value_item) int32_t tmg_value_item(int32_t id, int32_t index, char* buffer, int32_t capacity);
TMG_IMPORT(tmg_setting_kind) int32_t tmg_setting_kind(const char* name, int32_t size);
TMG_IMPORT(tmg_setting_number) double tmg_setting_number(const char* name, int32_t size);
TMG_IMPORT(tmg_setting_string) int32_t tmg_setting_string(const char* name, int32_t size, char* buffer, int32_t capacity);
TMG_IMPORT(tmg_ease) double tmg_ease(double rate, int32_t mode, int32_t curve);
TMG_IMPORT(tmg_random) double tmg_random();
TMG_IMPORT(tmg_print) void tmg_print(const char* text, int32_t size);
TMG_IMPORT(tmg_set_mouse) int32_t tmg_set_mouse(double x, double y);
TMG_IMPORT(tmg_hide_cursor) void tmg_hide_cursor();
// キー・マウスのボタン (what: 0 押しているか・1 このフレームで押したか・2 離したか)
TMG_IMPORT(tmg_key) int32_t tmg_key(const char* name, int32_t size, int32_t what);
TMG_IMPORT(tmg_mouse) int32_t tmg_mouse(int32_t button, int32_t what);
}

// 本体が呼ぶ関数を書く (例: TMG_EXPORT_DRAW() { … })
#define TMG_EXPORT(name) extern "C" __attribute__((export_name(#name)))
#define TMG_EXPORT_LOAD() TMG_EXPORT(tmg_load) void tmg_load()
#define TMG_EXPORT_START() TMG_EXPORT(tmg_start) void tmg_start()
#define TMG_EXPORT_UPDATE(delta) TMG_EXPORT(tmg_update) void tmg_update(double delta)
// judge: tmg::Judge の値。type: 叩いた音符の種類 ('1' など)。score: 足した点。time: 叩いた時刻 (演奏の時計)
#define TMG_EXPORT_HIT(judge, type, score, time) TMG_EXPORT(tmg_hit) void tmg_hit(int32_t judge, int32_t type, int32_t score, double time)
#define TMG_EXPORT_DRAW() TMG_EXPORT(tmg_draw) void tmg_draw()

namespace tmg {

inline constexpr double kNone = std::numeric_limits<double>::quiet_NaN();

// 叩いた結果 (TMG_EXPORT_HIT の judge)
enum Judge : int32_t { Good = 0, Ok = 1, Bad = 2, Roll = 3 };
// そろえ
enum Align : int32_t { AlignDefault = -1, AlignLeft = 0, AlignCenter = 1, AlignRight = 2 };
// 動きの緩急 (ease)
enum EaseMode : int32_t { In = 0, Out = 1, InOut = 2, OutIn = 3 };
enum EaseCurve : int32_t { Linear = 0, Sine, Quad, Cubic, Quart, Quint, Expo, Circ, Back, Elastic, Bounce };
// クリックできる範囲 (clickable)
enum ClickKind : int32_t { ClickBox = 0, ClickCourse = 1, ClickBack = 2, ClickPause = 3 };

// 色 (0xRRGGBB)
constexpr int32_t rgb(int r, int g, int b) { return ((r & 255) << 16) | ((g & 255) << 8) | (b & 255); }

namespace detail {
// 本体から文を受け取る (read(buffer, capacity) は全体のバイト数を返す関数。負なら無い (空の文))
template<class Read>
std::string read_text(Read read) {
	char buffer[256];
	const int32_t size = read(buffer, (int32_t)sizeof(buffer));
	if (size < 0) { return {}; }
	if (size <= (int32_t)sizeof(buffer)) { return std::string(buffer, (size_t)size); }
	std::string text((size_t)size, '\0');
	read(text.data(), size);
	return text;
}
} // namespace detail

// 画像:draw の描き方 (Lua の { alpha = 128, scale = 2, … } と同じ)
struct DrawParams {
	int32_t frame = 0;
	int32_t alpha = 255;
	double scale_x = 1, scale_y = 1;
	double angle = 0;                   // (度)
	double anchor_x = 0.5, anchor_y = 0.5;
	int32_t has_rect = 0;               // 1 なら rect (画像の一部: x, y, 幅, 高さ) を描く
	int32_t reserved = 0;
	double rect[4] = { 0, 0, 0, 0 };
};
static_assert(sizeof(DrawParams) == 88 && offsetof(DrawParams, scale_x) == 8 && offsetof(DrawParams, has_rect) == 48 && offsetof(DrawParams, rect) == 56);

// 画像:number の描き方
struct NumberParams {
	double step = kNone;      // 数字の間隔 (px。kNone なら画像の幅)
	double stretch = 0;       // 上へ伸ばす量 (高さの何倍か)
	double scale_x = 1, scale_y = 1;
	int32_t align = AlignDefault; // (既定は右そろえ)
	int32_t alpha = 255;
};
static_assert(sizeof(NumberParams) == 40 && offsetof(NumberParams, align) == 32);

// このフレームに描く音符 1 つ (notes)
struct Note {
	double x, y, size;
	double end_x, end_y; // 連打 (5・6) の終わり (ほかは kNone)
	int32_t type;        // '1' など
	int32_t name;        // 音符の名前 (SeNotes の番号。無ければ -1)
};
static_assert(sizeof(Note) == 48 && offsetof(Note, type) == 40);

// 選曲画面の箱 1 つ (box)
struct BoxInfo {
	int32_t offset;   // 選んでいる箱からいくつ離れているか
	int32_t flags;    // 1 ジャンル・2 開いている (ジャンル)・4 曲
	double position;  // 今の位置 (選んでいる箱が 0。動いている間は小数)
	double bpm;
	int32_t r, g, b;  // 箱の色に足す値
	int32_t levels[5]; // コースごとの★ (easy・normal・hard・oni・edit。無ければ -1)
	bool genre() const { return (flags & 1) != 0; }
	bool open() const { return (flags & 2) != 0; }
	bool song() const { return (flags & 4) != 0; }
};
static_assert(sizeof(BoxInfo) == 56 && offsetof(BoxInfo, levels) == 36);

// 重ね方 (blend・Layer。Lua の "normal"・"add"・… と同じ)
enum Blend : int32_t { BlendDefault = -1, BlendNormal = 0, BlendAdd, BlendSubtract, BlendMultiply, BlendScreen, BlendLighten, BlendDarken, BlendMask, BlendErase };
// エフェクトの種類 (Lua の "blur"・"glow"・… と同じ)
enum EffectKind : int32_t { EffectBlur = 0, EffectGlow, EffectShadow, EffectOutline, EffectColor, EffectMono, EffectShader };

// エフェクト 1 つ (Layer)。下の blur・glow などで作る。v の意味は種類ごと (kNone は既定。SKIN_SCRIPT.md の「エフェクト」の値と同じ):
//   EffectBlur: radius / EffectGlow: strength radius threshold / EffectShadow: x y radius alpha / EffectOutline: size radius alpha
//   EffectColor: brightness contrast saturation hue / EffectMono: strength / EffectShader: (shader・padding・params・images を使う)
struct Effect {
	int32_t kind = EffectBlur;
	int32_t color = -1;   // 色 (0xRRGGBB。-1 は既定)。glow の光の色・shadow・outline・mono の色
	int32_t shader = -1;  // EffectShader: load_shader で読んだもの
	int32_t flags = 0;    // 1: glow の only (光だけ)
	double v[4] = { kNone, kNone, kNone, kNone };
	double padding = kNone; // EffectShader: 絵が広がる幅 (px)
	float params[16] = {};  // EffectShader: シェーダーに渡す値 (Params[0].x から順に)
	int32_t images[3] = { -1, -1, -1 }; // EffectShader: シェーダーに渡す、ほかの画像 (Image::handle()。-1 は無し。シェーダーの Image1〜Image3)
	int32_t reserved = 0;
};
static_assert(sizeof(Effect) == 136 && offsetof(Effect, v) == 16 && offsetof(Effect, padding) == 48 && offsetof(Effect, params) == 56 && offsetof(Effect, images) == 120);

// ---- 3D (SKIN_SCRIPT.md の「3D」。座標は画面と同じく x が右・y が下 (px) で、z は奥 (画面の向こうが正)) ----

// 位置・回転・大きさ (Mesh・ModelParams。Lua の x・y・z・rx・ry・rz・scale_x・scale_y・scale_z と同じ)。
// 大きさ → x の軸の回転 → y → z → 位置 の順にかける。角度は度 (rz の正で画面の時計回り・rx の正で上が手前・ry の正で右が手前)
struct Transform {
	double x = 0, y = 0, z = 0;
	double rx = 0, ry = 0, rz = 0;
	double scale_x = 1, scale_y = 1, scale_z = 1;
	// 3 つの向きの大きさにまとめて掛ける (Lua の scale)
	Transform& scale(double s) {
		scale_x *= s;
		scale_y *= s;
		scale_z *= s;
		return *this;
	}
};
static_assert(sizeof(Transform) == 72);

// 面のどちらを描かないか (Mesh の cull。Lua の "none"・"back"・"front")。表は、画面で反時計回りに頂点が並ぶ面
enum Cull : int32_t { CullNone = 0, CullBack = 1, CullFront = 2 };
// Mesh・ModelParams の flags (組み合わせるときは |)
enum Flags3D : int32_t {
	FlagRepeat = 1,       // Mesh: 画像を繰り返して貼る (uv が 0〜1 の外でも)
	FlagNoDepth = 2,      // Mesh: 奥行きで前後を決めない (描いた順に重ねる)
	FlagNoDepthWrite = 4, // Mesh: 奥行きを残さない (後に描くものを隠さない)
	FlagUnlit = 8,        // 場面の光を当てない
	FlagNoLoop = 16,      // ModelParams: アニメーションの長さを超えたら終わりで止める (でなければ初めに戻る)
};

// メッシュ (tmg::mesh。Lua の gfx.mesh と同じ)。並びは呼んでいる間だけ読む (本体が写す)
struct Mesh {
	const float* positions = nullptr;  // 頂点の位置 (dimensions 個ずつ)
	int32_t dimensions = 2;            // 2 (x, y) か 3 (x, y, z)
	int32_t vertex_count = 0;
	const float* uv = nullptr;         // 頂点ごとに u, v (画像の中の位置。左上 (0, 0)・右下 (1, 1))。nullptr なら無い
	const float* normals = nullptr;    // 頂点ごとに法線 x, y, z。nullptr なら、z のあるメッシュは面の向きから作る
	const int32_t* colors = nullptr;   // 頂点ごとの色 (0xRRGGBB)。nullptr なら color
	const uint8_t* alphas = nullptr;   // 頂点ごとの濃さ (0〜255)。nullptr なら 255
	const uint32_t* indices = nullptr; // 三角形ごとに頂点の番号 3 つ (0 から)。nullptr なら頂点を 3 つずつ
	int32_t index_count = 0;
	int32_t color = -1;                // 頂点の色が無いときの色 (-1 は白)
	int32_t image = -1;                // 貼る画像 (Image::handle()。-1 は無し)
	int32_t frame = 0;                 // 画像のコマ
	int32_t shader = -1;               // 頂点シェーダー (VertexShader::handle()。-1 は組み込みのもの)
	int32_t cull = CullNone;
	int32_t flags = 0;                 // FlagRepeat・FlagNoDepth・FlagNoDepthWrite・FlagUnlit
	int32_t alpha = 255;
	Transform transform;
	float params[16] = {};             // 頂点シェーダーに渡す値 (Param(0) から)
};
static_assert(sizeof(Mesh) == 200 && offsetof(Mesh, color) == 36 && offsetof(Mesh, transform) == 64 && offsetof(Mesh, params) == 136);

// ボーン (ノード) 1 つの姿勢の上書き (ModelParams の poses。Lua の pose と同じ。アニメーションの後に、そのノードの向きで掛ける)
struct Pose {
	int32_t node = -1;    // Model::node("名前") の番号
	int32_t reserved = 0;
	double rx = 0, ry = 0, rz = 0; // (度)
	double x = 0, y = 0, z = 0;    // 位置のずれ (モデルの長さ。scale が 1 なら px)
	double scale = 1;
};
static_assert(sizeof(Pose) == 64 && offsetof(Pose, rx) == 8);

// Model::draw の描き方 (Lua の { animation = …, time = …, pose = …, … } と同じ)
struct ModelParams {
	Transform transform;    // (draw(x, y, …) では x・y を渡した値にする)
	int32_t animation = -1; // アニメーションの番号 (0 から。Model::animation("名前")。-1 は動かさない)
	int32_t flags = 0;      // FlagNoLoop・FlagUnlit
	double time = 0;        // アニメーションの時刻 (秒)
	int32_t shader = -1;    // 頂点シェーダー (VertexShader::handle()。-1 は組み込みのもの)
	int32_t alpha = 255;
	const Pose* poses = nullptr; // 姿勢の上書き (pose_count 個)
	int32_t pose_count = 0;
	int32_t pose_size = (int32_t)sizeof(Pose);
	int32_t reserved = 0;
	float params[16] = {};  // 頂点シェーダーに渡す値
};
static_assert(sizeof(ModelParams) == 176 && offsetof(ModelParams, time) == 80 && offsetof(ModelParams, poses) == 96 && offsetof(ModelParams, params) == 112);

// 3D の場面のカメラと光 (Scene3D。Lua の gfx.begin_3d の値と同じ。kNone は既定)
struct Camera {
	double x = kNone, y = kNone, z = kNone;                // カメラの位置 (既定は画面の真ん中の手前。z = 0 の面が画面と同じ大きさに見える)
	double look_x = kNone, look_y = kNone, look_z = kNone; // 見る点 (既定は画面の真ん中の z = 0)
	double fov = kNone;                                    // 縦の画角 (度。既定 45)
	double near = kNone, far = kNone;                      // 描く奥行きの範囲 (既定 10〜100000)
	double roll = kNone;                                   // カメラを傾ける角度 (度)
	int32_t ortho = 0;                                     // 1: 遠近感なし
	int32_t light = 0;                                     // 1: 光を当てる
	double light_x = kNone, light_y = kNone, light_z = kNone; // 光の進む向き (既定 1, 1, 2: 右下の奥へ)
	int32_t light_color = -1;                              // 光の色 (-1 は白)
	int32_t reserved = 0;
	double ambient = kNone;                                // 光の当たらない面の明るさ (0〜1。既定 0.5)
};
static_assert(sizeof(Camera) == 128 && offsetof(Camera, ortho) == 80 && offsetof(Camera, light_x) == 88 && offsetof(Camera, ambient) == 120);

// ---- 読むもの ----

// 画像 (load_image で読んだもの)
class Image {
public:
	Image() = default;
	explicit Image(int32_t handle) : handle_(handle) {}
	bool valid() const { return handle_ >= 0 && tmg_image_frames(handle_) > 0; } // 読めたか
	double width() const { return tmg_image_width(handle_); }
	double height() const { return tmg_image_height(handle_); }
	int frames() const { return tmg_image_frames(handle_); }
	void draw(double x, double y, int frame = 0) const { tmg_image_draw(handle_, x, y, frame); }
	void draw(double x, double y, const DrawParams& params) const { tmg_image_draw_ex(handle_, x, y, &params, (int32_t)sizeof(params)); }
	// 0〜9 のコマの画像で数を描く
	void number(double value, double x, double y, const NumberParams& params = {}) const {
		tmg_image_number(handle_, value, x, y, &params, (int32_t)sizeof(params));
	}
	// このフレームの音符・小節線を全部描く (本体が速く描く。barline: 小節線の色 (-1 は既定))
	void draw_notes(int32_t barline = -1, int32_t branch_barline = -1) const { tmg_draw_notes(handle_, barline, branch_barline); }
	int32_t handle() const { return handle_; }

private:
	int32_t handle_ = -1;
};

// キャンバス (描いた絵をためておく画像。load_canvas で作ったもの)。画面に描くときは画像と同じ (draw など)。描き込むのは DrawTo
class Canvas : public Image {
public:
	using Image::Image;
};

// フォント (load_font で読んだもの)
class Font {
public:
	Font() = default;
	explicit Font(int32_t handle) : handle_(handle) {}
	bool valid() const { return handle_ >= 0; }
	int size() const { return tmg_font_size(handle_); }
	// x, y は左上 (そろえが center・right なら、上の真ん中・右上)。color・edge: -1 は白・黒
	void draw(std::string_view text, double x, double y, int32_t color = -1, int32_t edge = -1, Align align = AlignDefault, int alpha = 255) const {
		tmg_font_draw(handle_, text.data(), (int32_t)text.size(), x, y, color, edge, align, alpha);
	}
	int width(std::string_view text) const { return tmg_font_width(handle_, text.data(), (int32_t)text.size()); }

private:
	int32_t handle_ = -1;
};

// 画像を読む (スキンのフォルダの中のパス。dx・dy: 横・縦に分ける数。width・height: 1 コマを描く大きさ (kNone は画像のまま))
inline Image load_image(std::string_view path, int dx = 1, int dy = 1, double width = kNone, double height = kNone) {
	return Image(tmg_load_image(path.data(), (int32_t)path.size(), dx, dy, width, height));
}
// キャンバスを作る (透明から始まる。width・height: 大きさ (px。4096 まで。0 は画面の大きさ)。同じ名前なら、ほかの要素・画面が作ったものと同じもの)
inline Canvas load_canvas(std::string_view name, int width = 0, int height = 0) {
	return Canvas(tmg_load_canvas(name.data(), (int32_t)name.size(), width, height));
}
// フォントを読む (file: スキンのフォルダの中のフォントのファイル (空なら name のフォント)。kNone は既定 (size 16・thick 12・edge 0・space 0))
inline Font load_font(std::string_view file, std::string_view name, double size = 16, double thick = kNone, double edge = kNone, double space = kNone) {
	return Font(tmg_load_font(file.data(), (int32_t)file.size(), name.data(), (int32_t)name.size(), size, thick, edge, space));
}

// カスタムシェーダー (load_shader で読んだもの)
class Shader {
public:
	Shader() = default;
	explicit Shader(int32_t handle) : handle_(handle) {}
	bool valid() const { return handle_ >= 0 && tmg_shader_valid(handle_) != 0; } // 読めたか
	int32_t handle() const { return handle_; }

private:
	int32_t handle_ = -1;
};
// カスタムシェーダーを読む (スキンのフォルダの中のパス。拡張子は省く。GPU に合わせて .spv か .dxil を読む)
inline Shader load_shader(std::string_view path) { return Shader(tmg_load_shader(path.data(), (int32_t)path.size())); }

// 頂点シェーダー (load_vertex_shader で読んだもの。Mesh・ModelParams の shader に handle() を渡す)
class VertexShader {
public:
	VertexShader() = default;
	explicit VertexShader(int32_t handle) : handle_(handle) {}
	bool valid() const { return handle_ >= 0 && tmg_vertex_shader_valid(handle_) != 0; } // 読めたか
	int32_t handle() const { return handle_; }

private:
	int32_t handle_ = -1;
};
// 頂点シェーダーを読む (パスは load_shader と同じ。tmg_mesh.hlsli を #include した HLSL)
inline VertexShader load_vertex_shader(std::string_view path) { return VertexShader(tmg_load_vertex_shader(path.data(), (int32_t)path.size())); }

// 3D のモデル (load_model で読んだもの。.glb・.gltf・.vrm・.fbx)
class Model {
public:
	Model() = default;
	explicit Model(int32_t handle) : handle_(handle) {}
	// 読めたか
	bool valid() const { return handle_ >= 0 && tmg_model_count(handle_, 0) >= 0; }
	// アニメーションの数・名前 (index は 0 から)・名前からの番号 (無ければ -1)・長さ (秒)
	int animation_count() const { return count(0); }
	std::string animation_name(int index) const { return name(0, index); }
	int animation(std::string_view name) const { return tmg_model_animation(handle_, name.data(), (int32_t)name.size()); }
	double length(int animation = 0) const { return tmg_model_length(handle_, animation); }
	// ボーン (スキンが動かすノード) の数・名前
	int bone_count() const { return count(1); }
	std::string bone_name(int index) const { return name(1, index); }
	// ノード (ボーン) の名前からの番号 (Pose の node。無ければ -1)
	int node(std::string_view name) const { return tmg_model_node(handle_, name.data(), (int32_t)name.size()); }
	// (x, y) に描く (3D の場面 (Scene3D) の中ならそのカメラで。1 の長さが 1 px。大きさは params.transform.scale(…) で)
	void draw(double x, double y, ModelParams params = {}) const {
		params.transform.x = x;
		params.transform.y = y;
		tmg_model_draw(handle_, &params, (int32_t)sizeof(params));
	}
	int32_t handle() const { return handle_; }

private:
	int count(int32_t which) const {
		const int32_t n = tmg_model_count(handle_, which);
		return n > 0 ? n : 0;
	}
	std::string name(int32_t which, int index) const {
		return detail::read_text([&](char* buffer, int32_t capacity) { return tmg_model_name(handle_, which, index, buffer, capacity); });
	}
	int32_t handle_ = -1;
};
// 3D のモデルを読む (スキンのフォルダの中のパス)
inline Model load_model(std::string_view path) { return Model(tmg_load_model(path.data(), (int32_t)path.size())); }

// 音 (load_sound で読んだもの。.wav・.ogg・.mp3・.flac。Lua の res.音:play と同じ)
class Sound {
public:
	Sound() = default;
	explicit Sound(int32_t handle) : handle_(handle) {}
	int32_t handle() const { return handle_; }
	bool valid() const { return handle_ >= 0 && tmg_sound_playing(handle_) >= 0; }
	// 最初から鳴らす。volume: 0〜1 (設定の効果音の音量に掛ける)。speed: 速さの倍率。loop: 終わったら初めに戻る
	void play(double volume = 1, double speed = 1, bool loop = false) const { tmg_sound_play(handle_, volume, speed, loop ? 1 : 0); }
	// 鳴っている声を全部止める
	void stop() const { tmg_sound_stop(handle_); }
	bool playing() const { return tmg_sound_playing(handle_) > 0; }
	double length() const { return tmg_sound_length(handle_); } // 長さ (秒)

private:
	int32_t handle_ = -1;
};
// voices: 同時に鳴らせる数 (1〜32。超えたら、いちばん古い声を止めて鳴らす)
inline Sound load_sound(std::string_view path, int voices = 1) { return Sound(tmg_load_sound(path.data(), (int32_t)path.size(), voices)); }

// ---- エフェクト (Layer に渡す。省いた値 (kNone・-1) は既定) ----

inline Effect make_effect(EffectKind kind, double a = kNone, double b = kNone, double c = kNone, double d = kNone, int32_t color = -1) {
	Effect e;
	e.kind = kind;
	e.v[0] = a;
	e.v[1] = b;
	e.v[2] = c;
	e.v[3] = d;
	e.color = color;
	return e;
}
// ぼかし
inline Effect blur(double radius = kNone) { return make_effect(EffectBlur, radius); }
// 発光 (color: 光の色 (-1 は元の色)。only: 光だけにする)
inline Effect glow(double strength = kNone, double radius = kNone, double threshold = kNone, int32_t color = -1, bool only = false) {
	Effect e = make_effect(EffectGlow, strength, radius, threshold, kNone, color);
	e.flags = only ? 1 : 0;
	return e;
}
// 影 (alpha: 濃さ 0〜255)
inline Effect shadow(double x = kNone, double y = kNone, double radius = kNone, int32_t color = -1, double alpha = kNone) {
	return make_effect(EffectShadow, x, y, radius, alpha, color);
}
// 縁取り (alpha: 濃さ 0〜255)
inline Effect outline(double size = kNone, double radius = kNone, int32_t color = -1, double alpha = kNone) {
	return make_effect(EffectOutline, size, radius, alpha, kNone, color);
}
// 色調補正 (brightness・contrast・saturation: 1 でそのまま。hue: 色相を回す角度 (度))
inline Effect color_adjust(double brightness = kNone, double contrast = kNone, double saturation = kNone, double hue = kNone) {
	return make_effect(EffectColor, brightness, contrast, saturation, hue);
}
// 単色化 (strength: 0〜1)
inline Effect mono(int32_t color = -1, double strength = kNone) { return make_effect(EffectMono, strength, kNone, kNone, kNone, color); }
// カスタムシェーダー (params: シェーダーに渡す値 (16 個まで。Lua からは 64 個まで渡せるが、ここでは形を変えないため 16 個)。padding: 絵が広がる幅 (px)。
// images: シェーダーに渡す、ほかの画像・キャンバス (3 枚まで))
inline Effect shader_effect(const Shader& shader, std::initializer_list<float> params = {}, double padding = kNone, std::initializer_list<Image> images = {}) {
	Effect e;
	e.kind = EffectShader;
	e.shader = shader.handle();
	e.padding = padding;
	int i = 0;
	for (float value : params) {
		if (i < 16) { e.params[i++] = value; }
	}
	i = 0;
	for (const Image& image : images) {
		if (i < 3) { e.images[i++] = image.handle(); }
	}
	return e;
}

// ---- 描く ----

inline void text(std::string_view text, double x, double y, int32_t color = -1, int alpha = 255) { tmg_text(text.data(), (int32_t)text.size(), x, y, color, alpha); }
inline void rect(double x1, double y1, double x2, double y2, int32_t color, int alpha = 255, bool fill = true) { tmg_rect(x1, y1, x2, y2, color, alpha, fill ? 1 : 0); }
inline void line(double x1, double y1, double x2, double y2, int32_t color, int alpha = 255, double thickness = 1) { tmg_line(x1, y1, x2, y2, color, alpha, thickness); }
inline void circle(double x, double y, double radius, int32_t color, int alpha = 255, bool fill = true, double thickness = 1) {
	tmg_circle(x, y, radius, color, alpha, fill ? 1 : 0, thickness);
}
inline void bright(int r, int g, int b) { tmg_bright(r, g, b); }
inline void add_color(int r, int g, int b) { tmg_add_color(r, g, b); }
inline void clip(double x1, double y1, double x2, double y2) { tmg_clip(x1, y1, x2, y2); }
inline void clip_reset() { tmg_clip_reset(); }
// 以後の重ね方 (要素の draw の間。初めは BlendNormal)
inline void blend(Blend mode) { tmg_blend(mode); }
// レイヤー: 作ってから壊すまでに描いたものに、effects を順にかけてから blend (BlendDefault は今の重ね方)・alpha で重ねる (Lua の gfx.layer と同じ)。
//   { tmg::Layer layer({ tmg::glow(1.5, 12), tmg::shadow(4, 4) }); image.draw(x, y); }
class Layer {
public:
	explicit Layer(std::initializer_list<Effect> effects = {}, Blend blend = BlendDefault, int alpha = 255) : Layer(effects.begin(), (int)effects.size(), blend, alpha) {}
	Layer(const Effect* effects, int count, Blend blend = BlendDefault, int alpha = 255) {
		tmg_layer_begin(effects, count, (int32_t)sizeof(Effect), blend, alpha);
	}
	~Layer() { tmg_layer_end(); }
	Layer(const Layer&) = delete;
	Layer& operator=(const Layer&) = delete;
};
// キャンバスに描く: 作ってから壊すまでに描いたものを、画面の代わりに canvas に描く (Lua の gfx.canvas と同じ。座標はキャンバスの px)。
// keep: 前の絵を残したまま描き足す (でなければ、消してから描く)。fade: 残した絵が半分の濃さに薄まる秒数 (kNone は薄めない)
//   { tmg::DrawTo to(trail, true, 0.1); image.draw(x, y); }
//   trail.draw(640, 360);
class DrawTo {
public:
	explicit DrawTo(const Canvas& canvas, bool keep = false, double fade = kNone) { tmg_canvas_begin(canvas.handle(), keep ? 1 : 0, fade); }
	~DrawTo() { tmg_canvas_end(); }
	DrawTo(const DrawTo&) = delete;
	DrawTo& operator=(const DrawTo&) = delete;
};
// 今までに画面に描いたもの (開いているレイヤーは除く) を、canvas に写す (大きさが違えば、伸び縮みさせる)
inline void copy_screen(const Canvas& canvas) { tmg_copy_screen(canvas.handle()); }
// メッシュを描く (3D の場面 (Scene3D) の中ならそのカメラで、外なら x・y がそのまま画素で)
inline void mesh(const Mesh& m) { tmg_mesh(&m, (int32_t)sizeof(m)); }
// 3D の場面: 作ってから壊すまでに描いたもの (mesh・Model::draw) を camera のカメラ・光で描き、effects をかけて blend・alpha で重ねる
// (Lua の gfx.scene_3d と同じ。奥行きで前後を決め、縁は滑らかにする)。
//   { tmg::Camera camera; camera.light = 1; tmg::Scene3D scene(camera); model.draw(640, 600); }
class Scene3D {
public:
	explicit Scene3D(const Camera& camera = {}, std::initializer_list<Effect> effects = {}, Blend blend = BlendDefault, int alpha = 255) {
		tmg_begin_3d(&camera, (int32_t)sizeof(Camera), effects.begin(), (int32_t)effects.size(), (int32_t)sizeof(Effect), blend, alpha);
	}
	~Scene3D() { tmg_end_3d(); }
	Scene3D(const Scene3D&) = delete;
	Scene3D& operator=(const Scene3D&) = delete;
};
// クリックできる範囲 (選曲画面: ClickBox (value は選んでいる箱からの数)・ClickCourse (コースの番号 0〜4)・ClickBack。一時停止の画面: ClickPause (項目の番号 1〜))
inline void clickable(double x1, double y1, double x2, double y2, ClickKind kind, int value = 0) { tmg_clickable(x1, y1, x2, y2, kind, value); }

// ---- 読む ----

// このフレームに描く音符を奥から順に (範囲を渡すと、その中のものだけ)。for (const tmg::Note& note : tmg::notes()) { … } (入れ子にしてもよい)
class Notes {
public:
	Notes(double x1, double y1, double x2, double y2) : x1_(x1), y1_(y1), x2_(x2), y2_(y2) {}
	class iterator {
	public:
		explicit iterator(const Notes* range) : range_(range) { if (range_ != nullptr) { find(0); } }
		const Note& operator*() const { return note_; }
		iterator& operator++() {
			find(next_);
			return *this;
		}
		bool operator!=(const iterator& other) const { return range_ != other.range_; }

	private:
		void find(int32_t from) {
			next_ = tmg_notes_from(from, range_->x1_, range_->y1_, range_->x2_, range_->y2_, &note_, (int32_t)sizeof(note_));
			if (next_ < 0) { range_ = nullptr; } // (もう無い)
		}
		const Notes* range_;
		int32_t next_ = 0;
		Note note_{};
	};
	iterator begin() const { return iterator(this); }
	iterator end() const { return iterator(nullptr); }

private:
	double x1_, y1_, x2_, y2_;
};
inline Notes notes() {
	constexpr double all = std::numeric_limits<double>::infinity();
	return Notes(-all, -all, all, all);
}
inline Notes notes(double x1, double y1, double x2, double y2) { return Notes(x1, y1, x2, y2); }

// 選曲画面の箱 (index: 画面の真ん中に来る箱からの数。負は前)。無ければ false
inline bool box(int index, BoxInfo& out) { return tmg_box(index, &out, (int32_t)sizeof(out)) != 0; }
// 箱の文 (which: 0 題名・1 副題・2 ジャンルの説明)
inline std::string box_text(int index, int which) {
	return detail::read_text([&](char* buffer, int32_t capacity) { return tmg_box_text(index, which, buffer, capacity); });
}

// 本体の値 (game.<名前>。Lua と同じ名前。読めない画面では無い)
class Value {
public:
	enum Kind : int32_t { Nil = 0, Bool = 1, Number = 2, String = 3, Table = 4 };
	explicit Value(std::string_view name) : id_(tmg_value(name.data(), (int32_t)name.size())) {}
	bool exists() const { return id_ >= 0; } // (その名前の値があるか)
	Kind kind() const { return (Kind)tmg_value_kind(id_); }
	bool is_nil() const { return kind() == Nil; }
	double number(double fallback = 0) const {
		const double value = tmg_value_number(id_);
		return std::isnan(value) ? fallback : value;
	}
	bool boolean() const { return number() != 0; }
	std::string string() const {
		return detail::read_text([&](char* buffer, int32_t capacity) { return tmg_value_string(id_, buffer, capacity); });
	}
	// 表の名前の付いた数 (song_levels の "oni" など。無ければ fallback)
	double field(std::string_view key, double fallback = kNone) const {
		const double value = tmg_value_field(id_, key.data(), (int32_t)key.size());
		return std::isnan(value) ? fallback : value;
	}
	// 表の並びの文 (pause_items など。index は 0 から)
	std::string item(int index) const {
		return detail::read_text([&](char* buffer, int32_t capacity) { return tmg_value_item(id_, index, buffer, capacity); });
	}

private:
	int32_t id_;
};

// スキンの設定 (skinconfig.json の "Settings")。無い名前なら kind() が 0
class Setting {
public:
	explicit Setting(std::string_view name) : name_(name) {}
	int32_t kind() const { return tmg_setting_kind(name_.data(), (int32_t)name_.size()); }
	double number(double fallback = 0) const {
		const double value = tmg_setting_number(name_.data(), (int32_t)name_.size());
		return std::isnan(value) ? fallback : value;
	}
	bool boolean() const { return number() != 0; }
	std::string string() const {
		return detail::read_text([&](char* buffer, int32_t capacity) { return tmg_setting_string(name_.data(), (int32_t)name_.size(), buffer, capacity); });
	}
	// 文の値が value (256 バイトまで) と同じか (std::string を作らずに比べる)
	bool is(std::string_view value) const {
		char buffer[256];
		const int32_t size = tmg_setting_string(name_.data(), (int32_t)name_.size(), buffer, (int32_t)sizeof(buffer));
		return size >= 0 && (size_t)size == value.size() && value.size() <= sizeof(buffer) && std::memcmp(buffer, value.data(), value.size()) == 0;
	}

private:
	std::string_view name_;
};

// 今の時刻 (秒。演奏画面は演奏の時計) と、前のフレームからの秒
inline double now() {
	static const Value value("now"); // (名前は 1 回だけ探す)
	return value.number();
}
inline double ease(double rate, EaseMode mode = Out, EaseCurve curve = Quad) { return tmg_ease(rate, mode, curve); }
// 0 以上 1 未満の乱数 (演奏画面では譜面ごとに決まった並び)
inline double random() { return tmg_random(); }
// 記録 (Skin.log) に書く
inline void print(std::string_view text) { tmg_print(text.data(), (int32_t)text.size()); }
// マウスを画面の (x, y) へ動かす (画面の外は端に)。動かしたら true (ゲームのウィンドウが前に無い・録画の書き出し中は動かさない)
inline bool set_mouse(double x, double y) { return tmg_set_mouse(x, y) != 0; }
// このフレームの間、マウスのカーソルを隠す (TMG_EXPORT_DRAW の中で、隠しておく間は毎フレーム呼ぶ。録画の書き出し中と、譜面制作モードで止めている間は隠れない)
inline void hide_cursor() { tmg_hide_cursor(); }

// キーを押しているか・このフレームで押したか・離したか。名前は設定画面と同じ ("Space"・"A"・"Num0" など。大文字・小文字は区別しない。無い名前はエラー)
inline bool key_down(std::string_view name) { return tmg_key(name.data(), (int32_t)name.size(), 0) != 0; }
inline bool key_pressed(std::string_view name) { return tmg_key(name.data(), (int32_t)name.size(), 1) != 0; }
inline bool key_released(std::string_view name) { return tmg_key(name.data(), (int32_t)name.size(), 2) != 0; }
// マウスのボタンについて、同じもの (位置は tmg::Value("mouse_x")・("mouse_y"))
enum MouseButton : int32_t { MouseLeft = 0, MouseRight = 1, MouseMiddle = 2 };
inline bool mouse_down(MouseButton button = MouseLeft) { return tmg_mouse(button, 0) != 0; }
inline bool mouse_pressed(MouseButton button = MouseLeft) { return tmg_mouse(button, 1) != 0; }
inline bool mouse_released(MouseButton button = MouseLeft) { return tmg_mouse(button, 2) != 0; }

} // namespace tmg
