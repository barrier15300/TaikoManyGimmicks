#pragma once
#include "Platform.h"

namespace tmg {

class Localization;

// 知らせ・確かめのダイアログを出す (ゲームの画面の中に描く。sys::ShowMessage など。選ぶまで戻らない。メインスレッドから)
class Dialog {
public:
	Dialog() = delete;
	enum class Icon { Information, Warning, Error };
	static void Show(const std::string& text, const std::string& caption, Icon icon = Icon::Information);
	// 知らせ (警告)。止めずに画面の下に出す (sys::PostNotice)。quiet なら出さずに、ログにだけ書く (コマンドラインから録画するとき)
	static void Notify(const std::string& text, const std::string& caption, bool quiet);
	// OK / キャンセルを選ばせる。OK なら true (lang: ボタンの文字の訳)
	static bool Confirm(const std::string& text, const std::string& caption, const Localization& lang);
	// エラーを出して、再試行するか (再試行 / 戻る) を選ばせる。再試行なら true (lang: ボタンの文字の訳)
	static bool AskRetry(const std::string& text, const std::string& caption, const Localization& lang);
};

} // namespace tmg
