#pragma once
#include "Platform.h"
#include <array>
#include <span>
#include <string_view>

namespace tmg {

// 譜面の命令の、事実だけの表 (命令を足すときは、ここに 1 行足す)。
//   ここに書くのは、いくつもの所で同じ答えが要ることだけ。処理は読み込みごとの CommandTable、書き方・説明は CommandHelp、
//   引数の欄はエディターの画面、太鼓さん大次郎の知っている命令は DaijiroEnvironment が持つ
class ChartCommand {
public:
	// どの読み込みが受け付けるか
	enum Reads : unsigned char {
		Tmg = 1,    // .tmg
		Tja = 2,    // .tja (TJAPlayer3・OpenTaiko の命令)
		OldTja = 4, // .tja に書いてあれば、.tmg に変換してから読む (0.6.6α までの .tmg の命令)
	};
	// 囲みを作る命令の、囲みの種類
	enum class Block : unsigned char { None, Chart, Branch, Layer, Tempo, Jpos, If, Loop };
	// 囲みの中での役目 (Next: 次の段・範囲・枝へ移る)
	enum class Part : unsigned char { None, Start, Next, End };

	std::string_view name; // "#SCROLL"
	unsigned char reads = 0;
	bool noArgument = false; // 引数を取らない
	// 譜面の形や、後ろの命令の読み方を変える (音符ごとには書けない。音符の前後の命令を書き換えるときに、この行を越えて探さない)
	bool boundary = false;
	bool marker = true; // エディターのタイムラインに印を出す (段・譜面の始まりと終わりは、ほかの形で見えるので出さない)
	Block block = Block::None;
	Part part = Part::None;

	constexpr bool ReadBy(Reads reader) const { return (reads & reader) != 0; }

	static constexpr std::span<const ChartCommand> All();
	// 名前 ("#SCROLL") の命令 (無ければ nullptr)
	static constexpr const ChartCommand* Find(std::string_view name);
	// 名前の命令の囲みの種類 (囲みの命令でなければ None)
	static constexpr Block BlockOf(std::string_view name) {
		const ChartCommand* command = Find(name);
		return command != nullptr ? command->block : Block::None;
	}

private:
	class Table;
	class Letters;
	class Lookup;
};

class ChartCommand::Table {
	static constexpr bool Bare = true, Args = false;   // 引数
	static constexpr bool Edge = true, Plain = false;  // 境目か
	static constexpr bool Shown = true, Hidden = false; // 印
	static constexpr unsigned char Both = Tmg | Tja, Old = Tmg | OldTja;

public:
	static constexpr ChartCommand kAll[] = {
		// 始まり・終わり
		{ "#START", Both, Bare, Edge, Hidden, Block::Chart, Part::Start },
		{ "#END", Both, Bare, Edge, Hidden, Block::Chart, Part::End },
		// 時間・拍子
		{ "#BPMCHANGE", Both, Args, Plain, Shown },
		{ "#TEMPOSTART", Tmg, Args, Edge, Shown, Block::Tempo, Part::Start },
		{ "#TEMPOEND", Tmg, Bare, Edge, Shown, Block::Tempo, Part::End },
		{ "#MEASURE", Both, Args, Plain, Shown },
		{ "#DELAY", Both, Args, Plain, Shown },
		{ "#HISPEED", Old, Args, Plain, Shown },
		// スクロール
		{ "#SCROLL", Both, Args, Plain, Shown },
		{ "#BMSCROLL", Both, Bare, Plain, Shown },
		{ "#HBSCROLL", Both, Bare, Plain, Shown },
		// 判定・見た目
		{ "#JUDGEDELAY", Old, Args, Plain, Shown },
		{ "#ANGLE", Old, Args, Plain, Shown },
		{ "#SIZE", Old, Args, Plain, Shown },
		{ "#COLOR", Old, Args, Plain, Shown },
		{ "#ALPHA", Tmg, Args, Plain, Shown },
		{ "#BARLINESIZE", Old, Args, Plain, Shown },
		{ "#BARLINEOFF", Both, Bare, Plain, Shown },
		{ "#BARLINEON", Both, Bare, Plain, Shown },
		{ "#NOTESPAWN", Old, Args, Plain, Shown },
		{ "#SUDDEN", Both, Args, Plain, Shown },
		{ "#JPOSSCROLL", Both, Args, Plain, Shown },
		{ "#JPOSSTART", Tmg, Args, Edge, Shown, Block::Jpos, Part::Start },
		{ "#JPOSEND", Tmg, Bare, Edge, Shown, Block::Jpos, Part::End },
		// 譜面分岐
		{ "#BRANCHSTART", Both, Args, Edge, Shown, Block::Branch, Part::Start },
		{ "#N", Both, Bare, Edge, Hidden, Block::Branch, Part::Next },
		{ "#E", Both, Bare, Edge, Hidden, Block::Branch, Part::Next },
		{ "#M", Both, Bare, Edge, Hidden, Block::Branch, Part::Next },
		{ "#BRANCHEND", Both, Bare, Edge, Hidden, Block::Branch, Part::End },
		{ "#SECTION", Both, Bare, Plain, Shown },
		{ "#LEVELHOLD", Both, Bare, Plain, Shown },
		// 重ねる範囲
		{ "#LAYERSTART", Tmg, Args, Edge, Shown, Block::Layer, Part::Start },
		{ "#LAYERAND", Tmg, Bare, Edge, Shown, Block::Layer, Part::Next },
		{ "#LAYEREND", Tmg, Bare, Edge, Shown, Block::Layer, Part::End },
		// そのほか
		{ "#GOGOSTART", Both, Bare, Plain, Shown },
		{ "#GOGOEND", Both, Bare, Plain, Shown },
		{ "#LYRIC", Both, Args, Plain, Shown },
		{ "#DUMMYSTART", Old, Bare, Plain, Shown },
		{ "#DUMMYEND", Old, Bare, Plain, Shown },
		{ "#RESETCOMMAND", Old, Bare, Edge, Shown },
		{ "#CHANGESEVOL", Tmg, Args, Plain, Shown },
		{ "#FORCEEND", Tmg, Bare, Plain, Shown },
		{ "#GRADATION", Old, Args, Edge, Shown },
		// 数式・ファイル
		{ "#CURVE", Tmg, Args, Edge, Shown },
		{ "#VARIABLE", Tmg, Args, Edge, Shown },
		{ "#FUNCTION", Tmg, Args, Edge, Shown },
		{ "#INCLUDE", Tmg, Args, Edge, Shown },
		// 読む所を選ぶ・くり返す
		{ "#IF", Tmg, Args, Edge, Shown, Block::If, Part::Start },
		{ "#ELSEIF", Tmg, Args, Edge, Shown, Block::If, Part::Next },
		{ "#ELSE", Tmg, Bare, Edge, Shown, Block::If, Part::Next },
		{ "#IFEND", Tmg, Bare, Edge, Shown, Block::If, Part::End },
		{ "#LOOP", Tmg, Args, Edge, Shown, Block::Loop, Part::Start },
		{ "#LOOPEND", Tmg, Bare, Edge, Shown, Block::Loop, Part::End },
	};
};

// 表を '#' の次の文字で分けたもの (譜面の命令の行ごとに引くので、名前を端から比べない)
class ChartCommand::Letters {
public:
	constexpr Letters() {
		for (int letter = 0; letter < kLetters; ++letter) {
			first_[(size_t)letter + 1] = first_[(size_t)letter];
			for (size_t k = 0; k < std::size(Table::kAll); ++k) {
				if (Table::kAll[k].name[1] - 'A' == letter) { order_[first_[(size_t)letter + 1]++] = (unsigned char)k; }
			}
		}
	}

	constexpr const ChartCommand* Find(std::string_view name) const {
		if (name.size() < 2 || name[1] < 'A' || name[1] > 'Z') { return nullptr; }
		const size_t letter = (size_t)(name[1] - 'A');
		for (size_t k = first_[letter]; k < first_[letter + 1]; ++k) {
			if (Table::kAll[order_[k]].name == name) { return &Table::kAll[order_[k]]; }
		}
		return nullptr;
	}

	constexpr bool Complete() const { return first_[kLetters] == std::size(Table::kAll); }

private:
	static constexpr int kLetters = 26;
	std::array<unsigned char, std::size(Table::kAll)> order_{}; // kAll の番号 (文字の順)
	std::array<unsigned char, kLetters + 1> first_{};           // 文字ごとの、order_ の始まり
};

class ChartCommand::Lookup {
public:
	static constexpr Letters kLetters{};
	static_assert(kLetters.Complete(), "命令の名前は、# と大文字で始めてください");
};

constexpr std::span<const ChartCommand> ChartCommand::All() { return Table::kAll; }

constexpr const ChartCommand* ChartCommand::Find(std::string_view name) { return Lookup::kLetters.Find(name); }

} // namespace tmg
