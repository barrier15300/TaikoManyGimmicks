#pragma once
#include "PlatformBase.h"

namespace tmg {

// 外部のコマンド (yt-dlp・ffmpeg など) をウィンドウを出さずに起動する
//   Start:          標準出力・標準エラーを 1 行ずつ読む (ReadLine)。標準入力は空
//   StartWithInput: 標準入力へ書き込む (WriteInput。録画のフレームを ffmpeg へ送る)。標準出力・標準エラーはファイルへ追記する
//
// コマンドは「実行ファイル + 引数の配列」で渡し、シェル (sh・cmd.exe) を通さずに直接起動する。
// 引数に $(…)・`…`・"・;・空白・改行・日本語などがあっても、そのまま 1 つの引数として子に届く (コマンドとして解釈されない)。
//   Windows 以外: posix_spawnp (argv をそのまま渡す)
//   Windows:      CreateProcessW。引数は CommandLineToArgvW / MSVC の CRT の規則で元に戻るように囲んで 1 行にする
//                 (.bat / .cmd は cmd.exe が解釈してしまうので起動しない)
//
// 起動したプロセスはジョブオブジェクト (Windows 以外はプロセスグループ) に入れるので、Terminate するとそのプロセスが起動した
// 子プロセス (yt-dlp が呼ぶ ffmpeg など) もまとめて終わる。このオブジェクトを破棄したときも終わらせる。
// ReadLine・WriteInput・CloseInput は 1 つのスレッドから呼び、Terminate はほかのスレッドから呼んでよい
// (読み書きしている側は EOF / 書き込みの失敗になって戻る)。Wait は複数のスレッドから呼んでもよい (どれも同じ終了コードを返す)。
// Start・StartWithInput と破棄は、ほかのスレッドがこのオブジェクトを使っていないときに行う。
class ChildProcess {
public:
	// argv[0] が実行ファイル (パスか、PATH から探す名前)、それ以降が引数。どれも UTF-8
	using Arguments = std::vector<std::string>;

	ChildProcess() = default;
	~ChildProcess();
	ChildProcess(const ChildProcess&) = delete;
	ChildProcess& operator=(const ChildProcess&) = delete;

	// argv を起動する。起動できなければ false
	bool Start(const Arguments& argv);
	// argv を起動し、標準入力をパイプにする。標準出力・標準エラーは logPath へ追記する。
	// pipeBytes: パイプの大きさ (大きいほど子の処理待ちで止まりにくい)
	bool StartWithInput(const Arguments& argv, const std::filesystem::path& logPath, unsigned long pipeBytes);
	// 標準入力へ書く (全部書けるまで待つ)。子が終わっていて書けなければ false
	bool WriteInput(std::span<const std::byte> data);
	// 標準入力を閉じる (子に入力の終わりを伝える)
	void CloseInput();
	// 出力を 1 行読む ('\n' か '\r' で区切る。空行は飛ばす)。出力が終われば false
	bool ReadLine(std::string& line);
	// 終わるまで待って終了コードを返す (起動していなければ (unsigned long)-1)
	unsigned long Wait();
	// 子プロセスごと終わらせる (終わるのは待たない。待つなら Wait)
	void Terminate();

	// ---- 引数の文字列 (どの OS でも使える) ----
	// Windows のコマンドラインで arg が 1 つの引数としてそのまま読まれるように囲む (CommandLineToArgvW と MSVC の CRT の規則)
	//   空白・タブ・改行・'"' を含むか空なら "…" で囲む。'"' は \" にし、その前と閉じる '"' の前の '\' は 2 倍にする
	static std::wstring QuoteWindowsArgument(const std::wstring& arg);
	// CreateProcessW に渡すコマンドライン (argv[0] は "…" で囲むだけ。argv が空か、argv[0] が '"' を含むなら nullopt)
	static std::optional<std::wstring> WindowsCommandLine(const Arguments& argv);
	// 設定に書いた「-preset veryfast -crf 18」のような文字列を引数に分ける (シェルの展開はしない)
	// 規則は MSVC の CRT と同じ: 空白・タブで区切り、"…" の中の空白は区切らない。\" は '"'、'"' の前の \\ は '\'
	static Arguments SplitArguments(const std::string& text);

	// commands をすべて同時に起動し、出力を読み捨てて、終わるのを待つ (ffmpeg のエンコーダが使えるかを確かめるときなど)。
	// 戻り値は commands と同じ順の終了コード (引数が空のもの・起動できなかったものは nullopt)。
	// timeout を過ぎたら、終わっていないものを終わらせる (その終了コードは 0 以外になる)
	static std::vector<std::optional<unsigned long>> RunAll(const std::vector<Arguments>& commands, std::chrono::milliseconds timeout);
	// argv を起動して、待たずに手放す (ジョブ・プロセスグループの決まりから外し、このプロセスが終わっても動き続ける。
	// 標準入出力はこのプロセスのもの)。自動更新で、入れ替えたゲームを起動し直すときに使う (App/Updater)。起動できなければ false
	static bool StartDetached(const Arguments& argv);

private:
	void Close();

	std::mutex mutex_;     // Terminate (ほかのスレッド) と Wait が、起動・終了の記録 (pid_ / process_・exited_) を見るときに守る
	bool exited_ = false;  // 終わったのを見届けた (Wait)
	unsigned long exitCode_ = (unsigned long)-1;
#ifndef _WIN32
	// Windows 以外: 子は新しいプロセスグループに入れる (Terminate でグループごと終わらせる)
	int pid_ = -1;
	int readFd_ = -1;  // 標準出力・標準エラー (Start)
	int writeFd_ = -1; // 標準入力 (StartWithInput)
#else
	void* process_ = nullptr;   // HANDLE
	void* job_ = nullptr;       // HANDLE
	void* readPipe_ = nullptr;  // HANDLE
	void* writePipe_ = nullptr; // HANDLE (StartWithInput の標準入力)
#endif
	std::string buffer_;
};

} // namespace tmg
