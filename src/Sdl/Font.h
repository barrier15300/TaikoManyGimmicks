#pragma once
// SDL3 のラッパー: フォント (FreeType)
//
// 使った文字の画像を 1024x1024 の画像に詰めて覚えておく。フォントに無い文字は既定のフォントで描く。
// 既定のフォント (gfx::DrawString など) は日本語を表示できるフォントを次の順に探す:
//   1. 環境変数 TMG_FONT (ファイルのパス)
//   2. Windows: Windows のフォントフォルダの MS ゴシック・メイリオ・游ゴシック
//      それ以外: fontconfig で日本語に対応したフォント、よくある場所 (Noto CJK・IPA など)
#include "Sdl/Graphics.h"

#include <memory>
#include <string>

namespace tmg {

namespace sdl { struct FontData; }

class Font {
public:
	Font() = default;

	// 名前 (AddFile で登録したフォントのファミリー名・フルネーム) のフォントを作る。
	// 見つからなければ既定のフォント。size: 1 行の高さ (px)。thick: 太さ (標準 6。それより大きいと太らせる)。edge: 縁の太さ (px。0 なら縁なし)
	static Font Create(const std::string& name, int size, int thick, int edge);
	// フォントファイル (.ttf / .otf / .ttc) を登録する (Create の名前で使えるようにする)
	static bool AddFile(const std::string& path);

	bool IsValid() const { return data_ != nullptr; }
	explicit operator bool() const { return IsValid(); }
	void Reset() { data_.reset(); }

	// 文字の間隔 (px) を足す
	void SetSpace(int space) const;
	// 文字列の幅 (px。複数行なら一番長い行)
	int Width(const std::string& text) const;
	// (x, y) を左上にして描く。edgeColor は縁の色 (縁のあるフォントのとき)
	void Draw(float x, float y, const std::string& text, Color color, Color edgeColor = 0) const;

private:
	explicit Font(std::shared_ptr<sdl::FontData> data) : data_(std::move(data)) {}
	std::shared_ptr<sdl::FontData> data_;
};

} // namespace tmg
