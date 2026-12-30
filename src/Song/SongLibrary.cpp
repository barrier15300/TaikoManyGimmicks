#include "Song/SongLibrary.h"
#include "Song/GenreIni.h"
#include "Chart/ChartInfo.h"
#include "Chart/ChartHeader.h"
#include "Config/GameConfig.h"
#include "Core/Dialog.h"
#include "Util/Encoding.h"

namespace tmg {

// ------------------------------------------------------------
// 走査
// ------------------------------------------------------------

void SongLibrary::Scan(const std::vector<std::filesystem::path>& folders, bool quiet) {
	const std::string dropped = dropped_ ? songs_[(size_t)dropped_->songIndex].path : std::string();
	songs_.clear();
	roots_.clear();
	dropped_.reset();
	++generation_;
	ScanFolders(folders, quiet);
	// (落とされた譜面は、読み直しても残す。もう読めなければ外す)
	if (dropped.empty()) { return; }
	if (std::optional<SongData> song = ReadSong(dropped)) { AddDropped(std::move(*song)); }
}

SongData* SongLibrary::FindFile(const std::string& path) {
	const auto same = std::find_if(songs_.begin(), songs_.end(), [&](const SongData& song) { return song.path == path; });
	if (same != songs_.end()) { return &*same; }

	// 書き方の違うパス (一覧は Songs/… 、落としたものは絶対パスなど)。ファイルを開いて比べるのは、名前が同じものだけ
	const std::filesystem::path file = Encoding::ToPath(path);
	const std::filesystem::path name = file.filename();
	for (SongData& song : songs_) {
		const std::filesystem::path other = Encoding::ToPath(song.path);
		std::error_code error;
		if (other.filename() == name && std::filesystem::equivalent(other, file, error)) { return &song; }
	}
	return nullptr;
}

std::string SongLibrary::AddDropped(SongData song) {
	if (SongData* item = FindFile(song.path)) {
		song.path = item->path;
		*item = std::move(song); // (今のヘッダーのものに)
		return item->path;
	}
	std::string path = song.path;
	if (!dropped_) {
		songs_.emplace_back();
		dropped_.emplace().songIndex = (int)songs_.size() - 1;
	}
	songs_[(size_t)dropped_->songIndex] = std::move(song);
	++generation_;
	return path;
}

void SongLibrary::Refresh(const std::string& path, const ChartInfo& info) {
	if (SongData* song = FindFile(path)) { *song = FromInfo(song->path, info); }
}

void SongLibrary::ScanFolders(const std::vector<std::filesystem::path>& folders, bool quiet) {

	// 指定したフォルダを順に読む (どれも同じ一覧の一番上に並ぶ)。無いフォルダは知らせて飛ばす
	ScanState state;
	std::vector<std::string> missing;
	for (const std::filesystem::path& root : folders) {
		std::error_code error;
		if (!std::filesystem::is_directory(root, error)) {
			missing.push_back(Encoding::FromPath(root));
			continue;
		}
		std::error_code canonicalError;
		const std::filesystem::path canonicalRoot = std::filesystem::canonical(root, canonicalError);
		if (!canonicalError) { state.ancestors.push_back(canonicalRoot); }
		ScanDirectory(root, roots_, SongBox(), state);
		if (!canonicalError) { state.ancestors.pop_back(); }
	}
	if (folders.empty() || missing.size() == folders.size()) {
		Dialog::Notify(lang_.Tr("譜面のフォルダがありません。\n設定「譜面のフォルダ」(SongFolders) を確かめるか、exe と同じフォルダに「Songs」フォルダを作って、譜面を入れてください"), "WARNING", quiet);
		return;
	}
	if (!missing.empty()) {
		std::string list;
		for (const std::string& path : missing) { list += "\n" + path; }
		Dialog::Notify(lang_.Format("譜面のフォルダ (SongFolders) のうち、次のフォルダがありません (読み込みませんでした):{0}", list), "WARNING", quiet);
	}

	ReportFailures(state.failures, quiet);
	// シンボリックリンクの輪・読めないフォルダ (読める分だけで一覧を作る)
	auto listOf = [this](const std::vector<std::string>& paths) {
		constexpr size_t kMaxShown = 10;
		std::string text;
		for (size_t i = 0; i < paths.size() && i < kMaxShown; ++i) { text += "\n" + paths[i]; }
		if (paths.size() > kMaxShown) { text += lang_.Format("\nほか {0} 件", paths.size() - kMaxShown); }
		return text;
	};
	if (!state.loops.empty()) {
		Dialog::Notify(lang_.Format("Songs フォルダの中に、シンボリックリンクの輪 (自分を含むフォルダへのリンク) があります。\n"
			"リンクの先は読み込みませんでした:{0}", listOf(state.loops)), "WARNING", quiet);
	}
	if (!state.unreadable.empty()) {
		Dialog::Notify(lang_.Format("Songs フォルダの中に、読めないフォルダがあります (読める分だけ読み込みました):{0}", listOf(state.unreadable)), "WARNING", quiet);
	}
	if (!state.badEnvironments.empty()) {
		std::string names;
		for (const GameEnvironment environment : GameConfig::Environments) { names += (names.empty() ? "" : " / ") + std::string(GameConfig::EnvironmentName(environment)); }
		Dialog::Notify(lang_.Format("genre.ini の EnvironmentMode に、使えない値が書いてあります (書いていないものとして扱います。使える値: {0}):{1}", names, listOf(state.badEnvironments)), "WARNING", quiet);
	}
	if (songs_.empty()) {
		Dialog::Notify(lang_.Tr("譜面が 1 つもありません。\nSongs フォルダに、譜面 (.tja・.tmg) と曲のファイルを入れてから、起動し直すか、曲の一覧を読み直してください"), "WARNING", quiet);
	}
}

// 読めなかった譜面を知らせる: ダイアログには先頭の数件を理由つきで出し、全件は ErrorLogPath に書く。
// 読めなかった譜面が無ければ、前に書いたログを消す (古い一覧が残って紛らわしくならないように)
void SongLibrary::ReportFailures(const std::vector<std::string>& failures, bool quiet) const {
	std::error_code error;
	const std::filesystem::path logPath = Encoding::ToPath(ErrorLogPath);
	if (failures.empty()) {
		std::filesystem::remove(logPath, error);
		return;
	}
	bool logged = false;
	{
		std::ofstream log(logPath, std::ios::out | std::ios::trunc | std::ios::binary);
		if (log) {
			log << lang_.Format("Songs フォルダの中で読み込めなかった譜面: {0} 件\n", failures.size());
			for (const std::string& failure : failures) { log << "\n" << failure << "\n"; }
			logged = (bool)log;
		}
	}
	constexpr size_t kMaxShown = 5;
	std::string text = lang_.Format("一部譜面ファイルの読み込みに失敗しました\n失敗した数: {0}\n", failures.size());
	for (size_t i = 0; i < failures.size() && i < kMaxShown; ++i) { text += "\n" + failures[i] + "\n"; }
	if (failures.size() > kMaxShown) { text += lang_.Format("\nほか {0} 件", failures.size() - kMaxShown) + "\n"; }
	if (logged) { text += lang_.Format("\nすべての一覧は {0} に書きました", ErrorLogPath); }
	Dialog::Notify(text, "WARNING", quiet);
}

namespace {

// 同じフォルダーの中の a が b より名前の順で前か
bool NameBefore(const std::filesystem::path& a, const std::filesystem::path& b) {
	using Char = std::filesystem::path::value_type;
	const auto order = [](Char c) { return (std::uint32_t)(std::make_unsigned_t<Char>)(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c); };
	const auto& x = a.native();
	const auto& y = b.native();
	const auto compared = std::lexicographical_compare_three_way(x.begin(), x.end(), y.begin(), y.end(), [&](Char p, Char q) { return order(p) <=> order(q); });
	return compared != 0 ? compared < 0 : x < y;
}

} // namespace

void SongLibrary::ScanDirectory(const std::filesystem::path& directory, std::vector<SongBox>& out, const SongBox& colorSource, ScanState& state) {
	if (auto ini = GenreIni::Read(directory)) {
		SongBox box;
		box.genre = std::make_unique<SongGenre>();
		SongGenre& genre = *box.genre;
		genre.name = ini->name.empty() ? Encoding::FromPath(directory.filename()) : std::move(ini->name);
		genre.caption = std::move(ini->caption);
		genre.folder = directory;
		if (ini->color) {
			// 加算色 ((値 - 128) * 2)
			auto add = [&](int shift) { return ((int)((*ini->color >> shift) & 0xFF) - 128) * 2; };
			genre.addR = add(16);
			genre.addG = add(8);
			genre.addB = add(0);
		}
		if (!ini->badEnvironment.empty()) { state.badEnvironments.push_back(Encoding::FromPath(directory / GenreIni::FileName) + ": " + ini->badEnvironment); }
		box.addR = genre.addR;
		box.addG = genre.addG;
		box.addB = genre.addB;
		ScanContents(directory, genre.children, box, state);
		out.push_back(std::move(box));
		return;
	}
	ScanContents(directory, out, colorSource, state);
}

void SongLibrary::ScanContents(const std::filesystem::path& directory, std::vector<SongBox>& out, const SongBox& colorSource, ScanState& state) {
	// (directory_iterator の例外は受けずに error_code で知る。範囲 for の ++ は例外を投げるので使わない)
	std::error_code error;
	std::vector<std::filesystem::directory_entry> entries;
	std::filesystem::directory_iterator it(directory, error);
	for (const std::filesystem::directory_iterator end; !error && it != end; it.increment(error)) { entries.push_back(*it); }
	// 名前の順に並べる (NTFS と同じく、英字の大文字・小文字を区別しない順)。Linux や共有フォルダーでは、フォルダーを読んだ順が決まっていない
	std::sort(entries.begin(), entries.end(), [](const std::filesystem::directory_entry& a, const std::filesystem::directory_entry& b) { return NameBefore(a.path(), b.path()); });
	for (const std::filesystem::directory_entry& entry : entries) {
		std::error_code entryError;
		if (!entry.is_directory(entryError)) {
			AddSong(entry.path(), out, colorSource, state);
			continue;
		}
		// シンボリックリンクの輪: 実体が、たどってきたフォルダ (今読んでいるフォルダとその親) か、それを含むフォルダ
		// (Songs/link -> .. など) なら、その先を読むといつかまた同じフォルダに来るので読まない
		const std::filesystem::path real = std::filesystem::canonical(entry.path(), entryError);
		if (entryError) {
			state.unreadable.push_back(Encoding::FromPath(entry.path()));
			continue;
		}
		auto contains = [&real](const std::filesystem::path& folder) {
			// folder が real か、real の中にある (パスの要素で比べる)
			auto r = real.begin();
			auto f = folder.begin();
			for (; r != real.end(); ++r, ++f) {
				if (f == folder.end() || *r != *f) { return false; }
			}
			return true;
		};
		if (std::any_of(state.ancestors.begin(), state.ancestors.end(), contains)) {
			state.loops.push_back(Encoding::FromPath(entry.path()) + " -> " + Encoding::FromPath(real));
			continue;
		}
		state.ancestors.push_back(real);
		ScanDirectory(entry.path(), out, colorSource, state);
		state.ancestors.pop_back();
	}
	if (error) { state.unreadable.push_back(Encoding::FromPath(directory)); }
}

bool SongLibrary::AddSong(const std::filesystem::path& file, std::vector<SongBox>& out, const SongBox& colorSource, ScanState& state) {
	if (!ChartFormatOf(file)) { return false; } // (.TJA など大文字も)
	std::string reason;
	auto song = ReadSong(Encoding::FromPath(file), &reason);
	if (!song) {
		state.failures.push_back(reason.empty() ? ChartDiagnosis(ChartError::ReadError, Encoding::FromPath(file)).Describe(lang_) : reason);
		return false;
	}
	songs_.push_back(std::move(*song));
	SongBox box;
	box.songIndex = (int)songs_.size() - 1;
	box.addR = colorSource.addR;
	box.addG = colorSource.addG;
	box.addB = colorSource.addB;
	out.push_back(std::move(box));
	return true;
}

// ------------------------------------------------------------
// 表示用の並び
// ------------------------------------------------------------

bool SongLibrary::RevealSong(const std::string& path) {
	if (dropped_ && songs_[(size_t)dropped_->songIndex].path == path) { return true; }
	return RevealSongIn(roots_, path);
}

bool SongLibrary::RevealSongIn(std::vector<SongBox>& boxes, const std::string& path) {
	for (auto& box : boxes) {
		if (box.IsGenre()) {
			if (RevealSongIn(box.genre->children, path)) {
				box.genre->open = true;
				return true;
			}
		}
		else if (box.songIndex >= 0 && box.songIndex < (int)songs_.size() && songs_[box.songIndex].path == path) {
			return true;
		}
	}
	return false;
}

std::vector<SongBox*> SongLibrary::VisibleBoxes() {
	std::vector<SongBox*> boxes;
	if (dropped_) { boxes.push_back(&*dropped_); }
	AppendVisible(roots_, boxes);
	return boxes;
}

void SongLibrary::AppendVisible(std::vector<SongBox>& boxes, std::vector<SongBox*>& out) {
	for (auto& box : boxes) {
		if (!box.IsGenre()) { continue; }
		out.push_back(&box);
		if (box.genre->open) {
			AppendVisible(box.genre->children, out);
		}
	}
	for (auto& box : boxes) {
		if (box.IsGenre()) { continue; }
		out.push_back(&box);
	}
}

// ------------------------------------------------------------
// ヘッダ
// ------------------------------------------------------------

// 譜面のヘッダとコースの有無 (ノーツは読まない)
std::optional<SongData> SongLibrary::ReadSong(const std::string& path, std::string* error) const {
	const ChartFormat format = ChartFormatOf(Encoding::ToPath(path)).value_or(ChartFormat::Tja);
	auto info = ChartInfoReader().ReadFile(path, format);
	if (!info) {
		if (error != nullptr) { *error = info.Error().Describe(lang_); }
		return std::nullopt;
	}
	return FromInfo(path, *info);
}

SongData SongLibrary::FromInfo(const std::string& path, const ChartInfo& info) {
	const bool tmg = ChartFormatOf(Encoding::ToPath(path)) == ChartFormat::Tmg;
	// タイトルの "--" / "++" は .tmg のみ、サブタイトルは両方取り除く (表示するかどうかは選曲画面では使わない)
	bool unused = true;
	SongData item;
	item.path = path;
	item.title = tmg ? ChartHeader::ReadDisplayText(info.title, unused) : info.title;
	item.subtitle = ChartHeader::ReadDisplayText(info.subtitle, unused);
	item.bpm = info.bpm;
	if (!info.wave.empty()) {
		item.wavePath = Encoding::SiblingPath(path, info.wave);
	}
	item.waveUrl = info.waveUrl;
	item.songVolume = info.songVolume.value_or(100);
	item.demoStart = info.demoStart;
	for (const auto& course : info.courses) {
		item.course[course.course] = true;
		item.level[course.course] = course.DisplayLevel();
	}
	return item;
}

} // namespace tmg
