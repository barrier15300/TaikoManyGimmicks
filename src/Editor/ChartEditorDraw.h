#pragma once
#include "Platform.h"
#include "Chart/ChartTypes.h"
#include "Editor/TimeWarp.h"

#include <imgui.h>

namespace tmg {

// 譜面エディター: パネルで共有する描き方 (Dear ImGui を使う。TMG_EDITOR のビルドの .cpp だけが読む)

// 時間軸に音符を並べるパネル (タイムライン・音符のエディター) の、描く範囲と時刻の対応
class TimeAxisView {
public:
	ImDrawList* draw = nullptr;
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

class EditorDraw {
public:
	EditorDraw() = delete;

	// 色
	static inline constexpr ImU32 Background = IM_COL32(30, 30, 30, 255);
	static inline constexpr ImU32 PlayheadColor = IM_COL32(255, 60, 60, 255);
	static inline constexpr ImU32 BarlineColor = IM_COL32(200, 200, 200, 110);
	static inline constexpr ImU32 HiddenBarlineColor = IM_COL32(200, 200, 200, 45);
	static inline constexpr ImU32 CursorBarColor = IM_COL32(60, 230, 230, 230);
	static inline constexpr ImU32 TextColor = IM_COL32(200, 200, 200, 255);
	static inline constexpr ImU32 DimTextColor = IM_COL32(140, 140, 140, 255);
	static inline constexpr ImU32 GridColor = IM_COL32(120, 200, 255, 60);
	static inline constexpr ImU32 AccentColor = IM_COL32(0, 122, 204, 255); // 選んでいるもの (Visual Studio の青)
	// 譜面分岐の段の色 (分岐の外・普通・玄人・達人。譜面分岐の図とノーツエディター)
	static ImU32 BranchColor(BranchType branch) {
		switch (branch) {
		case BranchType::Normal: return IM_COL32(90, 150, 220, 255);
		case BranchType::Expert: return IM_COL32(90, 200, 120, 255);
		case BranchType::Master: return IM_COL32(220, 110, 200, 255);
		default: return IM_COL32(110, 110, 120, 255);
		}
	}
	// 時間軸のパネル (ホイールは時間軸を送る・拡大縮小するのに使うので、ウィンドウは送らない)
	static inline constexpr ImGuiWindowFlags TimePanelFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

	// 音符の色と大きさ (ドン・カッ・大・連打・風船)。音符でなければ false
	static bool NoteLook(char type, ImU32& color, float& radius) {
		switch (type) {
		case '1': color = IM_COL32(255, 80, 60, 255); radius = 5; return true;
		case '2': color = IM_COL32(70, 160, 255, 255); radius = 5; return true;
		case '3': case 'A': color = IM_COL32(255, 80, 60, 255); radius = 8; return true;
		case '4': case 'B': color = IM_COL32(70, 160, 255, 255); radius = 8; return true;
		case '5': color = IM_COL32(255, 210, 40, 255); radius = 5; return true;
		case '6': color = IM_COL32(255, 210, 40, 255); radius = 8; return true;
		case '7': case '9': color = IM_COL32(255, 140, 40, 255); radius = 7; return true;
		case '8': color = IM_COL32(255, 210, 40, 255); radius = 3; return true;
		default: return false;
		}
	}
	// スライダーと、その数を直接入れる欄を並べる (返すのは変えたか。done: つまみを放した・欄で Enter などで、値が決まった)
	class SliderResult {
	public:
		bool changed = false;
		bool done = false;
	};
	static SliderResult SliderWithInput(const char* id, float& value, float min, float max, const char* format, float sliderWidth, float inputWidth,
		ImGuiSliderFlags flags = 0, const char* inputFormat = "%.2f") {
		SliderResult result;
		ImGui::PushID(id);
		ImGui::SetNextItemWidth(sliderWidth);
		result.changed = ImGui::SliderFloat("##slider", &value, min, max, format, flags | ImGuiSliderFlags_AlwaysClamp);
		result.done = ImGui::IsItemDeactivatedAfterEdit();
		ImGui::SameLine(0, 2);
		ImGui::SetNextItemWidth(inputWidth);
		float typed = value;
		if (ImGui::InputFloat("##input", &typed, 0, 0, inputFormat)) {
			value = std::clamp(typed, min, max);
			result.changed = true;
		}
		result.done = result.done || ImGui::IsItemDeactivatedAfterEdit();
		ImGui::PopID();
		return result;
	}
	static SliderResult SliderWithInput(const char* id, int& value, int min, int max, const char* format, float sliderWidth, float inputWidth, ImGuiSliderFlags flags = 0) {
		SliderResult result;
		ImGui::PushID(id);
		ImGui::SetNextItemWidth(sliderWidth);
		result.changed = ImGui::SliderInt("##slider", &value, min, max, format, flags | ImGuiSliderFlags_AlwaysClamp);
		result.done = ImGui::IsItemDeactivatedAfterEdit();
		ImGui::SameLine(0, 2);
		ImGui::SetNextItemWidth(inputWidth);
		int typed = value;
		if (ImGui::InputInt("##input", &typed, 0, 0)) {
			value = std::clamp(typed, min, max);
			result.changed = true;
		}
		result.done = result.done || ImGui::IsItemDeactivatedAfterEdit();
		ImGui::PopID();
		return result;
	}
	// 次に width の幅の部品を置く: 同じ行に入らなければ次の行へ (最初の部品なら何もしない)
	static void SameLineIfFits(float width, float spacing = 8) {
		ImGui::SameLine(0, spacing);
		if (ImGui::GetContentRegionAvail().x < width) { ImGui::NewLine(); }
	}

	// 連打・風船の始まりか
	static bool IsRollStart(char type) { return type == '5' || type == '6' || type == '7' || type == '9'; }

	// 1 つの譜面 (TJA か TMG) の音符を時間軸に描く (連打・風船は終わりまでの帯も。ほかの分岐とダミーは薄く)。
	// 時刻の遅い音符から描く (重なったときは、前の音符が手前。ゲームの画面と同じ)
	template<class Note>
	static void Notes(const std::vector<Note>& notes, const TimeAxisView& view) {
		for (size_t i = notes.size(); i-- > 0;) {
			const Note& note = notes[i];
			ImU32 color = 0;
			float radius = 0;
			if (note.Type == '8' || !NoteLook(note.Type, color, radius)) { continue; }
			radius *= view.noteScale;
			const bool onBranch = note.IsBranch == BranchType::Null || note.IsBranch == view.branch;
			const float x = view.X(note.AbsTime);
			const float y = view.laneY + (view.noteLanes != nullptr && i < view.noteLanes->size() ? (float)(*view.noteLanes)[i] * view.laneStep : 0.0f);
			const ImU32 alpha = onBranch && !note.DummyFlag ? 255u : 70u;
			color = (color & 0x00FFFFFF) | (alpha << 24);
			if ((note.RollFlag || IsRollStart(note.Type)) && note.RollEndIndex > i && note.RollEndIndex < notes.size()) {
				const float xEnd = view.X(notes[note.RollEndIndex].AbsTime);
				if (xEnd >= view.left && x <= view.right) {
					view.draw->AddRectFilled(ImVec2((std::max)(x, view.left), y - radius * 0.6f),
						ImVec2((std::min)(xEnd, view.right), y + radius * 0.6f), (color & 0x00FFFFFF) | ((alpha / 2) << 24));
				}
			}
			if (view.Visible(x, 40)) {
				view.draw->AddCircleFilled(ImVec2(x, y), radius, color);
				view.draw->AddCircle(ImVec2(x, y), radius, IM_COL32(255, 255, 255, alpha / 2));
			}
		}
	}
};

} // namespace tmg
