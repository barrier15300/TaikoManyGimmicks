#include "Chart/ChartSource.h"
#include "Chart/ChartHeaderText.h"
#include "Chart/ChartSyntax.h"
#include "Util/Encoding.h"
#include "Util/Text.h"

namespace tmg {

std::optional<ChartFormat> ChartFormatOf(const std::filesystem::path& path) {
	std::wstring extension = path.extension().wstring();
	for (wchar_t& c : extension) {
		if (c >= L'A' && c <= L'Z') { c = (wchar_t)(c - L'A' + L'a'); }
	}
	if (extension == L".tja") { return ChartFormat::Tja; }
	if (extension == L".tmg") { return ChartFormat::Tmg; }
	return std::nullopt;
}

ChartResult<ChartSource> ChartSource::Load(const std::string& path, ChartFormat format, Includes includes, LoadProgress* progress) {
	ChartSource source;
	source.format_ = format;
	source.progress_ = progress;
	const std::optional<int> file = source.OpenFile(path);
	if (!file) { return ChartDiagnosis(ChartError::ReadError, path); }
	if (auto error = source.Append(*file, 0, includes)) {
		return *error;
	}
	if (progress != nullptr) { progress->ReportFiles((int)source.files_.size(), source.lineCount_); }
	source.progress_ = nullptr;
	return source;
}

ChartResult<ChartSource> ChartSource::LoadHeader(const std::string& path, ChartFormat format) {
	const std::optional<std::string> text = ChartHeaderText::Read(path);
	if (!text) { return Load(path, format, Includes::Skip); }
	const Encoding::Detection detected = Encoding::Detect(*text);
	// TITLE で決まらなければ、文字コードはファイル全体で決める (演奏のときと違う文字にならないように)。ASCII だけなら、どれでも同じ
	const bool ascii = std::all_of(text->begin(), text->end(), [](char c) { return (unsigned char)c < 0x80; });
	if (!ascii && detected.basis == Encoding::Basis::Content) { return Load(path, format, Includes::Skip); }
	return LoadText(path, Encoding::Decode(*text, detected.encoding), format, nullptr, Includes::Skip);
}

std::string ChartSource::PathKey(const std::string& path) {
	// (絶対パスにしてから比べる: 選曲画面の譜面は相対パス、落とした譜面は絶対パスで、同じファイルでも書き方が違う)
	std::error_code error;
	std::filesystem::path full = std::filesystem::absolute(Encoding::ToPath(path), error);
	if (error) { full = Encoding::ToPath(path); }
	std::string key = Encoding::FromPath(full.lexically_normal().make_preferred());
#ifdef _WIN32
	for (char& c : key) {
		if (c >= 'A' && c <= 'Z') { c = (char)(c - 'A' + 'a'); }
	}
#endif
	return key;
}

ChartResult<ChartSource> ChartSource::LoadText(const std::string& path, std::string text, ChartFormat format, const Texts* texts, Includes includes) {
	ChartSource source;
	source.format_ = format;
	source.texts_ = texts;
	auto file = std::make_unique<File>();
	file->path = path;
	file->reader.Assign(std::move(text));
	const int index = source.AddFile(std::move(file));
	if (auto error = source.Append(index, 0, includes)) { return *error; }
	// (Defer: 取り込むファイルは、パーサーがその行に来たときに読む。その文も texts から)
	if (includes != Includes::Defer) { source.texts_ = nullptr; }
	return source;
}

std::optional<int> ChartSource::OpenInclude(int from, const std::string& name, std::string& included) {
	included = Encoding::SiblingPath(files_[(size_t)from]->path, name);
	// 取り込むファイルにはふつう TITLE が無いので、取り込み元が TITLE で決めた文字コードを引き継ぐ
	// (BOM か、取り込むファイル自身の TITLE があればそちらが優先。TITLE で決めていなければファイルごとに決める)
	const Encoding::Detection& detected = files_[(size_t)from]->reader.Detected();
	return OpenFile(included, detected.FromTitle() ? std::optional<TextEncoding>(detected.encoding) : std::nullopt);
}

ChartDiagnosis ChartSource::DiagnoseAt(ChartError code, int file, int line, size_t column) const {
	if (file < 0 || file >= (int)files_.size()) { return ChartDiagnosis(code, Path()); }
	return ChartDiagnosis(code, files_[(size_t)file]->path, line + 1, column == std::string::npos ? 0 : (int)column + 1);
}

bool ChartSource::IsIncludeLine(std::string_view rawLine) {
	const size_t first = rawLine.find_first_not_of(" \t");
	return first != std::string_view::npos && rawLine.substr(first).starts_with("#INCLUDE");
}

std::optional<int> ChartSource::OpenFile(const std::string& path, std::optional<TextEncoding> parent) {
	if (auto it = fileByPath_.find(path); it != fileByPath_.end()) { return it->second; }

	auto file = std::make_unique<File>();
	file->path = path;
	if (texts_ != nullptr) {
		if (const auto text = texts_->find(PathKey(path)); text != texts_->end()) {
			file->reader.Assign(text->second);
			return AddFile(std::move(file));
		}
	}
	if (!file->reader.Read(path, parent)) { return std::nullopt; }
	return AddFile(std::move(file));
}

int ChartSource::AddFile(std::unique_ptr<File> file) {
	const std::string path = file->path;
	// 行の下ごしらえ (どちらも本文の一部分を指すだけ)
	//   .tja: コメントと前後の空白を除く (旧 TextFile::Load)
	//   .tmg: コメントだけ除く (行頭の空白は残す)。#INCLUDE の行は Append で見分ける
	file->lines.reserve(file->reader.LineCount());
	for (std::string_view line : file->reader.LineViews()) {
		line = Text::RemoveCommentView(line);
		if (format_ == ChartFormat::Tja) { line = Text::TrimView(line); }
		file->lines.push_back(line);
	}

	files_.push_back(std::move(file));
	const int index = (int)files_.size() - 1;
	fileByPath_.emplace(path, index);
	return index;
}

void ChartSource::AddSegment(int file, int firstLine, int count, int include) {
	if (count <= 0) { return; }
	// 同じ所の続きなら前の区間を延ばす
	if (!segments_.empty()) {
		Segment& last = segments_.back();
		if (last.include == include && last.firstLine + last.count == firstLine) {
			last.count += count;
			lineCount_ += count;
			return;
		}
	}
	segments_.push_back(Segment{ file, firstLine, count, lineCount_, include });
	lineCount_ += count;
	if (progress_ != nullptr && (segments_.size() & 255) == 0) { progress_->ReportFiles((int)files_.size(), lineCount_); }
}

std::optional<ChartDiagnosis> ChartSource::Append(int file, int depth, Includes includes, int include) {
	// #INCLUDE の入れ子が深すぎる (自分自身を読み込んでいる等)
	constexpr int kMaxIncludeDepth = 16;
	// 取り込む回数と、取り込んだ後の行の数の上限。取り込むファイルがまた何度も取り込むと、掛け算で増える
	// (小さなファイルが数個でも、何十億回もの取り込みになり、読み込みが終わらない・メモリを使い切る)
	constexpr int kMaxIncludes = 1'000'000;
	constexpr int kMaxLines = 100'000'000;

	const std::string& path = files_[file]->path;
	const TextFileReader& reader = files_[file]->reader;
	const int lineCount = (int)files_[file]->lines.size();
	int runStart = 0; // まだ区間にしていない行の先頭
	for (int i = 0; i < lineCount; ++i) {
		// #INCLUDE は .tmg のみ。旧実装と同じく、コメントを除く前の行の先頭で見分ける (字下げした行は、空白の後ろで)。
		// Defer (演奏用) は展開せずに行のまま残す (パーサーがその行に来たときに読む)
		if (format_ != ChartFormat::Tmg || includes == Includes::Defer || !IsIncludeLine(reader.Line(i))) { continue; }

		auto failAtInclude = [&](ChartError code, std::string message, std::vector<std::string> args = {}) {
			return ChartDiagnosis(code, path, i + 1).Message(std::move(message), std::move(args));
		};
		// 引数は、コメントを除いた行から読む (行の終わりのコメントの中の括弧を、引数の終わりと間違えないように)
		const auto args = ChartSyntax::Arguments(std::string(files_[file]->lines[i]));
		// (ファイル名に {式} があるものは、読むときまで決まらないので展開しない (行のまま残す))
		if (includes == Includes::Expand && !args.empty() && args[0].find('{') != std::string::npos) { continue; }

		AddSegment(file, runStart, i - runStart, include);
		runStart = i + 1;
		if (includes == Includes::Skip) { continue; }

		if (progress_ != nullptr && progress_->Canceled()) { return ChartDiagnosis(ChartError::Canceled, ""); }
		if (args.empty()) { return failAtInclude(ChartError::ParseError, TrKey("#INCLUDE に、取り込むファイルが書かれていません")); }
		if (depth + 1 > kMaxIncludeDepth) {
			return failAtInclude(ChartError::ParseError, TrKey("#INCLUDE の入れ子が深すぎます"));
		}
		if (++includeCount_ > kMaxIncludes || lineCount_ > kMaxLines) {
			return failAtInclude(ChartError::ParseError, TrKey("#INCLUDE で取り込む量が多すぎます (取り込むファイルが、また何度も取り込んでいませんか)"));
		}
		// 取り込むファイルは「この行を書いたファイル」のフォルダから探す。
		// (読めないものは、展開せずに行のまま残す: 選ばれない #IF の枝の中の #INCLUDE は、演奏では読まないので、無くてもよい)
		std::string included;
		const std::optional<int> includedFile = OpenInclude(file, args[0], included);
		if (!includedFile) {
			AddSegment(file, i, 1, include);
			continue;
		}
		includes_.push_back(IncludeSite{ include, i, *includedFile });
		if (auto error = Append(*includedFile, depth + 1, includes, (int)includes_.size() - 1)) { return error; }
	}
	AddSegment(file, runStart, lineCount - runStart, include);
	return std::nullopt;
}

const ChartSource::Segment& ChartSource::SegmentOf(int index) const {
	// 前から順に読むことが多いので、直前の区間とその次をまず見る
	if (lastSegment_ < segments_.size()) {
		const Segment& last = segments_[lastSegment_];
		if (index >= last.begin && index < last.begin + last.count) { return last; }
		if (lastSegment_ + 1 < segments_.size()) {
			const Segment& next = segments_[lastSegment_ + 1];
			if (index >= next.begin && index < next.begin + next.count) {
				++lastSegment_;
				return next;
			}
		}
	}
	// 区間は begin の順に並んでいる
	auto it = std::upper_bound(segments_.begin(), segments_.end(), index, [](int value, const Segment& s) { return value < s.begin; });
	lastSegment_ = (size_t)(it - segments_.begin()) - 1;
	return segments_[lastSegment_];
}

std::string_view ChartSource::Line(int index) const {
	const Segment& segment = SegmentOf(index);
	return files_[segment.file]->lines[segment.firstLine + (index - segment.begin)];
}

std::string_view ChartSource::RawLine(int index) const {
	const Segment& segment = SegmentOf(index);
	return files_[segment.file]->reader.Line(segment.firstLine + (index - segment.begin));
}

ChartSource::Origin ChartSource::OriginOf(int index) const {
	const Segment& segment = SegmentOf(index);
	return Origin{ segment.file, segment.firstLine + (index - segment.begin) + 1, segment.include };
}

ChartDiagnosis ChartSource::Diagnose(ChartError code, int index, size_t column) const {
	if (index < 0 || index >= lineCount_) {
		return ChartDiagnosis(code, Path());
	}
	const Origin origin = OriginOf(index);
	return ChartDiagnosis(code, files_[origin.file]->path, origin.line, column == std::string::npos ? 0 : (int)column + 1);
}

// "#START" / "#START P1" / "#START()" など。"#STARTXX" のような別の命令は含めない
bool ChartSource::IsStart(std::string_view line) const {
	return ChartSyntax::IsCommand(Text::TrimView(line), "#START");
}

bool ChartSource::IsEnd(std::string_view line) const {
	return ChartSyntax::IsCommand(Text::TrimView(line), "#END");
}

} // namespace tmg
