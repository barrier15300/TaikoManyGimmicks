// SDL3 のラッパー: UI の文書 (RmlUi) の文字
// 文字の画像は Font.cpp と同じもの (FreeType) を使い、大きさ・太さの違うフォントを同じページに詰める
#include "Sdl/RmlInternal.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>

namespace tmg::sdl {
namespace {

constexpr int kPageSize = 2048;
constexpr float kAscent = 0.88f; // 1 em のうち、ベースラインより上 (日本語のフォントの文字の枠。フォントごとの行の高さによらず、文字が行の真ん中に来る)

// 画面の文字のフォント。文字が無いときの代わりも含めて、使う順に並べる。
// 見つからないものは飛ばす。TMG_FONT でフォントを決めているとき・Windows でないときは、ゲームの既定のフォントと同じもの
class UiFontPaths {
public:
	explicit UiFontPaths(bool bold) {
#ifdef _WIN32
		if (std::getenv("TMG_FONT") == nullptr) {
			// メイリオ (無ければ游ゴシック)。太字は太字のファイルから
			if (!Add(bold ? "meiryob.ttc" : "meiryo.ttc") && !Add(bold ? "YuGothB.ttc" : "YuGothM.ttc")) { embolden = bold; }
		}
		else { embolden = bold; }
#else
		// Noto Sans CJK などは、太さごとのファイルが同じフォルダに入っている。
		// (ゲームの既定のフォントは名前の順の最初なので、太字のことがある。標準の太さの文字は、標準のファイルから)
		if (!DefaultFontPaths().empty() && (bold || std::getenv("TMG_FONT") == nullptr)) {
			if (const std::string path = WeightFile(DefaultFontPaths().front(), bold); !path.empty()) { paths.push_back(path); }
			else { embolden = bold; }
		}
#endif
		paths.insert(paths.end(), DefaultFontPaths().begin(), DefaultFontPaths().end());
	}

	std::vector<std::string> paths;
	bool embolden = false; // 太字のファイルが無いので、輪郭を太らせる

private:
#ifdef _WIN32
	bool Add(const char* name) {
		const char* windows = std::getenv("WINDIR");
		const std::filesystem::path path = PathFromUtf8(windows != nullptr ? windows : "C:\\Windows") / "Fonts" / name;
		std::error_code error;
		if (!std::filesystem::exists(path, error)) { return false; }
		paths.push_back(Utf8FromPath(path));
		return true;
	}
#else
	// path と同じフォントの、太字 (か標準の太さ) のファイル。無ければ空
	static std::string WeightFile(std::string path, bool bold) {
		const std::string wanted = bold ? "Bold" : "Regular", other = bold ? "Regular" : "Bold";
		if (path.rfind(wanted) != std::string::npos) { return path; }
		const std::size_t at = path.rfind(other);
		std::error_code error;
		if (at == std::string::npos || !std::filesystem::exists(PathFromUtf8(path.replace(at, other.size(), wanted)), error)) { return ""; }
		return path;
	}
#endif
};

// 絵にしない文字か (複数行の欄では、改行の文字も行の終わりに付いてくる)
bool Invisible(char32_t c) { return c == U'\n' || c == U'\r'; }

} // namespace

RmlFontEngine::RmlFontEngine() = default;
RmlFontEngine::~RmlFontEngine() = default;

Rml::FontFaceHandle RmlFontEngine::GetFontFaceHandle(const Rml::String& family, Rml::Style::FontStyle, Rml::Style::FontWeight weight, int size) {
	const Family kind = family == "mono" ? Family::Mono : family == "editor" ? Family::Editor : family == "editor-text" ? Family::EditorText : Family::Ui;
	const bool bold = (int)weight >= 600;
	size = std::clamp(size, 1, 512);
	std::unique_ptr<Face>& face = faces_[FaceKey{ kind, bold, size }];
	if (!face) {
		face = std::make_unique<Face>();
		if (!pages_) { pages_ = std::make_shared<GlyphPages>(kPageSize); }
		UiFontPaths fonts(bold);
		// (名前で選んだフォントには、太字のファイルを探さない)
		const std::string chosen = kind == Family::Mono ? ConsoleFontPath() : kind == Family::Editor || kind == Family::EditorText ? editorFont_ : "";
		if (kind == Family::EditorText) { // (文字の幅のそろったもの)
			fonts.paths = DefaultFontPaths();
			if (!FixedFontPath().empty()) { fonts.paths.insert(fonts.paths.begin(), FixedFontPath()); }
		}
		if (!chosen.empty()) { fonts.paths.insert(fonts.paths.begin(), chosen); }
		face->font = CreateEmFont(fonts.paths, size, fonts.embolden || (!chosen.empty() && bold), pages_);
		Rml::FontMetrics& m = face->metrics;
		m.size = size;
		m.ascent = std::round((float)size * kAscent);
		m.descent = (float)size - m.ascent;
		m.line_spacing = std::round((float)size * 1.2f);
		m.has_ellipsis = true;
		if (face->font) {
			const FontShape shape = MeasureFont(*face->font);
			m.x_height = shape.xHeight;
			m.underline_position = shape.underlinePosition;
			m.underline_thickness = shape.underlineThickness;
		}
	}
	return reinterpret_cast<Rml::FontFaceHandle>(face.get());
}

const Rml::FontMetrics& RmlFontEngine::GetFontMetrics(Rml::FontFaceHandle handle) { return reinterpret_cast<const Face*>(handle)->metrics; }

float RmlFontEngine::TextWidth(Rml::FontFaceHandle handle, std::string_view text) const {
	const auto* face = reinterpret_cast<const Face*>(handle);
	if (face == nullptr || !face->font) { return 0; }
	float width = 0;
	for (std::size_t i = 0; i < text.size();) { width += GetGlyph(*face->font, NextCodePoint(text, i)).advance; }
	return width;
}

float RmlFontEngine::PlaceGlyphs(Rml::FontFaceHandle handle, std::string_view text, float x, float top, const GlyphSink& add) {
	const auto* face = reinterpret_cast<const Face*>(handle);
	if (face == nullptr || !face->font) { return 0; }
	const float baseline = std::round(top) + face->metrics.ascent;
	float pen = x;
	for (std::size_t i = 0; i < text.size();) {
		const Glyph& glyph = GetGlyph(*face->font, NextCodePoint(text, i));
		if (const GlyphImage& image = glyph.fill; image.page >= 0) {
			const float size = (float)pages_->Size();
			add(pages_->Image(image.page), std::round(pen) + (float)image.left, baseline - (float)image.top, (float)image.w, (float)image.h,
				(float)image.x / size, (float)image.y / size, (float)(image.x + image.w) / size, (float)(image.y + image.h) / size);
		}
		pen += glyph.advance;
	}
	return pen - x;
}

int RmlFontEngine::GetStringWidth(Rml::FontFaceHandle handle, Rml::StringView text, const Rml::TextShapingContext& shaping, Rml::Character) {
	const auto* face = reinterpret_cast<const Face*>(handle);
	if (!face->font) { return 0; }
	const std::string_view view(text.begin(), text.size());
	float width = 0;
	for (std::size_t i = 0; i < view.size();) {
		const auto c = NextCodePoint(view, i);
		if (!Invisible(c)) { width += GetGlyph(*face->font, c).advance + shaping.letter_spacing; }
	}
	return (int)std::lround(width);
}

int RmlFontEngine::GenerateString(Rml::RenderManager& renderManager, Rml::FontFaceHandle handle, Rml::FontEffectsHandle, Rml::StringView text,
	Rml::Vector2f position, Rml::ColourbPremultiplied color, float, const Rml::TextShapingContext& shaping, Rml::TexturedMeshList& meshes) {
	const auto* face = reinterpret_cast<const Face*>(handle);
	if (!face->font) { return 0; }
	const std::string_view view(text.begin(), text.size());
	const float baseline = std::round(position.y);
	float pen = position.x;
	for (std::size_t i = 0; i < view.size();) {
		const auto c = NextCodePoint(view, i);
		if (Invisible(c)) { continue; }
		const Glyph& glyph = GetGlyph(*face->font, c);
		const GlyphImage& image = glyph.fill;
		if (image.page >= 0) {
			for (int page = (int)pageTextures_.size(); page <= image.page; ++page) {
				pageTextures_.emplace_back([texture = pages_->Image(page)](const Rml::CallbackTextureInterface& target) {
					target.SetTextureHandle(reinterpret_cast<Rml::TextureHandle>(new RmlTexture{ texture }), { texture->width, texture->height });
					return true;
				});
			}
			const Rml::Texture texture = pageTextures_[(std::size_t)image.page].GetTexture(renderManager);
			auto mesh = std::find_if(meshes.begin(), meshes.end(), [&](const Rml::TexturedMesh& m) { return m.texture == texture; });
			if (mesh == meshes.end()) { mesh = meshes.insert(meshes.end(), Rml::TexturedMesh{ {}, texture }); }
			const float size = (float)pages_->Size();
			const Rml::Vector2f corner(std::round(pen) + (float)image.left, baseline - (float)image.top);
			Rml::MeshUtilities::GenerateQuad(mesh->mesh, corner, Rml::Vector2f((float)image.w, (float)image.h), color,
				Rml::Vector2f((float)image.x, (float)image.y) / size, Rml::Vector2f((float)(image.x + image.w), (float)(image.y + image.h)) / size);
		}
		pen += glyph.advance + shaping.letter_spacing;
	}
	return (int)std::lround(pen - position.x);
}

void RmlFontEngine::ReleaseFontResources() {
	faces_.clear();
	pageTextures_.clear();
	white_ = {};
	pages_.reset();
	++version_;
}

const RmlFontEngine::White& RmlFontEngine::WhitePixel() {
	if (!white_.image) {
		constexpr int kSide = 4; // (補間で、隣の透明な所を読まないように)
		if (!pages_) { pages_ = std::make_shared<GlyphPages>(kPageSize); }
		const std::vector<std::uint8_t> full((std::size_t)kSide * kSide, 255);
		if (const GlyphImage place = pages_->Add(kSide, kSide, full); place.page >= 0) {
			white_.image = pages_->Image(place.page);
			white_.u = ((float)place.x + kSide / 2.f) / (float)pages_->Size();
			white_.v = ((float)place.y + kSide / 2.f) / (float)pages_->Size();
		}
	}
	return white_;
}

} // namespace tmg::sdl
