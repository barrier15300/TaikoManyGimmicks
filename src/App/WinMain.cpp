#include "App/Application.h"

#ifndef _WIN32
// エントリポイント (Windows 以外)。コマンドライン引数は SDL3 のラッパーに覚えさせ、
// Application::ParseCommandLine がそこから読む (Windows では GetCommandLineW から UTF-8 にする)。
int main(int argc, char** argv) {
	tmg::sys::SetCommandLine(argc, argv);
	tmg::Application app;
	return app.Run();
}
#else
#ifdef _DEBUG
#include <crtdbg.h>
#endif
// エントリポイント。Windows が要求する唯一のグローバル関数。
int WINAPI WinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPSTR, _In_ int) {
#ifdef _DEBUG
	// (動作確認用: TMG_TEST_NODIALOG があれば、assert などの失敗を、窓を出さずに標準エラーへ書いて終わる)
	if (std::getenv("TMG_TEST_NODIALOG") != nullptr) {
		_set_error_mode(_OUT_TO_STDERR);
		for (const int type : { _CRT_WARN, _CRT_ERROR, _CRT_ASSERT }) {
			_CrtSetReportMode(type, _CRTDBG_MODE_FILE);
			_CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
		}
		_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
	}
#endif
	tmg::Application app;
	return app.Run();
}
#endif
