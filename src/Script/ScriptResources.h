#pragma once
#include "Platform.h"

namespace tmg {

// スキンの要素 (Lua) が使う画像
class ScriptImage {
public:
	Texture atlas;
	std::vector<Texture> frames;
	double width = 0, height = 0; // 1 コマを描く大きさ (px)

	// コマ (0 から。無い・読めていないコマなら nullptr)
	const Texture* Frame(int index) const {
		return index >= 0 && index < (int)frames.size() && frames[(size_t)index].IsValid() ? &frames[(size_t)index] : nullptr;
	}
};

// スキンの要素 (Lua) が使うフォント
class ScriptFont {
public:
	Font font;
	int size = 0;
};

// スキンの要素 (Lua) が load に書いたものを読んで持つ
//
// 同じものは 1 回だけ読み、要素どうしで共有する。Lua には指すものだけを渡す (持つのはここ。Lua より後に捨てること)。
class ScriptResources {
public:
	// 読めなければ空の画像 (描いても何も出ない) になる。loaded に読めたかどうか
	const ScriptImage& Image(const std::string& path, int dx, int dy, std::optional<double> width, std::optional<double> height, bool& loaded);
	// file: フォントのファイル (空なら、もう登録したもの)。name が見つからなければ既定のフォントになる
	const ScriptFont& Font(const std::string& file, const std::string& name, int size, int thick, int edge, int space, bool& loaded);

private:
	std::map<std::string, std::unique_ptr<ScriptImage>> images_;
	std::map<std::string, std::unique_ptr<ScriptFont>> fonts_;
	std::set<std::string> fontFiles_; // 登録したフォントのファイル
};

} // namespace tmg
