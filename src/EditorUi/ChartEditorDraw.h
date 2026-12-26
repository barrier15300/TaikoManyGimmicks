#pragma once
#include "Platform.h"
#include "Chart/ChartTypes.h"
#include "Editor/TimeWarp.h"
#include "Gui/Gui.h"

namespace tmg {

// 譜面エディター: パネルで共有する描き方 (TMG_EDITOR のビルドの .cpp だけが読む)

// パネルでよく使う型は、短く書く (Key は、ゲームのキーコードの名前と重なるので gui::Key と書く)
using gui::ColorA;
using gui::Rgba;
using gui::Vec2;

// 時間軸に音符を並べるパネル (タイムライン・音符のエディター) の、描く範囲と時刻の対応
class TimeAxisView {
public:
	gui::DrawList* draw = nullptr;
	float left = 0, right = 0, top = 0, bottom = 0;
	float laneY = 0;          // 音符の中心の高さ
	float noteScale = 1;      // 音符の大きさの倍率
	double blankTime = 0;
	double viewStart = 0;
	double pxPerSec = 1;
	BranchType branch = BranchType::Null;
	const TimeWarp* warp = nullptr; // 伸び縮み (無ければ時刻のまま)
	// 音符ごとの段 (時間の重なった小節を上下に分けて出すとき。無ければ全部 laneY)。段 k の音符は laneY + k × laneStep
	const std::vector<unsigned char>* noteLanes = nullptr;
	float laneStep = 0;

	float X(double chartTime) const {
		const double song = chartTime - blankTime;
		return left + (float)(((warp != nullptr ? warp->Map(song) : song) - viewStart) * pxPerSec);
	}
	bool Visible(float x, float margin) const { return x >= left - margin && x <= right + margin; }
};

// 横に並べる短い文字 (小節の番号) の場所取り: 先に取ったものと重なるものは書かない (並びは左からとは限らない)
class LabelSpots {
public:
	// x から幅 width の所が空いていれば取る
	bool Take(float x, float width) {
		const auto next = taken_.lower_bound(x);
		if (next != taken_.end() && next->first < x + width) { return false; }
		if (next != taken_.begin() && std::prev(next)->second > x) { return false; }
		taken_.emplace_hint(next, x, x + width);
		return true;
	}

private:
	std::map<float, float> taken_; // 左の端 → 右の端
};

class EditorDraw {
public:
	EditorDraw() = delete;

	// 色
	static inline constexpr ColorA Background = Rgba(30, 30, 30);
	static inline constexpr ColorA PlayheadColor = Rgba(255, 60, 60);
	static inline constexpr ColorA BarlineColor = Rgba(200, 200, 200, 110);
	static inline constexpr ColorA HiddenBarlineColor = Rgba(200, 200, 200, 45);
	static inline constexpr ColorA CursorBarColor = Rgba(60, 230, 230, 230);
	static inline constexpr ColorA TextColor = Rgba(200, 200, 200);
	static inline constexpr ColorA DimTextColor = Rgba(140, 140, 140);
	static inline constexpr ColorA LabelColor = Rgba(241, 241, 241); // 部品の文字 (src/Ui/editor.rcss の色)
	static inline constexpr ColorA GridColor = Rgba(120, 200, 255, 60);
	static inline constexpr ColorA AccentColor = Rgba(0, 122, 204); // 選んでいるもの (Visual Studio の青)
	// 譜面分岐の段の色 (分岐の外・普通・玄人・達人。譜面分岐の図とノーツエディター)
	static ColorA BranchColor(BranchType branch) {
		switch (branch) {
		case BranchType::Normal: return Rgba(90, 150, 220);
		case BranchType::Expert: return Rgba(90, 200, 120);
		case BranchType::Master: return Rgba(220, 110, 200);
		default: return Rgba(110, 110, 120);
		}
	}
	// 時間軸のパネル (ホイールは時間軸を送る・拡大縮小するのに使うので、ウィンドウは送らない)
	static inline constexpr int TimePanelFlags = gui::WindowNoScrollbar | gui::WindowNoWheel;

	// 音符の色と大きさ (ドン・カッ・大・連打・風船)。音符でなければ false
	static bool NoteLook(char type, ColorA& color, float& radius) {
		switch (type) {
		case '1': color = Rgba(255, 80, 60); radius = 5; return true;
		case '2': color = Rgba(70, 160, 255); radius = 5; return true;
		case '3': case 'A': color = Rgba(255, 80, 60); radius = 8; return true;
		case '4': case 'B': color = Rgba(70, 160, 255); radius = 8; return true;
		case '5': color = Rgba(255, 210, 40); radius = 5; return true;
		case '6': color = Rgba(255, 210, 40); radius = 8; return true;
		case '7': case '9': color = Rgba(255, 140, 40); radius = 7; return true;
		case '8': color = Rgba(255, 210, 40); radius = 3; return true;
		default: return false;
		}
	}
	// スライダーと、その数を直接入れる欄を並べる (返すのは変えたか。done: つまみを放した・欄で Enter などで、値が決まった)。
	// label が「名前###id」なら、左に名前を書いて、まとめて前の部品と同じ行に置く (入らなければ次の行へ)。「##id」なら名前は無し
	class SliderResult {
	public:
		bool changed = false;
		bool done = false;
	};
	static SliderResult SliderWithInput(gui::Gui& ui, std::string_view label, float& value, float min, float max, std::string_view format, float sliderWidth, float inputWidth,
		int flags = 0, std::string_view inputFormat = "{:.2f}") {
		return WithInput(ui, label, value, min, max, inputFormat, sliderWidth, inputWidth,
			[&] { return ui.SliderFloat("##slider", &value, min, max, format, flags); }, [&](float& typed) { return ui.InputFloat("##input", &typed, 0, 0, inputFormat); });
	}
	static SliderResult SliderWithInput(gui::Gui& ui, std::string_view label, int& value, int min, int max, std::string_view format, float sliderWidth, float inputWidth, int flags = 0) {
		return WithInput(ui, label, value, min, max, "{}", sliderWidth, inputWidth,
			[&] { return ui.SliderInt("##slider", &value, min, max, format, flags); }, [&](int& typed) { return ui.InputInt("##input", &typed, 0, 0); });
	}
	// 知らせの文 (パネルの右端で折り返す。色を書かなければ、薄い文字)
	static void Note(gui::Gui& ui, std::string_view text, std::optional<ColorA> color = std::nullopt) {
		ui.PushWrap();
		if (color) { ui.TextColored(*color, text); }
		else { ui.TextDisabled(text); }
		ui.PopWrap();
	}
	static float ButtonWidth(const gui::Gui& ui, const std::string& label) { return ui.TextSize(label, true).x + ui.Style().framePadding.x * 2; }
	static float CheckWidth(const gui::Gui& ui, const std::string& label) { return ui.TextSize(label, true).x + ui.FrameHeight() + 8; } // (チェックボックス・丸いボタン)

	// 連打・風船の始まりか
	static bool IsRollStart(char type) { return type == '5' || type == '6' || type == '7' || type == '9'; }

	// 1 つの譜面 (TJA か TMG) の音符を時間軸に描く (連打・風船は終わりまでの帯も。ほかの分岐とダミーは薄く)。
	// 時刻の遅い音符から描く (重なったときは、前の音符が手前。ゲームの画面と同じ)。shown(i): i 番目の音符が、濃く描く分岐のものか
	template<class Note, class Shown>
	static void Notes(const std::vector<Note>& notes, const TimeAxisView& view, Shown&& shown) {
		for (size_t i = notes.size(); i-- > 0;) {
			const Note& note = notes[i];
			ColorA color = 0;
			float radius = 0;
			if (note.Type == '8' || !NoteLook(note.Type, color, radius)) { continue; }
			radius *= view.noteScale;
			const float x = view.X(note.AbsTime);
			const float y = view.laneY + (view.noteLanes != nullptr && i < view.noteLanes->size() ? (float)(*view.noteLanes)[i] * view.laneStep : 0.0f);
			const ColorA alpha = shown(i) && !note.DummyFlag ? 255u : 70u;
			color = (color & 0x00FFFFFF) | (alpha << 24);
			if (IsRollStart(note.Type) && note.RollEndIndex > i && note.RollEndIndex < notes.size()) {
				const float xEnd = view.X(notes[note.RollEndIndex].AbsTime);
				if (xEnd >= view.left && x <= view.right) {
					view.draw->Fill(Vec2((std::max)(x, view.left), y - radius * 0.6f),
						Vec2((std::min)(xEnd, view.right), y + radius * 0.6f), (color & 0x00FFFFFF) | ((alpha / 2) << 24));
				}
			}
			if (view.Visible(x, 40)) {
				view.draw->Disc(Vec2(x, y), radius, color);
				view.draw->Circle(Vec2(x, y), radius, Rgba(255, 255, 255, alpha / 2));
			}
		}
	}
	// 書いてある分岐が view.branch のものと、分岐の外のものを濃く描く
	template<class Note>
	static void Notes(const std::vector<Note>& notes, const TimeAxisView& view) {
		Notes(notes, view, [&](size_t i) { return notes[i].IsBranch == BranchType::Null || notes[i].IsBranch == view.branch; });
	}

private:
	template <class T, class Slider, class Input>
	static SliderResult WithInput(gui::Gui& ui, std::string_view label, T& value, T min, T max, std::string_view format, float sliderWidth, float inputWidth, Slider&& slider, Input&& input) {
		constexpr float gap = 2; // (スライダーと欄の間)
		// (幅は、文字の大きさが 16 px のときのもの。大きい文字なら、同じ割合で広げる。欄は、両端の数が入る幅にする)
		const float scale = (std::max)(ui.FontSize() / 16, 1.0f);
		sliderWidth = std::round(sliderWidth * scale);
		auto width = [&](T number) { return ui.TextSize(std::vformat(format, std::make_format_args(number))).x; };
		inputWidth = (std::max)(std::round(inputWidth * scale), std::ceil((std::max)(width(min), width(max)) + ui.Style().framePadding.x * 2) + 2);
		if (const std::string_view name = label.substr(0, label.find("##")); !name.empty()) {
			ui.SameLineIfFits(ui.TextSize(name).x + ui.Style().itemSpacing.x + sliderWidth + gap + inputWidth, 16);
			ui.AlignText();
			ui.Text(name);
			ui.SameLine();
		}
		SliderResult result;
		ui.PushID(label);
		ui.NextItemWidth(sliderWidth);
		result.changed = slider();
		result.done = ui.IsItemDeactivatedAfterEdit();
		ui.SameLine(0, gap);
		ui.NextItemWidth(inputWidth);
		T typed = value;
		if (input(typed)) {
			value = std::clamp(typed, min, max);
			result.changed = true;
		}
		result.done = result.done || ui.IsItemDeactivatedAfterEdit();
		ui.PopID();
		return result;
	}
};

} // namespace tmg
