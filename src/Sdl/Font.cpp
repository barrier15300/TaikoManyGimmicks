// SDL3 のラッパー: フォント (FreeType)
// フォントファイルはメモリに読んでから FreeType に渡す (Windows でも UTF-8 のパスで読めるように)。
#include "Sdl/Font.h"
#include "Sdl/FontInternal.h"
#include "Sdl/GpuInternal.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H
#include FT_STROKER_H
#include FT_OUTLINE_H
#include FT_SFNT_NAMES_H
#include FT_TRUETYPE_IDS_H

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace tmg::sdl {
namespace {

constexpr int kPageSize = 1024;
constexpr int kDefaultFontSize = 16;

// フォントファイルの中身 (FT_New_Memory_Face の面が使い終わるまで持っておく)
using FontFile = std::shared_ptr<const std::vector<unsigned char>>;

// 読んだフォントファイルと、読んだときの更新時刻・大きさ
struct CachedFontFile {
	FontFile file;
	std::filesystem::file_time_type time;
	std::uintmax_t size = 0;
};

struct FontFace {
	FT_Face face = nullptr;
	FontFile file;
	float ascent = 0; // ベースラインまでの高さ (px)
};

struct RegisteredFont {
	std::string path;
	std::vector<std::string> names; // ファミリー名・フルネーム (全言語)
};

struct Fonts {
	FT_Library library = nullptr;
	FT_Stroker stroker = nullptr;
	std::vector<RegisteredFont> registered;
	std::vector<std::string> defaultPaths; // 既定のフォント (日本語・欧文の順)
	std::unordered_map<std::string, CachedFontFile> files; // 読んだフォントファイル (パス → 中身)
	std::shared_ptr<FontData> defaultFont;
	std::shared_ptr<FontData> consoleFont; // コンソール風の等幅のフォント (英数字。日本語は既定のフォントで補う)
	std::string consolePath;               // そのファイル (既定のフォントなら空)
	int consoleSize = 0;                   // consoleFont の大きさ (px)
};

Fonts& F() {
	static Fonts fonts;
	return fonts;
}

} // namespace

struct FontData {
	std::vector<FontFace> faces; // [0] が本体、残りは文字が無いときの代わり
	int size = kDefaultFontSize;
	int thick = 6;
	int edge = 0;
	int space = 0;
	float ascent = 0;
	bool alignTop = true; // 代わりのフォントの文字は、行の上端を本体にそろえる (でなければベースラインをそろえる。CreateEmFont)
	std::unordered_map<char32_t, Glyph> glyphs;
	std::shared_ptr<GlyphPages> pages;

	~FontData() {
		// (FreeType の後始末 (FontShutdown) の後なら、面は FT_Done_FreeType がまとめて捨ててある。もう触らない)
		if (F().library == nullptr) { return; }
		for (auto& f : faces) { if (f.face != nullptr) { FT_Done_Face(f.face); } }
	}
};

namespace {

// フォントファイルを読む (同じファイルは、書き換わるまで 1 回だけ読む)。読めなければ nullptr
FontFile LoadFontFile(const std::string& path) {
	Fonts& f = F();
	// (スキンを読み直したときに、差し替えたフォントを読むように、更新時刻と大きさを比べる。今はもう無いファイルは、読んであるものを使う)
	const std::filesystem::path filePath = PathFromUtf8(path);
	std::error_code timeError, sizeError;
	const auto time = std::filesystem::last_write_time(filePath, timeError);
	const auto size = std::filesystem::file_size(filePath, sizeError);
	if (auto it = f.files.find(path); it != f.files.end() && (timeError || sizeError || (it->second.time == time && it->second.size == size))) { return it->second.file; }
	auto bytes = std::make_shared<std::vector<unsigned char>>();
	if (!ReadWholeFile(path, *bytes) || bytes->empty()) { return nullptr; }
	FontFile file = std::move(bytes);
	f.files.insert_or_assign(path, CachedFontFile{ file, time, size });
	return file;
}

FT_Face NewFace(const FontFile& file, FT_Long index = 0) {
	FT_Face face = nullptr;
	if (FT_New_Memory_Face(F().library, file->data(), (FT_Long)file->size(), index, &face) != 0) { return nullptr; }
	return face;
}

// "パス|番号" の形 (.ttc の何番目のフォントか。番号が無ければ 0) をパスと番号に分ける
// (| はファイル名に使えない (Windows) か、まず使わない文字なので区切りにする)
constexpr char kFaceIndexMark = '|';
std::pair<std::string, FT_Long> SplitFaceIndex(const std::string& spec) {
	const size_t mark = spec.rfind(kFaceIndexMark);
	if (mark == std::string::npos || mark + 1 >= spec.size()) { return { spec, 0 }; }
	FT_Long index = 0;
	for (size_t i = mark + 1; i < spec.size(); ++i) {
		if (spec[i] < '0' || spec[i] > '9') { return { spec, 0 }; }
		index = index * 10 + (spec[i] - '0');
	}
	return { spec.substr(0, mark), index };
}

#ifndef _WIN32
// 決まったコマンド (fc-list / fc-match。引数に外からの文字列は入れない) の出力の 1 行目
std::string RunAndReadFirstLine(const char* command) {
	FILE* pipe = popen(command, "r");
	if (pipe == nullptr) { return ""; }
	char buffer[4096]{};
	std::string line;
	if (std::fgets(buffer, sizeof(buffer), pipe) != nullptr) { line = buffer; }
	pclose(pipe);
	while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) { line.pop_back(); }
	// fc-list の出力は "path: family" の形
	if (const size_t colon = line.find(':'); colon != std::string::npos) { line = line.substr(0, colon); }
	return line;
}
#endif

std::vector<std::string> FindDefaultFonts() {
	std::vector<std::string> result;
	std::error_code error;
	auto add = [&](const std::string& path) {
		if (!path.empty() && std::filesystem::exists(PathFromUtf8(path), error) &&
			std::find(result.begin(), result.end(), path) == result.end()) {
			result.push_back(path);
		}
	};
	if (const char* env = std::getenv("TMG_FONT")) { add(env); }
#ifdef _WIN32
	// Windows のフォントフォルダ (%WINDIR%\Fonts)
	std::filesystem::path fonts = L"C:\\Windows\\Fonts";
	wchar_t windows[MAX_PATH]{};
	const UINT length = GetWindowsDirectoryW(windows, MAX_PATH);
	if (length > 0 && length < MAX_PATH) { fonts = std::filesystem::path(windows) / L"Fonts"; }
	if (result.empty()) {
		for (const wchar_t* name : { L"msgothic.ttc", L"meiryo.ttc", L"YuGothM.ttc", L"YuGothR.ttc" }) {
			add(Utf8FromPath(fonts / name));
			if (!result.empty()) { break; }
		}
	}
	if (result.empty()) { Log("no Japanese font found. Set TMG_FONT=C:\\path\\to\\font"); }
	// 欧文の代わり (日本語のフォントが無くても英数字は出るように)
	add(Utf8FromPath(fonts / L"segoeui.ttf"));
	add(Utf8FromPath(fonts / L"arial.ttf"));
#else
	if (result.empty()) { add(RunAndReadFirstLine("fc-list :lang=ja file 2>/dev/null | sort")); }
	if (result.empty()) {
		for (const char* path : {
				 "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
				 "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
				 "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
				 "/usr/share/fonts/opentype/ipafont-gothic/ipag.ttf",
				 "/usr/share/fonts/truetype/fonts-japanese-gothic.ttf",
				 "/usr/share/fonts/truetype/vlgothic/VL-Gothic-Regular.ttf",
				 "/usr/share/fonts/truetype/takao-gothic/TakaoGothic.ttf",
				 "/mnt/c/Windows/Fonts/msgothic.ttc",
				 "/mnt/c/Windows/Fonts/meiryo.ttc",
				 "/mnt/c/Windows/Fonts/YuGothM.ttc",
			 }) {
			add(path);
			if (!result.empty()) { break; }
		}
	}
	if (result.empty()) { Log("no Japanese font found. Install fonts-noto-cjk or set TMG_FONT=/path/to/font"); }
	// 欧文の代わり (日本語のフォントが無くても英数字は出るように)
	add(RunAndReadFirstLine("fc-match -f '%{file}' sans-serif 2>/dev/null"));
	add("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
#endif
	return result;
}

// コンソール風の等幅のフォント (英数字)。見つかった最初の 1 つ。無ければ空 (既定のフォントだけで描く)
std::string FindConsoleFont() {
	std::error_code error;
	auto exists = [&](const std::string& path) { return !path.empty() && std::filesystem::exists(PathFromUtf8(path), error); };
	if (const char* env = std::getenv("TMG_CONSOLE_FONT"); env != nullptr && exists(env)) { return env; }
#ifdef _WIN32
	std::filesystem::path fonts = L"C:\\Windows\\Fonts";
	wchar_t windows[MAX_PATH]{};
	const UINT length = GetWindowsDirectoryW(windows, MAX_PATH);
	if (length > 0 && length < MAX_PATH) { fonts = std::filesystem::path(windows) / L"Fonts"; }
	for (const wchar_t* name : { L"CascadiaMono.ttf", L"consola.ttf", L"lucon.ttf", L"cour.ttf" }) {
		if (const std::string path = Utf8FromPath(fonts / name); exists(path)) { return path; }
	}
	// (Cascadia Mono はユーザーごとに入れたもののこともある)
	if (const char* local = std::getenv("LOCALAPPDATA")) {
		if (const std::string path = Utf8FromPath(PathFromUtf8(local) / L"Microsoft" / L"Windows" / L"Fonts" / L"CascadiaMono.ttf"); exists(path)) { return path; }
	}
#else
	if (const std::string path = RunAndReadFirstLine("fc-match -f '%{file}' monospace 2>/dev/null"); exists(path)) { return path; }
	for (const char* path : { "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", "/usr/share/fonts/TTF/DejaVuSansMono.ttf" }) {
		if (exists(path)) { return path; }
	}
#endif
	return "";
}

// フォントを置くフォルダ (名前から探すとき。Windows: システムとユーザーのフォント、ほか: よくある場所)
std::vector<std::filesystem::path> FontFolders() {
	std::vector<std::filesystem::path> folders;
#ifdef _WIN32
	wchar_t windows[MAX_PATH]{};
	const UINT length = GetWindowsDirectoryW(windows, MAX_PATH);
	folders.push_back(length > 0 && length < MAX_PATH ? std::filesystem::path(windows) / L"Fonts" : std::filesystem::path(L"C:\\Windows\\Fonts"));
	if (const char* local = std::getenv("LOCALAPPDATA")) { folders.push_back(PathFromUtf8(local) / L"Microsoft" / L"Windows" / L"Fonts"); }
#else
	folders.push_back("/usr/share/fonts");
	folders.push_back("/usr/local/share/fonts");
	if (const char* home = std::getenv("HOME")) {
		folders.push_back(std::filesystem::path(home) / ".local/share/fonts");
		folders.push_back(std::filesystem::path(home) / ".fonts");
	}
#endif
	return folders;
}

std::vector<std::string> FaceNames(FT_Face face);
std::string NormalizeName(const std::string& name);

// 名前 (ファミリー名かフルネーム。どの言語の名前でもよい。大文字小文字・空白・- _ は問わない) のフォントを探す。
// 見つかれば "パス|番号"、無ければ空。フォントのファイルを 1 つずつ開いて名前を見る (設定を変えたときだけ)
// 同じ名前のものがいくつかあれば (ファミリー名が同じ太字・斜体など)、太字でも斜体でもないものを選ぶ
std::string FindFontByName(const std::string& name) {
	const std::string wanted = NormalizeName(name);
	if (wanted.empty()) { return ""; }
	std::string styled; // 名前が合ったが、太字か斜体のもの (普通のものが無いときに使う)
	std::error_code error;
	for (const auto& folder : FontFolders()) {
		for (auto it = std::filesystem::recursive_directory_iterator(folder, std::filesystem::directory_options::skip_permission_denied, error);
			it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
			if (error) { break; }
			if (!it->is_regular_file(error)) { continue; }
			std::wstring extension = it->path().extension().wstring();
			for (wchar_t& c : extension) { c = (wchar_t)std::towlower(c); }
			if (extension != L".ttf" && extension != L".otf" && extension != L".ttc" && extension != L".otc") { continue; }
			// (ファイル全体は読まない: FreeType にパスで開かせ、名前の表だけを見る)
			const std::string path = Utf8FromPath(it->path());
			FT_Long count = 1;
#ifdef _WIN32
			// (FreeType は fopen で開くので、今のコードページのパス。表せない文字を含むパスは飛ばす)
			std::string native;
			try { native = it->path().string(); }
			catch (const std::exception&) { continue; }
#else
			const std::string native = path;
#endif
			for (FT_Long index = 0; index < count; ++index) {
				FT_Face face = nullptr;
				if (FT_New_Face(F().library, native.c_str(), index, &face) != 0) { break; }
				count = face->num_faces;
				bool match = false;
				for (const auto& faceName : FaceNames(face)) {
					if (NormalizeName(faceName) == wanted) { match = true; break; }
				}
				const bool plain = (face->style_flags & (FT_STYLE_FLAG_BOLD | FT_STYLE_FLAG_ITALIC)) == 0;
				FT_Done_Face(face);
				if (!match) { continue; }
				const std::string found = index == 0 ? path : path + kFaceIndexMark + std::to_string(index);
				if (plain) { return found; }
				if (styled.empty()) { styled = found; }
			}
		}
	}
	return styled;
}

std::string Utf16BeToUtf8(const FT_Byte* bytes, FT_UInt length) {
	std::string out;
	for (FT_UInt i = 0; i + 1 < length; i += 2) {
		char32_t cp = (char32_t)((bytes[i] << 8) | bytes[i + 1]);
		if (cp >= 0xD800 && cp <= 0xDBFF && i + 3 < length) {
			const char32_t low = (char32_t)((bytes[i + 2] << 8) | bytes[i + 3]);
			cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
			i += 2;
		}
		if (cp < 0x80) { out += (char)cp; }
		else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
		else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
		else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
	}
	return out;
}

std::vector<std::string> FaceNames(FT_Face face) {
	std::vector<std::string> names;
	if (face->family_name != nullptr) { names.emplace_back(face->family_name); }
	const FT_UInt count = FT_Get_Sfnt_Name_Count(face);
	for (FT_UInt i = 0; i < count; ++i) {
		FT_SfntName name{};
		if (FT_Get_Sfnt_Name(face, i, &name) != 0) { continue; }
		if (name.name_id != TT_NAME_ID_FONT_FAMILY && name.name_id != TT_NAME_ID_FULL_NAME &&
			name.name_id != TT_NAME_ID_TYPOGRAPHIC_FAMILY) { continue; }
		if (name.platform_id == TT_PLATFORM_MICROSOFT || name.platform_id == TT_PLATFORM_APPLE_UNICODE) {
			names.push_back(Utf16BeToUtf8(name.string, name.string_len));
		}
		else if (name.platform_id == TT_PLATFORM_MACINTOSH && name.encoding_id == TT_MAC_ID_ROMAN) {
			names.emplace_back(reinterpret_cast<const char*>(name.string), name.string_len);
		}
	}
	return names;
}

std::string NormalizeName(const std::string& name) {
	std::string out;
	for (unsigned char c : name) {
		if (c == ' ' || c == '-' || c == '_') { continue; }
		out += (char)std::tolower(c);
	}
	return out;
}

// size: 1 行の高さ (px。em なら 1 em の大きさ)
bool OpenFace(const std::string& spec, int size, bool em, FontFace& out) {
	const auto [path, index] = SplitFaceIndex(spec);
	FontFile file = LoadFontFile(path);
	if (!file) { return false; }
	FT_Face face = NewFace(file, index);
	if (face == nullptr) { return false; }
	FT_Set_Pixel_Sizes(face, 0, (FT_UInt)size);
	// 文字の高さ (上端から下端) が size に収まるように縮める (DxLib のフォントの大きさは 1 行の高さに近い)
	const float ascent = face->size->metrics.ascender / 64.f;
	const float descent = -face->size->metrics.descender / 64.f;
	if (!em && ascent + descent > size * 1.05f) {
		const int pixel = std::max(1, (int)std::lround(size * size / (ascent + descent)));
		FT_Set_Pixel_Sizes(face, 0, (FT_UInt)pixel);
	}
	out.face = face;
	out.file = std::move(file);
	out.ascent = face->size->metrics.ascender / 64.f;
	return true;
}

// グレースケールか白黒のビットマップを、フォントのページに詰める
GlyphImage Pack(FontData& font, const FT_Bitmap& bitmap, int left, int top) {
	const int w = (int)bitmap.width, h = (int)bitmap.rows;
	std::vector<std::uint8_t> coverage((size_t)w * h);
	for (int y = 0; y < h; ++y) {
		const unsigned char* row = bitmap.buffer + (ptrdiff_t)y * bitmap.pitch;
		for (int x = 0; x < w; ++x) {
			coverage[(size_t)y * w + x] = bitmap.pixel_mode != FT_PIXEL_MODE_MONO ? row[x] : (row[x >> 3] & (0x80 >> (x & 7))) ? 255 : 0;
		}
	}
	GlyphImage image = font.pages->Add(w, h, coverage);
	image.left = left;
	image.top = top;
	return image;
}

} // namespace

GlyphImage GlyphPages::Add(int w, int h, std::span<const std::uint8_t> coverage) {
	GlyphImage image;
	if (w <= 0 || h <= 0 || w > size_ || h > size_ || coverage.size() < (size_t)w * h) { return image; }
	constexpr int kGap = 1; // 文字と文字の間 (補間で隣を読まないように)
	Page* page = pages_.empty() ? nullptr : &pages_.back();
	if (page != nullptr && page->shelfX + w + kGap > size_) {
		page->shelfX = 0;
		page->shelfY += page->shelfH + kGap;
		page->shelfH = 0;
	}
	if (page == nullptr || page->shelfY + h + kGap > size_) {
		// 新しいページ。白 (透明度 0) で埋めておく (補間で隣を読んでも色が混ざらない)
		std::vector<std::uint8_t> clear((size_t)size_ * size_ * 4, 0);
		for (size_t i = 0; i < clear.size(); i += 4) { clear[i] = clear[i + 1] = clear[i + 2] = 255; }
		pages_.emplace_back().image = CreateImage(size_, size_, true, false, clear);
		page = &pages_.back();
	}
	if (!page->image) { return image; }
	image.page = (int)pages_.size() - 1;
	image.x = page->shelfX;
	image.y = page->shelfY;
	image.w = w;
	image.h = h;
	page->shelfX += w + kGap;
	page->shelfH = std::max(page->shelfH, h);
	std::vector<std::uint8_t> rgba((size_t)w * h * 4, 255);
	for (size_t i = 0; i < (size_t)w * h; ++i) { rgba[i * 4 + 3] = coverage[i]; }
	UpdateImage(page->image, image.x, image.y, w, h, rgba);
	return image;
}

const Glyph& GetGlyph(FontData& font, char32_t cp) {
	if (auto it = font.glyphs.find(cp); it != font.glyphs.end()) { return it->second; }
	Glyph glyph;
	FontFace* chosen = nullptr;
	FT_UInt index = 0;
	for (auto& face : font.faces) {
		index = FT_Get_Char_Index(face.face, cp);
		if (index != 0) { chosen = &face; break; }
	}
	if (chosen == nullptr && !font.faces.empty()) { chosen = &font.faces.front(); } // 無い文字は豆腐
	if (chosen != nullptr && FT_Load_Glyph(chosen->face, index, FT_LOAD_NO_BITMAP | FT_LOAD_TARGET_NORMAL) == 0) {
		FT_GlyphSlot slot = chosen->face->glyph;
		// 太さ: 標準は 6。それより太ければ輪郭を太らせる
		if (font.thick > 6 && slot->format == FT_GLYPH_FORMAT_OUTLINE) {
			FT_Outline_Embolden(&slot->outline, (FT_Pos)((font.thick - 6) * font.size * 64 / 60));
		}
		glyph.advance = slot->advance.x / 64.f;
		const float baselineShift = font.alignTop ? font.ascent - chosen->ascent : 0;
		FT_Glyph outline = nullptr;
		if (FT_Get_Glyph(slot, &outline) == 0) {
			if (font.edge > 0 && F().stroker != nullptr) {
				FT_Glyph stroked = nullptr;
				if (FT_Glyph_Copy(outline, &stroked) == 0) {
					FT_Stroker_Set(F().stroker, font.edge * 64, FT_STROKER_LINECAP_ROUND, FT_STROKER_LINEJOIN_ROUND, 0);
					if (FT_Glyph_StrokeBorder(&stroked, F().stroker, 0, 1) == 0 &&
						FT_Glyph_To_Bitmap(&stroked, FT_RENDER_MODE_NORMAL, nullptr, 1) == 0) {
						auto* bitmap = reinterpret_cast<FT_BitmapGlyph>(stroked);
						glyph.edge = Pack(font, bitmap->bitmap, bitmap->left, bitmap->top - (int)std::lround(baselineShift));
					}
					FT_Done_Glyph(stroked);
				}
			}
			if (FT_Glyph_To_Bitmap(&outline, FT_RENDER_MODE_NORMAL, nullptr, 1) == 0) {
				auto* bitmap = reinterpret_cast<FT_BitmapGlyph>(outline);
				glyph.fill = Pack(font, bitmap->bitmap, bitmap->left, bitmap->top - (int)std::lround(baselineShift));
			}
			FT_Done_Glyph(outline);
		}
	}
	return font.glyphs.emplace(cp, glyph).first->second;
}

namespace {

void PushGlyphQuad(const GlyphImage& image, int pageSize, float penX, float baseline, const float color[3], std::vector<Vertex>& out) {
	if (image.page < 0 || image.w == 0) { return; }
	const float x0 = std::round(penX) + image.left;
	const float y0 = std::round(baseline) - image.top;
	const float x1 = x0 + image.w, y1 = y0 + image.h;
	const float u0 = (float)image.x / pageSize, v0 = (float)image.y / pageSize;
	const float u1 = (float)(image.x + image.w) / pageSize, v1 = (float)(image.y + image.h) / pageSize;
	const float r = color[0], g = color[1], b = color[2];
	const Vertex quad[6] = {
		{ x0, y0, u0, v0, r, g, b, 1 }, { x1, y0, u1, v0, r, g, b, 1 }, { x1, y1, u1, v1, r, g, b, 1 },
		{ x0, y0, u0, v0, r, g, b, 1 }, { x1, y1, u1, v1, r, g, b, 1 }, { x0, y1, u0, v1, r, g, b, 1 },
	};
	out.insert(out.end(), quad, quad + 6);
}

void DrawWith(FontData& font, float x, float y, std::string_view text, Color color, Color edgeColor) {
	auto toColor = [](Color c, float out[3]) {
		out[0] = ((c >> 16) & 0xFF) / 255.f;
		out[1] = ((c >> 8) & 0xFF) / 255.f;
		out[2] = (c & 0xFF) / 255.f;
	};
	float fillColor[3], edgeRgb[3];
	toColor(color, fillColor);
	toColor(edgeColor, edgeRgb);

	const float lineHeight = (float)font.size + font.edge * 2;
	const float startX = x + font.edge;
	float penX = startX;
	float baseline = y + font.edge + font.ascent;

	// 縁 → 塗りの順に描く (ページごとにまとめる)
	std::vector<std::vector<Vertex>> edgeQuads, fillQuads;
	size_t i = 0;
	while (i < text.size() && text[i] != '\0') {
		const char32_t cp = NextCodePoint(text, i);
		if (cp == '\n') {
			penX = startX;
			baseline += lineHeight;
			continue;
		}
		if (cp == '\r') { continue; }
		const Glyph& glyph = GetGlyph(font, cp);
		const GlyphPages& pages = *font.pages;
		if (edgeQuads.size() < pages.Count()) {
			edgeQuads.resize(pages.Count());
			fillQuads.resize(pages.Count());
		}
		if (glyph.edge.page >= 0) { PushGlyphQuad(glyph.edge, pages.Size(), penX, baseline, edgeRgb, edgeQuads[(size_t)glyph.edge.page]); }
		if (glyph.fill.page >= 0) { PushGlyphQuad(glyph.fill, pages.Size(), penX, baseline, fillColor, fillQuads[(size_t)glyph.fill.page]); }
		penX += glyph.advance + font.space;
	}
	for (size_t page = 0; page < edgeQuads.size(); ++page) {
		if (!edgeQuads[page].empty()) { DrawTriangles(font.pages->Image((int)page), edgeQuads[page]); }
	}
	for (size_t page = 0; page < fillQuads.size(); ++page) {
		if (!fillQuads[page].empty()) { DrawTriangles(font.pages->Image((int)page), fillQuads[page]); }
	}
}

int WidthWith(FontData& font, std::string_view text) {
	float width = 0, line = 0;
	size_t i = 0;
	while (i < text.size() && text[i] != '\0') {
		const char32_t cp = NextCodePoint(text, i);
		if (cp == '\n') {
			width = std::max(width, line);
			line = 0;
			continue;
		}
		line += GetGlyph(font, cp).advance + font.space;
	}
	return (int)std::lround(std::max(width, line));
}

// フォントを開く (paths の順。em: CreateEmFont の大きさの決め方)。どれも開けなければ false
bool OpenFaces(FontData& font, const std::vector<std::string>& paths, bool em) {
	for (const auto& path : paths) {
		FontFace face;
		if (OpenFace(path, font.size, em, face)) { font.faces.push_back(face); }
	}
	if (font.faces.empty()) { return false; }
	font.ascent = font.faces.front().ascent;
	return true;
}

std::shared_ptr<FontData> CreateWithPaths(const std::vector<std::string>& paths, int size, int thick, int edge) {
	auto font = std::make_shared<FontData>();
	font->size = size > 0 ? size : kDefaultFontSize;
	font->thick = thick >= 0 ? thick : 6;
	font->edge = std::max(0, edge);
	font->pages = std::make_shared<GlyphPages>(kPageSize);
	return OpenFaces(*font, paths, false) ? font : nullptr;
}

bool EnsureLibrary() {
	Fonts& f = F();
	if (f.library == nullptr && FT_Init_FreeType(&f.library) != 0) { return false; }
	if (f.stroker == nullptr) { FT_Stroker_New(f.library, &f.stroker); }
	return true;
}

} // namespace

std::shared_ptr<FontData> CreateEmFont(const std::vector<std::string>& paths, int size, bool bold, std::shared_ptr<GlyphPages> pages) {
	constexpr int kBoldThick = 9; // (標準は 6)
	if (!EnsureLibrary()) { return nullptr; }
	auto font = std::make_shared<FontData>();
	font->size = std::max(size, 1);
	font->thick = bold ? kBoldThick : 6;
	font->alignTop = false;
	font->pages = std::move(pages);
	return OpenFaces(*font, paths, true) ? font : nullptr;
}

FontShape MeasureFont(const FontData& font) {
	FontShape shape;
	FT_Face face = font.faces.front().face;
	const FT_UInt x = FT_Get_Char_Index(face, U'x');
	shape.xHeight = x != 0 && FT_Load_Glyph(face, x, FT_LOAD_NO_BITMAP | FT_LOAD_TARGET_NORMAL) == 0 ? face->glyph->metrics.horiBearingY / 64.f : (float)font.size / 2;
	shape.underlinePosition = -FT_MulFix(face->underline_position, face->size->metrics.y_scale) / 64.f;
	shape.underlineThickness = std::max(FT_MulFix(face->underline_thickness, face->size->metrics.y_scale) / 64.f, 1.f);
	return shape;
}

bool FontInit() {
	Fonts& f = F();
	if (!EnsureLibrary()) { return false; }
	f.defaultPaths = FindDefaultFonts();
	for (const auto& path : f.defaultPaths) { Log("font: " + path); }
	f.defaultFont = CreateWithPaths(f.defaultPaths, kDefaultFontSize, 6, 0);
	// コンソール風 (設定の ConsoleFont で変える。gfx::SetConsoleFont)。初めは自動で選んだ等幅のフォント
	std::string ignored;
	gfx::SetConsoleFont("", ignored);
	return f.defaultFont != nullptr;
}

const std::vector<std::string>& DefaultFontPaths() { return F().defaultPaths; }
const std::string& ConsoleFontPath() { return F().consolePath; }
const std::string& FixedFontPath() {
#ifdef _WIN32
	static const std::string path;
#else
	static const std::string path = std::getenv("TMG_FONT") != nullptr ? "" : RunAndReadFirstLine("fc-match -f '%{file}|%{index}' 'monospace:lang=ja' 2>/dev/null");
#endif
	return path;
}

std::string ResolveFontSpec(const std::string& spec) {
	const size_t first = spec.find_first_not_of(" 	");
	if (first == std::string::npos || !EnsureLibrary()) { return ""; }
	const std::string trimmed = spec.substr(first, spec.find_last_not_of(" 	") - first + 1);
	std::error_code error;
	if (std::filesystem::is_regular_file(PathFromUtf8(SplitFaceIndex(trimmed).first), error)) { return trimmed; }
	return FindFontByName(trimmed);
}

std::pair<std::string, int> SplitFontFaceIndex(const std::string& spec) {
	const auto [path, index] = SplitFaceIndex(spec);
	return { path, (int)index };
}

void FontShutdown() {
	Fonts& f = F();
	// (ゲームが Font を持ったまま終わることは無い: Application が先に破棄する)
	f.defaultFont.reset();
	f.consoleFont.reset();
	f.files.clear();
	if (f.stroker != nullptr) { FT_Stroker_Done(f.stroker); f.stroker = nullptr; }
	if (f.library != nullptr) { FT_Done_FreeType(f.library); f.library = nullptr; }
}

} // namespace tmg::sdl

namespace tmg {

using namespace tmg::sdl;

bool Font::AddFile(const std::string& fontPath) {
	Fonts& f = F();
	if (!EnsureLibrary()) { return false; }
	const std::string path = ResolvePath(fontPath);
	const FontFile file = LoadFontFile(path);
	FT_Face face = file ? NewFace(file) : nullptr;
	if (face == nullptr) {
		Log("font file not loaded: " + fontPath);
		return false;
	}
	RegisteredFont entry;
	entry.path = path;
	entry.names = FaceNames(face);
	FT_Done_Face(face);
	std::erase_if(f.registered, [&path](const RegisteredFont& other) { return other.path == path; }); // (読み直したときに、同じファイルを増やさない)
	f.registered.push_back(std::move(entry));
	return true;
}

Font Font::Create(const std::string& name, int size, int thick, int edge) {
	Fonts& f = F();
	std::vector<std::string> paths;
	if (!name.empty()) {
		const std::string wanted = NormalizeName(name);
		for (auto it = f.registered.rbegin(); it != f.registered.rend() && paths.empty(); ++it) {
			for (const auto& faceName : it->names) {
				if (NormalizeName(faceName) == wanted) {
					paths.push_back(it->path);
					break;
				}
			}
		}
	}
	// 見つからなければ既定のフォント (無い文字の代わりにも使う)
	for (const auto& path : f.defaultPaths) { paths.push_back(path); }
	return Font(CreateWithPaths(paths, size, thick, edge));
}

void Font::SetSpace(int space) const {
	if (data_) { data_->space = space; }
}

int Font::Width(const std::string& text) const {
	return data_ ? WidthWith(*data_, text) : 0;
}

void Font::Draw(float x, float y, const std::string& text, Color color, Color edgeColor) const {
	if (data_) { DrawWith(*data_, x, y, text, color, edgeColor); }
}

namespace gfx {

void DrawString(float x, float y, const std::string& text, Color color) {
	if (const auto& font = F().defaultFont) { DrawWith(*font, x, y, text, color, 0); }
}

int StringWidth(const std::string& text) {
	const auto& font = F().defaultFont;
	return font ? WidthWith(*font, text) : 0;
}

namespace {

// 選んであるファイル (consolePath) から、今の画面に合う大きさで、コンソール風のフォントを作る。開けなければ既定のフォントにして、consolePath を空にする
void MakeConsoleFont() {
	Fonts& f = F();
	f.consoleSize = ConsoleLineHeight();
	// 本体 + 既定のフォント (日本語など、本体に無い文字の代わり)
	std::vector<std::string> paths = f.defaultPaths;
	if (!f.consolePath.empty()) {
		paths.insert(paths.begin(), f.consolePath);
		f.consoleFont = CreateWithPaths(paths, f.consoleSize, 6, 0);
		if (f.consoleFont) { return; }
		f.consolePath.clear();
	}
	f.consoleFont = f.consoleSize == kDefaultFontSize ? f.defaultFont : CreateWithPaths(f.defaultPaths, f.consoleSize, 6, 0);
}

// コンソール風のフォント (スキンの画面の大きさが変わっていれば作り直す)
const std::shared_ptr<FontData>& ConsoleFont() {
	Fonts& f = F();
	if (f.consoleFont && f.consoleSize != ConsoleLineHeight()) { MakeConsoleFont(); }
	return f.consoleFont;
}

} // namespace

bool SetConsoleFont(const std::string& spec, std::string& result) {
	Fonts& f = F();
	if (!EnsureLibrary()) { return false; }
	const std::string trimmed = [&] {
		const size_t first = spec.find_first_not_of(" \t");
		const size_t last = spec.find_last_not_of(" \t");
		return first == std::string::npos ? std::string() : spec.substr(first, last - first + 1);
	}();
	std::string chosen;
	bool ok = true;
	if (trimmed.empty()) {
		chosen = FindConsoleFont();
	}
	else {
		chosen = ResolveFontSpec(trimmed);
		if (chosen.empty()) {
			ok = false;
			chosen = FindConsoleFont();
		}
	}
	const std::string before = std::exchange(f.consolePath, chosen);
	MakeConsoleFont();
	if (!chosen.empty() && f.consolePath.empty() && !trimmed.empty()) { ok = false; } // (ファイルはあったが開けなかった)
	result = f.consolePath;
	if (f.consolePath != before) { ReloadUiFonts(); } // (開いている設定画面の、設定の名前の文字も変える)
	Log("console font: " + (result.empty() ? std::string("(default font)") : result));
	return ok;
}

int ConsoleLineHeight() { return std::max(kDefaultFontSize, (int)std::lround(kDefaultFontSize * ScreenHeight() / 720.0)); }

void DrawConsoleString(float x, float y, const std::string& text, Color color) {
	if (const auto& font = ConsoleFont()) { DrawWith(*font, x, y, text, color, 0); }
}

int ConsoleStringWidth(const std::string& text) {
	const auto& font = ConsoleFont();
	return font ? WidthWith(*font, text) : 0;
}

} // namespace gfx
} // namespace tmg
