#include "Util/ChildProcess.h"
#include "Util/Encoding.h"
#include <condition_variable>
#ifdef _WIN32
#include <cwctype>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

namespace tmg {

ChildProcess::~ChildProcess() {
	Terminate();
	Close();
}

// ------------------------------------------------------------
// 引数の文字列
// ------------------------------------------------------------

std::wstring ChildProcess::QuoteWindowsArgument(const std::wstring& arg) {
	if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) { return arg; }
	std::wstring quoted = L"\"";
	size_t backslashes = 0; // まだ書いていない '\' の数 ('"' の前かどうかで書き方が変わる)
	for (const wchar_t c : arg) {
		if (c == L'\\') {
			++backslashes;
			continue;
		}
		if (c == L'"') {
			quoted.append(backslashes * 2 + 1, L'\\'); // '\' は 2 倍、'"' は \" にする
		}
		else {
			quoted.append(backslashes, L'\\');         // '"' の前でなければ '\' はそのまま
		}
		quoted += c;
		backslashes = 0;
	}
	quoted.append(backslashes * 2, L'\\'); // 閉じる '"' の前の '\' も 2 倍
	quoted += L'"';
	return quoted;
}

std::optional<std::wstring> ChildProcess::WindowsCommandLine(const Arguments& argv) {
	if (argv.empty() || argv[0].empty() || argv[0].find('"') != std::string::npos) { return std::nullopt; }
	// argv[0] (実行ファイル) は CreateProcessW と CRT が "…" の中を '\' の扱いなしで読むので、囲むだけにする
	std::wstring line = L"\"" + Encoding::Utf8ToWide(argv[0]) + L"\"";
	for (size_t i = 1; i < argv.size(); ++i) {
		line += L' ';
		line += QuoteWindowsArgument(Encoding::Utf8ToWide(argv[i]));
	}
	return line;
}

ChildProcess::Arguments ChildProcess::SplitArguments(const std::string& text) {
	Arguments args;
	std::string current;
	bool inArgument = false; // 引数を読んでいる途中 ("" だけの空の引数もある)
	bool inQuotes = false;
	size_t i = 0;
	while (i < text.size()) {
		const char c = text[i];
		if (!inQuotes && (c == ' ' || c == '\t' || c == '\r' || c == '\n')) {
			if (inArgument) {
				args.push_back(std::move(current));
				current.clear();
				inArgument = false;
			}
			++i;
			continue;
		}
		inArgument = true;
		if (c == '\\') {
			size_t count = 0;
			while (i < text.size() && text[i] == '\\') { ++count; ++i; }
			if (i < text.size() && text[i] == '"') {
				// '"' の前の '\' は 2 つで 1 つ。奇数なら最後の 1 つは '"' をそのまま書く印
				current.append(count / 2, '\\');
				if (count % 2 == 1) {
					current += '"';
					++i;
				}
			}
			else {
				current.append(count, '\\');
			}
			continue;
		}
		if (c == '"') {
			if (inQuotes && i + 1 < text.size() && text[i + 1] == '"') {
				current += '"'; // "…" の中の "" は '"' (MSVC の CRT と同じ)
				i += 2;
				continue;
			}
			inQuotes = !inQuotes;
			++i;
			continue;
		}
		current += c;
		++i;
	}
	if (inArgument) { args.push_back(std::move(current)); }
	return args;
}

#ifndef _WIN32
// ---- Windows 以外: CreateProcessW とジョブオブジェクトの代わりに posix_spawnp とプロセスグループを使う ----

namespace {

// argv をそのまま起動する (シェルを通さない)。子は新しいプロセスグループに入れ、SIGPIPE は既定の動作に戻す
bool Spawn(const ChildProcess::Arguments& argv, const posix_spawn_file_actions_t& actions, pid_t& pid) {
	if (argv.empty() || argv[0].empty()) { return false; }
	std::vector<char*> args;
	for (const auto& arg : argv) {
		if (arg.find('\0') != std::string::npos) { return false; } // 途中で切れてしまう引数は渡さない
		args.push_back(const_cast<char*>(arg.c_str()));
	}
	args.push_back(nullptr);

	posix_spawnattr_t attributes;
	if (posix_spawnattr_init(&attributes) != 0) { return false; }
	sigset_t defaults;
	sigemptyset(&defaults);
	sigaddset(&defaults, SIGPIPE); // 親は SIGPIPE を無視している (StartWithInput)。無視の設定は exec の後も残るので戻す
	sigset_t mask;
	sigemptyset(&mask);
	posix_spawnattr_setsigdefault(&attributes, &defaults);
	posix_spawnattr_setsigmask(&attributes, &mask);
	posix_spawnattr_setpgroup(&attributes, 0);
	posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);
	const int result = posix_spawnp(&pid, args[0], &actions, &attributes, args.data(), environ);
	posix_spawnattr_destroy(&attributes);
	return result == 0;
}

} // namespace

bool ChildProcess::StartDetached(const Arguments& argv) {
	// (新しいプロセスグループに入れるので、このプロセスのグループに送られるシグナルは届かない。終わった子は init が引き取る)
	posix_spawn_file_actions_t actions;
	posix_spawn_file_actions_init(&actions);
	pid_t pid = -1;
	const bool spawned = Spawn(argv, actions, pid);
	posix_spawn_file_actions_destroy(&actions);
	return spawned;
}

bool ChildProcess::Start(const Arguments& argv) {
	Close();

	int pipeFds[2];
	if (pipe2(pipeFds, O_CLOEXEC) != 0) { return false; }
	// 子: 標準入力は空、標準出力・標準エラーはパイプへ
	posix_spawn_file_actions_t actions;
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
	posix_spawn_file_actions_adddup2(&actions, pipeFds[1], STDOUT_FILENO);
	posix_spawn_file_actions_adddup2(&actions, pipeFds[1], STDERR_FILENO);
	pid_t pid = -1;
	const bool spawned = Spawn(argv, actions, pid);
	posix_spawn_file_actions_destroy(&actions);

	close(pipeFds[1]); // 子だけが持つ (子が終われば読み込み側が EOF になる)
	if (!spawned) {
		close(pipeFds[0]);
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		pid_ = pid;
		exited_ = false;
		exitCode_ = (unsigned long)-1;
	}
	readFd_ = pipeFds[0];
	buffer_.clear();
	return true;
}

bool ChildProcess::StartWithInput(const Arguments& argv, const std::filesystem::path& logPath, unsigned long pipeBytes) {
	Close();
	// 子が先に終わってから書き込むと SIGPIPE でゲームごと終わるので、書き込みの失敗 (EPIPE) として受け取る
	std::signal(SIGPIPE, SIG_IGN);

	int pipeFds[2];
	if (pipe2(pipeFds, O_CLOEXEC) != 0) { return false; }
	if (pipeBytes > 0) { fcntl(pipeFds[1], F_SETPIPE_SZ, (int)pipeBytes); } // 大きすぎて断られても既定の大きさで続ける
	int logFd = open(logPath.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (logFd < 0) { logFd = open("/dev/null", O_WRONLY | O_CLOEXEC); }

	posix_spawn_file_actions_t actions;
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_adddup2(&actions, pipeFds[0], STDIN_FILENO);
	if (logFd >= 0) {
		posix_spawn_file_actions_adddup2(&actions, logFd, STDOUT_FILENO);
		posix_spawn_file_actions_adddup2(&actions, logFd, STDERR_FILENO);
	}
	pid_t pid = -1;
	const bool spawned = Spawn(argv, actions, pid);
	posix_spawn_file_actions_destroy(&actions);

	close(pipeFds[0]); // 子だけが持つ (こちらが書き込み側を閉じると子が入力の終わりを受け取る)
	if (logFd >= 0) { close(logFd); }
	if (!spawned) {
		close(pipeFds[1]);
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		pid_ = pid;
		exited_ = false;
		exitCode_ = (unsigned long)-1;
	}
	writeFd_ = pipeFds[1];
	buffer_.clear();
	return true;
}

bool ChildProcess::WriteInput(std::span<const std::byte> data) {
	while (!data.empty()) {
		if (writeFd_ < 0) { return false; }
		const ssize_t written = write(writeFd_, data.data(), data.size());
		if (written < 0 && errno == EINTR) { continue; }
		if (written <= 0) { return false; }
		data = data.subspan((size_t)written);
	}
	return true;
}

void ChildProcess::CloseInput() {
	if (writeFd_ >= 0) { close(writeFd_); writeFd_ = -1; }
}

bool ChildProcess::ReadLine(std::string& line) {
	for (;;) {
		// たまっている分から 1 行取り出す
		const size_t end = buffer_.find_first_of("\r\n");
		if (end != std::string::npos) {
			line.assign(buffer_, 0, end);
			buffer_.erase(0, end + 1);
			if (line.empty()) { continue; }
			return true;
		}
		char chunk[4096];
		ssize_t got = -1;
		if (readFd_ >= 0) {
			do { got = read(readFd_, chunk, sizeof(chunk)); } while (got < 0 && errno == EINTR);
		}
		if (got <= 0) {
			// 出力の終わり: 残りがあればそれが最後の行
			if (buffer_.empty()) { return false; }
			line.swap(buffer_);
			buffer_.clear();
			return true;
		}
		buffer_.append(chunk, (size_t)got);
	}
}

unsigned long ChildProcess::Wait() {
	pid_t pid = -1;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (exited_) { return exitCode_; }
		pid = pid_;
	}
	if (pid <= 0) { return (unsigned long)-1; }
	// 終わるまで待つが、まだ片付けない (片付けるまでは pid が別のプロセスに使われないので、Terminate が間違って別のものを止めない)
	siginfo_t info{};
	int waited = -1;
	do { waited = waitid(P_PID, (id_t)pid, &info, WEXITED | WNOWAIT); } while (waited < 0 && errno == EINTR);

	std::lock_guard<std::mutex> lock(mutex_);
	if (exited_) { return exitCode_; } // ほかのスレッドの Wait が先に片付けた
	int status = 0;
	pid_t result = -1;
	do { result = waitpid(pid, &status, 0); } while (result < 0 && errno == EINTR);
	exited_ = true;
	if (result < 0) { exitCode_ = (unsigned long)-1; }
	else if (WIFEXITED(status)) { exitCode_ = (unsigned long)WEXITSTATUS(status); }
	else { exitCode_ = 1; } // シグナルで終わった (TerminateProcess(…, 1) と同じ値にする)
	return exitCode_;
}

void ChildProcess::Terminate() {
	std::lock_guard<std::mutex> lock(mutex_);
	if (pid_ > 0 && !exited_) { kill(-pid_, SIGKILL); } // プロセスグループごと (起動した子プロセスも)
}

void ChildProcess::Close() {
	CloseInput();
	if (readFd_ >= 0) { close(readFd_); readFd_ = -1; }
	bool running = false;
	{
		// Windows でジョブを閉じたとき (KILL_ON_JOB_CLOSE) と同じく、残っていれば終わらせてから片付ける
		std::lock_guard<std::mutex> lock(mutex_);
		running = pid_ > 0 && !exited_;
		if (running) { kill(-pid_, SIGKILL); }
	}
	if (running) { Wait(); }
	std::lock_guard<std::mutex> lock(mutex_);
	pid_ = -1;
	exited_ = false;
	exitCode_ = (unsigned long)-1;
}

#else

namespace {

// .bat / .cmd は CreateProcessW が cmd.exe に解釈させる (引数の % や & がコマンドになる) ので起動しない
bool IsBatchFile(const std::string& program) {
	std::wstring extension = Encoding::ToPath(program).extension().wstring();
	for (auto& c : extension) { c = (wchar_t)towlower(c); }
	return extension == L".bat" || extension == L".cmd";
}

} // namespace

bool ChildProcess::StartDetached(const Arguments& argv) {
	const std::optional<std::wstring> commandLine = WindowsCommandLine(argv);
	if (!commandLine || IsBatchFile(argv[0])) { return false; }
	STARTUPINFOW startup{};
	startup.cb = sizeof(startup);
	PROCESS_INFORMATION info{};
	// このプロセスを起動したものが、終わるときに子も終わらせるジョブに入れていれば、そこから外す (外せなければ、そのまま起動する)
	std::wstring buffer = *commandLine; // (CreateProcessW は書き換え可能な文字列を受け取る)
	BOOL created = CreateProcessW(nullptr, buffer.data(), nullptr, nullptr, FALSE, CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, &startup, &info);
	if (!created) {
		buffer = *commandLine;
		created = CreateProcessW(nullptr, buffer.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &info);
	}
	if (!created) { return false; }
	CloseHandle(info.hThread);
	CloseHandle(info.hProcess);
	return true;
}

bool ChildProcess::Start(const Arguments& argv) {
	Close();
	const std::optional<std::wstring> commandLine = WindowsCommandLine(argv);
	if (!commandLine || IsBatchFile(argv[0])) { return false; }

	SECURITY_ATTRIBUTES inherit{};
	inherit.nLength = sizeof(inherit);
	inherit.bInheritHandle = TRUE;

	// 標準出力・標準エラー → パイプ (子に渡す書き込み側だけ継承させる)
	HANDLE readPipe = nullptr;
	HANDLE writePipe = nullptr;
	if (!CreatePipe(&readPipe, &writePipe, &inherit, 0)) { return false; }
	SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
	// 標準入力は空 (NUL)
	HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);

	// 子プロセスごと終わらせられるよう、ジョブに入れてから動かし始める
	HANDLE job = CreateJobObjectW(nullptr, nullptr);
	if (job != nullptr) {
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
		limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
	}

	STARTUPINFOW startup{};
	startup.cb = sizeof(startup);
	startup.dwFlags = STARTF_USESTDHANDLES;
	startup.hStdInput = nul;
	startup.hStdOutput = writePipe;
	startup.hStdError = writePipe;
	PROCESS_INFORMATION info{};
	std::wstring buffer = *commandLine; // CreateProcessW は書き換え可能な文字列を受け取る
	const BOOL created = CreateProcessW(nullptr, buffer.data(), nullptr, nullptr, TRUE,
		CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &info);

	CloseHandle(writePipe); // 子だけが持つ (子が終われば読み込み側が EOF になる)
	if (nul != INVALID_HANDLE_VALUE) { CloseHandle(nul); }
	if (!created) {
		CloseHandle(readPipe);
		if (job != nullptr) { CloseHandle(job); }
		return false;
	}
	if (job != nullptr) { AssignProcessToJobObject(job, info.hProcess); }
	ResumeThread(info.hThread);
	CloseHandle(info.hThread);

	{
		std::lock_guard<std::mutex> lock(mutex_);
		process_ = info.hProcess;
		job_ = job;
		exited_ = false;
		exitCode_ = (unsigned long)-1;
	}
	readPipe_ = readPipe;
	buffer_.clear();
	return true;
}

bool ChildProcess::StartWithInput(const Arguments& argv, const std::filesystem::path& logPath, unsigned long pipeBytes) {
	Close();
	const std::optional<std::wstring> commandLine = WindowsCommandLine(argv);
	if (!commandLine || IsBatchFile(argv[0])) { return false; }

	SECURITY_ATTRIBUTES inherit{};
	inherit.nLength = sizeof(inherit);
	inherit.bInheritHandle = TRUE;

	// 標準入力 ← パイプ (子に渡す読み込み側だけ継承させる)
	HANDLE childInput = nullptr;
	HANDLE writePipe = nullptr;
	if (!CreatePipe(&childInput, &writePipe, &inherit, pipeBytes)) { return false; }
	SetHandleInformation(writePipe, HANDLE_FLAG_INHERIT, 0);
	// 標準出力・標準エラー → ファイル (追記)
	HANDLE log = CreateFileW(logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (log == INVALID_HANDLE_VALUE) {
		log = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);
	}

	HANDLE job = CreateJobObjectW(nullptr, nullptr);
	if (job != nullptr) {
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
		limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
	}

	STARTUPINFOW startup{};
	startup.cb = sizeof(startup);
	startup.dwFlags = STARTF_USESTDHANDLES;
	startup.hStdInput = childInput;
	startup.hStdOutput = log;
	startup.hStdError = log;
	PROCESS_INFORMATION info{};
	std::wstring buffer = *commandLine;
	const BOOL created = CreateProcessW(nullptr, buffer.data(), nullptr, nullptr, TRUE,
		CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &info);

	CloseHandle(childInput); // 子だけが持つ (こちらが書き込み側を閉じると子が入力の終わりを受け取る)
	if (log != INVALID_HANDLE_VALUE) { CloseHandle(log); }
	if (!created) {
		CloseHandle(writePipe);
		if (job != nullptr) { CloseHandle(job); }
		return false;
	}
	if (job != nullptr) { AssignProcessToJobObject(job, info.hProcess); }
	ResumeThread(info.hThread);
	CloseHandle(info.hThread);

	{
		std::lock_guard<std::mutex> lock(mutex_);
		process_ = info.hProcess;
		job_ = job;
		exited_ = false;
		exitCode_ = (unsigned long)-1;
	}
	writePipe_ = writePipe;
	buffer_.clear();
	return true;
}

bool ChildProcess::WriteInput(std::span<const std::byte> data) {
	while (!data.empty()) {
		if (writePipe_ == nullptr) { return false; }
		const DWORD chunk = (DWORD)(std::min)(data.size(), (size_t)(1 << 30));
		DWORD written = 0;
		if (!WriteFile((HANDLE)writePipe_, data.data(), chunk, &written, nullptr) || written == 0) { return false; }
		data = data.subspan(written);
	}
	return true;
}

void ChildProcess::CloseInput() {
	if (writePipe_ != nullptr) { CloseHandle((HANDLE)writePipe_); writePipe_ = nullptr; }
}

bool ChildProcess::ReadLine(std::string& line) {
	for (;;) {
		// たまっている分から 1 行取り出す
		const size_t end = buffer_.find_first_of("\r\n");
		if (end != std::string::npos) {
			line.assign(buffer_, 0, end);
			buffer_.erase(0, end + 1);
			if (line.empty()) { continue; }
			return true;
		}
		char chunk[4096];
		DWORD read = 0;
		if (readPipe_ == nullptr || !ReadFile((HANDLE)readPipe_, chunk, sizeof(chunk), &read, nullptr) || read == 0) {
			// 出力の終わり: 残りがあればそれが最後の行
			if (buffer_.empty()) { return false; }
			line.swap(buffer_);
			buffer_.clear();
			return true;
		}
		buffer_.append(chunk, read);
	}
}

unsigned long ChildProcess::Wait() {
	HANDLE process = nullptr;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (exited_) { return exitCode_; }
		process = (HANDLE)process_;
	}
	if (process == nullptr) { return (unsigned long)-1; }
	// (ハンドルは Close まで閉じないので、ほかのスレッドが同時に待っても同じ結果になる)
	WaitForSingleObject(process, INFINITE);
	DWORD code = (DWORD)-1;
	GetExitCodeProcess(process, &code);
	std::lock_guard<std::mutex> lock(mutex_);
	exited_ = true;
	exitCode_ = code;
	return exitCode_;
}

void ChildProcess::Terminate() {
	std::lock_guard<std::mutex> lock(mutex_);
	if (job_ != nullptr) { TerminateJobObject((HANDLE)job_, 1); }
	else if (process_ != nullptr && !exited_) { TerminateProcess((HANDLE)process_, 1); }
}

void ChildProcess::Close() {
	CloseInput();
	if (readPipe_ != nullptr) { CloseHandle((HANDLE)readPipe_); readPipe_ = nullptr; }
	std::lock_guard<std::mutex> lock(mutex_);
	if (process_ != nullptr) { CloseHandle((HANDLE)process_); process_ = nullptr; }
	if (job_ != nullptr) { CloseHandle((HANDLE)job_); job_ = nullptr; } // (KILL_ON_JOB_CLOSE で残った子も終わる)
	exited_ = false;
	exitCode_ = (unsigned long)-1;
}
#endif

std::vector<std::optional<unsigned long>> ChildProcess::RunAll(const std::vector<Arguments>& commands, std::chrono::milliseconds timeout) {
	const size_t count = commands.size();
	std::vector<std::unique_ptr<ChildProcess>> processes;
	std::vector<char> started(count, 0);
	for (size_t i = 0; i < count; ++i) {
		processes.push_back(std::make_unique<ChildProcess>());
		if (!commands[i].empty()) { started[i] = processes[i]->Start(commands[i]) ? 1 : 0; }
	}
	// (1 つずつ、出力を読み切ってから終わりを待つ。読まないと、出力の多いものがパイプが詰まって止まる)
	std::vector<std::optional<unsigned long>> codes(count);
	std::mutex finishedMutex;
	std::condition_variable finishedSignal;
	size_t finished = 0;
	std::vector<std::thread> readers;
	for (size_t i = 0; i < count; ++i) {
		if (!started[i]) {
			++finished;
			continue;
		}
		readers.emplace_back([&, i] {
			std::string line;
			while (processes[i]->ReadLine(line)) {}
			const unsigned long code = processes[i]->Wait();
			std::lock_guard<std::mutex> lock(finishedMutex);
			codes[i] = code;
			++finished;
			finishedSignal.notify_all();
		});
	}
	{
		std::unique_lock<std::mutex> lock(finishedMutex);
		if (!finishedSignal.wait_for(lock, timeout, [&] { return finished == count; })) {
			for (auto& process : processes) { process->Terminate(); } // 返事の無いものを止める
		}
	}
	for (std::thread& reader : readers) { reader.join(); }
	return codes;
}

} // namespace tmg
