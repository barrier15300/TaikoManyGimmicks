#pragma once
// SDL3 のラッパー: UI の文書で作る画面 (RmlUi)
//
// 画面の形と見た目は文書 (RML・RCSS。HTML・CSS に近い書き方。src/Ui) に書き、値や一覧は C++ から「データモデル」で渡す
// (文書の {{ 名前 }}・data-for・data-if・data-class・data-event-… に結び付く。値を変えたら DirtyVariable で知らせる)。
// ゲームの画面 (gfx) の中に、縁をなめらかにして描く。長さの単位 dp は SetScale の倍率で大きくなる。
// 使える飾りは Sdl/RmlInternal.h の RmlRenderer・RmlIcon のところに書いた。
//
// 文書は exe に埋め込んである (cmake/EmbedUiFiles.cmake)。環境変数 TMG_UI_DIR (フォルダ) を決めておくと、そこのファイルを読む
// (作り直さずに見た目を試すため。画面を開き直すと読み直す)

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace Rml {
class Context;
class ElementDocument;
}

namespace tmg::ui {

// 埋め込んだ文書のファイル 1 つ
class UiFile {
public:
	std::string_view name; // ファイル名 (フォルダは無い)
	std::string_view text;
};
// 文書のファイルを渡す (起動したときに 1 回。files は持ち続けるので、消えないもの)
void SetUiFiles(std::span<const UiFile> files);

class UiView {
public:
	// 文書 document (ファイル名) を開いて出す。prepare: 文書を読む前に呼ぶ (ここでデータモデルを作る)。
	// 開けなければ nullptr (ログに理由)
	static std::unique_ptr<UiView> Open(const std::string& document, const std::function<void(Rml::Context&)>& prepare);
	~UiView();
	UiView(const UiView&) = delete;
	UiView& operator=(const UiView&) = delete;

	Rml::Context& Context() const;
	Rml::ElementDocument& Document() const;

	// 1 dp を何画素にするか
	void SetScale(float scale);

	// マウス (ゲームの画面の座標)。1 ティックに 1 回渡す
	class Pointer {
	public:
		int x = -1, y = -1;
		bool left = false, right = false, middle = false; // 押しているか
		int wheel = 0; // 奥へ回した量
	};
	void SetPointer(const Pointer& pointer);

	// 文字入力欄 (<input type="text">) に入力しているか。その間、キーと文字 (IME を含む) は欄に渡る
	bool EditingText() const;
	// 入力中に押された Enter・Esc (前に呼んでから。IME の変換を決めるもの・取り消すものは除く)
	enum class TextEnd { None, Accept, Cancel };
	TextEnd TakeTextEnd();

	// 変えた値を文書に反映して、並べ直す (Draw もする。並べた後の位置を使いたいときに呼ぶ)
	void Update();
	void Draw();

private:
	class Impl;
	explicit UiView(std::unique_ptr<Impl> impl);
	std::unique_ptr<Impl> impl_;
};

} // namespace tmg::ui
