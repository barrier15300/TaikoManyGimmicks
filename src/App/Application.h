#pragma once
#include "Platform.h"
#include "Record/RecordState.h"

namespace tmg {

class GameContext;
class SceneDirector;

// アプリケーション全体の起動・終了 (旧 WinMain の初期化/終了処理)
//
//   Run()
//    ├ 設定・スキン寸法の読み込み → SDL3 の初期化 (ウィンドウ・GPU・音) → スキン・曲リスト読み込み
//    ├ メインループ (SceneDirector::Run)
//    └ 後始末
class Application {
public:
	Application();
	~Application();

	int Run();

private:
	bool Initialize();
	// 起動時の引数
	//   <譜面のパス>        … その譜面を読み込む (最初の .tja / .tmg)
	//   <演奏データのパス>  … その演奏データを録画する (.tmgreplay。/Record 名前 と同じ)
	//   --record            … 読み込んだ譜面をオート演奏で録画する (/Record auto と同じ。--record=auto とも書ける)
	//   --record=ignore     … 読み込んだ譜面を、ノーツを叩かずに録画する (/Record ignore と同じ)
	//   --editor            … 譜面制作モードで読み込み、読み終えたら譜面エディターを開く (ChartEditor)

	static inline constexpr std::string_view Title = "TaikoManyGimmicks";
	static inline constexpr std::string_view Version = "ver1.0";
	// 本体のログ (exe のフォルダに書く。起動のたびに書き直し、前の回の分は TaikoManyGimmicks.prev.log に 1 つ残す)
	static inline const std::string LogPath = "TaikoManyGimmicks.log";
	static inline const std::string WindowText
#ifdef _DEBUG
		= std::format("{} {} (Debug)", Title, Version);
#else
		= std::format("{} {}", Title, Version);
#endif

	class CommandLine {
	public:
		std::string chartPath;
		RecordState::Reservation record = RecordState::Reservation::None; // --record・--record=ignore
		bool editor = false;
		// コマンドラインから録画する (ダイアログを出さない・更新を確かめないなど)
		bool Records() const { return record != RecordState::Reservation::None; }
	};
	static CommandLine ParseCommandLine();
	void Shutdown();

	std::unique_ptr<GameContext> ctx_;
	std::unique_ptr<SceneDirector> director_;
};

} // namespace tmg
