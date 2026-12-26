// 譜面エディターのテキスト欄: キー・マウス・送り・描画 (文とカーソルは TextEditor.cpp)
#include "Gui/TextEditor.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace tmg::gui {

namespace {

constexpr float kFoldWidth = 16;       // 行番号と文の間の、畳む印の幅
constexpr float kCaretWidth = 2;
constexpr double kBlink = 0.5;         // カーソルを出している秒 (消している秒も同じ)
constexpr double kTripleClick = 0.35;  // ダブルクリックの後、もう 1 度押したら行を選ぶ秒

ColorA WithAlpha(ColorA color, int alpha) { return (color & 0x00FFFFFFu) | ((ColorA)alpha << 24); }

} // namespace

void TextEditor::Render(std::string_view id, Vec2 size) {
	changed_ = false;
	ui_.BeginChild(id, size, 0, WindowHorizontalScroll);
	Measure();
	HandleKeys();
	HandleMouse();
	ColorizeSome();
	UpdateHover();
	if (std::exchange(restBlink_, false)) { blinkFrom_ = ui_.Time(); }
	const TextPos caret = Primary().caret;
	cursorScreen_ = { origin_.x + XOf(caret), origin_.y + (float)RowOf(caret.line) * lineHeight_ };
	if (focused_) { ui_.SetImeArea(cursorScreen_, lineHeight_); }
	Draw();
	// (送れる範囲。下は、最後の行の下にも少し)
	if (widest_ < 0) {
		for (int line = 0; line <= LastLine(); ++line) { widest_ = (std::max)(widest_, WidthOf(line)); }
	}
	ui_.SetCursorPos({ origin_.x - textLeft_, origin_.y });
	ui_.Dummy({ textLeft_ + widest_ + charWidth_ * 4, (float)(RowCount() + 2) * lineHeight_ });
	ScrollToShow();
	ui_.EndChild();
}

void TextEditor::Measure() {
	lineHeight_ = ui_.FontSize();
	charWidth_ = ui_.TextWidth("#");
	spaceWidth_ = ui_.TextWidth(" ");
	if (fontVersion_ != ui_.FontVersion()) {
		fontVersion_ = ui_.FontVersion();
		for (TextLine& line : lines_) { line.width_ = -1; }
		widest_ = -1;
		for (Cursor& cursor : cursors_) { cursor.x = -1; }
		box_.active = false;
	}
	textLeft_ = std::ceil(ui_.TextWidth(std::format(" {} ", lines_.size()))) + kFoldWidth;
	view_ = ui_.WindowView();
	origin_ = { view_.min.x + textLeft_ - ui_.ScrollX(), view_.min.y - ui_.ScrollY() };
	focused_ = ui_.IsWindowFocused();
}

// ---------------------------------------------------------------------------
// キー
// ---------------------------------------------------------------------------
TextKeyTable TextEditor::DefaultKeys() {
	constexpr KeyChord box = Shift | Alt, wideBox = Ctrl | Shift | Alt;
	TextKeyTable table;
	auto set = [&](TextKey key, std::initializer_list<KeyChord> chords) { table[(std::size_t)key] = chords; };
	set(TextKey::Undo, { Ctrl | Key::Z, Alt | Key::Backspace });
	set(TextKey::Redo, { Ctrl | Key::Y, Ctrl | Shift | Key::Z });
	set(TextKey::Copy, { Ctrl | Key::C, Ctrl | Key::Insert });
	set(TextKey::Cut, { Ctrl | Key::X, Shift | Key::Delete });
	set(TextKey::Paste, { Ctrl | Key::V, Shift | Key::Insert });
	set(TextKey::SelectAll, { Ctrl | Key::A });
	set(TextKey::Delete, { (KeyChord)Key::Delete });
	set(TextKey::Backspace, { (KeyChord)Key::Backspace, Shift | Key::Backspace });
	set(TextKey::Overwrite, { (KeyChord)Key::Insert });
	set(TextKey::NewLine, { (KeyChord)Key::Enter, (KeyChord)Key::KeypadEnter });
	set(TextKey::Indent, { (KeyChord)Key::Tab });
	set(TextKey::Outdent, { Shift | Key::Tab });
	set(TextKey::Left, { (KeyChord)Key::LeftArrow });
	set(TextKey::Right, { (KeyChord)Key::RightArrow });
	set(TextKey::Up, { (KeyChord)Key::UpArrow });
	set(TextKey::Down, { (KeyChord)Key::DownArrow });
	set(TextKey::WordLeft, { Ctrl | Key::LeftArrow });
	set(TextKey::WordRight, { Ctrl | Key::RightArrow });
	set(TextKey::PageUp, { (KeyChord)Key::PageUp });
	set(TextKey::PageDown, { (KeyChord)Key::PageDown });
	set(TextKey::LineStart, { (KeyChord)Key::Home });
	set(TextKey::LineEnd, { (KeyChord)Key::End });
	set(TextKey::DocStart, { Ctrl | Key::Home });
	set(TextKey::DocEnd, { Ctrl | Key::End });
	set(TextKey::ColumnLeft, { box | Key::LeftArrow, wideBox | Key::LeftArrow });
	set(TextKey::ColumnRight, { box | Key::RightArrow, wideBox | Key::RightArrow });
	set(TextKey::ColumnUp, { box | Key::UpArrow, wideBox | Key::UpArrow });
	set(TextKey::ColumnDown, { box | Key::DownArrow, wideBox | Key::DownArrow });
	set(TextKey::ColumnPageUp, { wideBox | Key::PageUp });
	set(TextKey::ColumnPageDown, { wideBox | Key::PageDown });
	set(TextKey::AddCursorAbove, { Ctrl | Alt | Key::UpArrow });
	set(TextKey::AddCursorBelow, { Ctrl | Alt | Key::DownArrow });
	set(TextKey::MoveLinesUp, { Alt | Key::UpArrow });
	set(TextKey::MoveLinesDown, { Alt | Key::DownArrow });
	set(TextKey::MoveTextLeft, { Alt | Key::LeftArrow });
	set(TextKey::MoveTextRight, { Alt | Key::RightArrow });
	set(TextKey::AddNextOccurrence, { Ctrl | Key::D });
	set(TextKey::SelectAllOccurrences, { Ctrl | Shift | Key::L });
	set(TextKey::SingleCursor, { (KeyChord)Key::Escape });
	return table;
}

// 割り当ての表の、修飾キーまで同じものを押したら、その操作をする。その後に、入力された文字を入れる
void TextEditor::HandleKeys() {
	if (!focused_) { return; }
	ui_.CaptureText();
	static const TextKeyTable kDefault = DefaultKeys();
	const TextKeyTable& table = keys_ != nullptr ? *keys_ : kDefault;
	const int mods = ui_.Io().Mods();
	auto pressed = [&](TextKey key, int wanted) {
		const auto& chords = table[(std::size_t)key];
		return std::any_of(chords.begin(), chords.end(), [&](KeyChord chord) { return (chord & ModMask) == wanted && KeyOf(chord) != Key::None && ui_.IsKeyPressed(KeyOf(chord)); });
	};
	auto find = [&](TextKey from, TextKey to, int wanted) {
		int key = (int)from;
		while (key <= (int)to && !pressed((TextKey)key, wanted)) { ++key; }
		return key <= (int)to ? std::optional((TextKey)key) : std::nullopt;
	};
	if (const auto key = find(TextKey::Undo, TextKey::SingleCursor, mods)) { Run(*key, false); }
	else if ((mods & Shift) != 0) { // (動かすキーは、Shift を足して押したら、選びながら)
		if (const auto move = find(TextKey::Left, TextKey::DocEnd, mods & ~Shift)) { Run(*move, true); }
	}
	if (const std::string& typed = ui_.Io().typed; !typed.empty()) { Type(typed, overwrite_); }
}

void TextEditor::Run(TextKey key, bool select) {
	switch (key) {
	case TextKey::Undo: Undo(); break;
	case TextKey::Redo: Redo(); break;
	case TextKey::Copy: Copy(); break;
	case TextKey::Cut: Cut(); break;
	case TextKey::Paste: Paste(); break;
	case TextKey::SelectAll: SelectAll(); break;
	case TextKey::Delete: Erase(1); break;
	case TextKey::Backspace: Erase(-1); break;
	case TextKey::Overwrite: overwrite_ = !overwrite_; restBlink_ = true; break;
	case TextKey::NewLine: Type("\n", false); break;
	case TextKey::Indent: Tab(false); break;
	case TextKey::Outdent: Tab(true); break;
	case TextKey::Left: MoveCursors(Move::Left, select, false); break;
	case TextKey::Right: MoveCursors(Move::Right, select, false); break;
	case TextKey::Up: MoveCursors(Move::Up, select, false); break;
	case TextKey::Down: MoveCursors(Move::Down, select, false); break;
	case TextKey::WordLeft: MoveCursors(Move::Left, select, true); break;
	case TextKey::WordRight: MoveCursors(Move::Right, select, true); break;
	case TextKey::PageUp: MoveCursors(Move::PageUp, select, false); break;
	case TextKey::PageDown: MoveCursors(Move::PageDown, select, false); break;
	case TextKey::LineStart: MoveCursors(Move::Home, select, false); break;
	case TextKey::LineEnd: MoveCursors(Move::End, select, false); break;
	case TextKey::DocStart: MoveCursors(Move::Top, select, false); break;
	case TextKey::DocEnd: MoveCursors(Move::Bottom, select, false); break;
	case TextKey::ColumnLeft: ExtendBox(-1, 0); break;
	case TextKey::ColumnRight: ExtendBox(1, 0); break;
	case TextKey::ColumnUp: ExtendBox(0, -1); break;
	case TextKey::ColumnDown: ExtendBox(0, 1); break;
	case TextKey::ColumnPageUp: ExtendBox(0, -PageRows()); break;
	case TextKey::ColumnPageDown: ExtendBox(0, PageRows()); break;
	case TextKey::AddCursorAbove: AddCursors(-1); break;
	case TextKey::AddCursorBelow: AddCursors(1); break;
	case TextKey::MoveLinesUp: MoveLines(-1); break;
	case TextKey::MoveLinesDown: MoveLines(1); break;
	case TextKey::MoveTextLeft: MoveText(-1); break;
	case TextKey::MoveTextRight: MoveText(1); break;
	case TextKey::AddNextOccurrence: AddNextOccurrence(); break;
	case TextKey::SelectAllOccurrences: SelectAllOccurrences(); break;
	case TextKey::SingleCursor:
		if (HasManyCursors()) { SetSelection(Primary().anchor, Primary().caret); }
		break;
	default: break;
	}
}

// ---------------------------------------------------------------------------
// マウス
// ---------------------------------------------------------------------------
int TextEditor::LineAt(float y) const { return LineOf(std::clamp((int)std::floor((y - origin_.y) / lineHeight_), 0, RowCount() - 1)); }

TextPos TextEditor::PlaceAt(Vec2 at) const {
	if (at.y >= origin_.y + (float)RowCount() * lineHeight_) { return LineEnd(LastLine()); }
	const int line = LineAt(at.y);
	return { line, ColumnAt(line, at.x - origin_.x) };
}

// at のところの、選ぶ単位の始まりと終わり
std::pair<TextPos, TextPos> TextEditor::UnitAt(TextPos at, Unit unit) const {
	if (unit == Unit::Character) { return { at, at }; }
	if (unit == Unit::Line) { return { { at.line, 0 }, at.line < LastLine() ? TextPos(at.line + 1, 0) : LineEnd(at.line) }; } // (次の行があれば、改行も)
	const auto word = WordAt(at);
	// (語でなければ、記号・空白 1 文字)
	return word.first < word.second ? word : std::pair(at, TextPos(at.line, NextColumn(at, 1)));
}

void TextEditor::PressAt(TextPos at, Unit unit) {
	drag_ = Drag::Text;
	dragUnit_ = unit;
	dragFrom_ = UnitAt(at, unit);
	DragTo(at);
}

void TextEditor::DragTo(TextPos at) {
	const auto [start, end] = UnitAt(at, dragUnit_);
	const TextPos low = (std::min)(start, dragFrom_.first), high = (std::max)(end, dragFrom_.second);
	// 押した所より前へ動かしたら、カーソルは前の端に。1 行だけ選んだときも、カーソルをその行に残す (後ろの端は、次の行の頭なので)
	const bool back = start < dragFrom_.first || (dragUnit_ == Unit::Line && end == dragFrom_.second);
	box_.active = false;
	SetCursors({ { back ? high : low, back ? low : high } });
}

void TextEditor::StartBox(Vec2 mouse) {
	const int line = LineAt(mouse.y);
	const float x = (std::max)(mouse.x - origin_.x, 0.f);
	box_ = { true, line, line, x, x };
}

// 押す: カーソルを置く (Shift: 今のカーソルから選ぶ)。ダブルクリック・Ctrl: 語・続けて 3 回か行番号: 行。動かすと、その単位で選ぶ。
// Alt: カーソルを足す (あれば外す)。Alt を押しながら動かす・Shift + Alt・真ん中のボタン: 矩形
void TextEditor::HandleMouse() {
	const gui::Io& io = ui_.Io();
	if (drag_ != Drag::None && !ui_.IsMouseDown(dragButton_)) {
		drag_ = Drag::None;
		addedByAlt_ = false;
	}
	if (drag_ == Drag::None && ui_.IsWindowHovered() && view_.Contains(io.mouse)) {
		const float fromText = io.mouse.x - view_.min.x - textLeft_;
		const TextPos at = PlaceAt(io.mouse);
		if (fromText >= 0) { ui_.SetCursor(gui::Cursor::Text); }
		if (ui_.IsMouseClicked(MouseMiddle)) {
			drag_ = Drag::Box;
			dragButton_ = MouseMiddle;
			StartBox(io.mouse);
			UpdateBox();
		}
		else if (ui_.IsMouseClicked(MouseRight)) {
			// (選んでいるところの外なら、そこへ。右クリックのメニューが、押した所の行に効くように)
			if (std::none_of(cursors_.begin(), cursors_.end(), [&](const Cursor& cursor) { return !cursor.Empty() && cursor.Start() <= at && at <= cursor.End(); })) {
				box_.active = false;
				SetCursors({ { at, at } });
			}
		}
		else if (ui_.IsMouseClicked(MouseLeft)) {
			dragButton_ = MouseLeft;
			if (fromText >= -kFoldWidth && fromText < 0 && RegionEnd(at.line) > at.line) { ToggleFold(at.line); }
			else if (io.alt && io.shift) {
				drag_ = Drag::Box;
				PrepareBox();
				box_.toLine = at.line;
				box_.toX = (std::max)(io.mouse.x - origin_.x, 0.f);
				UpdateBox();
			}
			else if (io.alt) {
				drag_ = Drag::Box;
				addedByAlt_ = true;
				ToggleCursor(at);
			}
			else if (io.shift) {
				drag_ = Drag::Text;
				dragUnit_ = Unit::Character;
				dragFrom_ = { Primary().anchor, Primary().anchor };
				DragTo(at);
			}
			else {
				const bool twice = ui_.IsMouseDoubleClicked(MouseLeft), thrice = !twice && ui_.Time() - clickTime_ < kTripleClick;
				clickTime_ = twice ? ui_.Time() : -10;
				PressAt(at, fromText < 0 || thrice ? Unit::Line : twice || io.ctrl ? Unit::Word : Unit::Character);
			}
			restBlink_ = true;
		}
	}
	if (drag_ == Drag::None || !ui_.IsMouseDragging(dragButton_)) { return; }
	if (drag_ == Drag::Text) { DragTo(PlaceAt(io.mouse)); }
	else {
		if (std::exchange(addedByAlt_, false)) { StartBox(ui_.MousePressed(dragButton_)); }
		PrepareBox();
		box_.toLine = LineAt(io.mouse.y);
		box_.toX = (std::max)(io.mouse.x - origin_.x, 0.f);
		UpdateBox();
	}
	ScrollByDrag();
}

// 選んでいる間に見える範囲の外へ出たら、その向きへ送る (遠いほど速く)
void TextEditor::ScrollByDrag() {
	const Vec2 mouse = ui_.Io().mouse, max = ui_.ScrollMax();
	auto speed = [&](float low, float high, float at) {
		const float out = at < low ? at - low : at > high ? at - high : 0;
		return out == 0 ? 0.f : (out + (out > 0 ? 8.f : -8.f)) * 12 * ui_.Io().deltaTime;
	};
	const Vec2 move(speed(view_.min.x + textLeft_, view_.max.x, mouse.x), speed(view_.min.y, view_.max.y, mouse.y));
	if (move.x != 0) { ui_.SetScrollX(std::clamp(ui_.ScrollX() + move.x, 0.f, max.x)); }
	if (move.y != 0) { ui_.SetScrollY(std::clamp(ui_.ScrollY() + move.y, 0.f, max.y)); }
}

void TextEditor::UpdateHover() {
	hovered_.reset();
	const Vec2 mouse = ui_.Io().mouse;
	if (!ui_.IsWindowHovered() || !view_.Contains(mouse) || mouse.x < view_.min.x + textLeft_ || mouse.y >= origin_.y + (float)RowCount() * lineHeight_) { return; }
	const TextPos at = PlaceAt(mouse);
	if (mouse.x - origin_.x < WidthOf(at.line)) { hovered_ = at; }
}

// 頼まれた位置 (ShowLater) が見えるように送る。遠ければ真ん中に、近ければ端に少し余裕をあけて
void TextEditor::ScrollToShow() {
	const bool top = std::exchange(toTop_, false);
	const Vec2 before(ui_.ScrollX(), ui_.ScrollY()), room(view_.Width() - textLeft_, view_.Height());
	Vec2 to = top ? Vec2() : before;
	if (show_) {
		const TextPos at = Clamp(*show_);
		const float x = XOf(at), y = (float)RowOf(at.line) * lineHeight_, side = charWidth_ * 4;
		if (y < to.y - room.y || y > to.y + room.y * 2) { to.y = y - room.y / 2; }
		else if (y - lineHeight_ < to.y) { to.y = y - lineHeight_; }
		else if (y + lineHeight_ * 3 > to.y + room.y) { to.y = y + lineHeight_ * 3 - room.y; }
		if (x - side < to.x) { to.x = x - side; }
		else if (x + side > to.x + room.x) { to.x = x + side - room.x; }
		show_.reset();
	}
	to = { (std::max)(to.x, 0.f), (std::max)(to.y, 0.f) };
	if (to.x != before.x) { ui_.SetScrollX(to.x); }
	if (to.y != before.y) { ui_.SetScrollY(to.y); }
}

// ---------------------------------------------------------------------------
// 描画
// ---------------------------------------------------------------------------
void TextEditor::Draw() {
	DrawList& draw = ui_.Draw();
	draw.Fill(view_.min, view_.max, colors_.background);
	const int first = (std::max)((int)std::floor((view_.min.y - origin_.y) / lineHeight_), 0);
	const int last = (std::min)((int)std::floor((view_.max.y - origin_.y) / lineHeight_), RowCount() - 1);
	for (int row = first; row <= last; ++row) { DrawMargin(LineOf(row), origin_.y + (float)row * lineHeight_); }
	draw.PushClip({ view_.min.x + textLeft_, view_.min.y }, view_.max); // (横に送った文を、行番号に重ねない)
	for (int row = first; row <= last; ++row) {
		const int line = LineOf(row);
		const Vec2 at(origin_.x, origin_.y + (float)row * lineHeight_);
		DrawSelections(line, at);
		DrawTextOf(line, at);
		DrawCarets(line, at);
	}
	draw.PopClip();
}

// 行の地の色 (カーソルのある行・印のある行) と、行番号と、畳む印
void TextEditor::DrawMargin(int line, float y) {
	DrawList& draw = ui_.Draw();
	const Rect row(view_.min.x, y, view_.max.x, y + lineHeight_);
	if (line == Primary().caret.line && !HasSelection()) {
		draw.Fill(row.min, row.max, focused_ ? colors_.line : colors_.lineInactive);
		draw.Frame(row.min, row.max, colors_.lineEdge);
	}
	if (const auto mark = marks_.find(line); mark != marks_.end()) {
		draw.Fill(row.min, row.max, mark->second.error ? colors_.error : colors_.notice);
		if (drag_ == Drag::None && ui_.IsWindowHovered() && ui_.IsMouseIn(row)) { ui_.SetTooltip(mark->second.text); }
	}
	const float right = view_.min.x + textLeft_ - kFoldWidth;
	const std::string number = std::to_string(line + 1);
	draw.Text({ right - ui_.TextWidth(number), y }, colors_.lineNumber, number);
	if (RegionEnd(line) <= line) { return; }
	// 開いていれば下向き、畳んでいれば右向き
	const float half = std::clamp(lineHeight_ * 0.22f, 2.f, kFoldWidth * 0.3f);
	const Vec2 center(right + kFoldWidth / 2, y + lineHeight_ / 2);
	if (IsFolded(line)) { draw.FillTriangle(center + Vec2(-half * 0.6f, -half), center + Vec2(half * 0.8f, 0), center + Vec2(-half * 0.6f, half), colors_.lineNumber); }
	else { draw.Triangle(center + Vec2(-half, -half * 0.6f), center + Vec2(half, -half * 0.6f), center + Vec2(0, half * 0.8f), colors_.lineNumber); }
}

void TextEditor::DrawSelections(int line, Vec2 at) {
	auto cursor = std::partition_point(cursors_.begin(), cursors_.end(), [&](const Cursor& item) { return item.End().line < line; });
	for (; cursor != cursors_.end() && cursor->Start().line <= line; ++cursor) {
		if (cursor->Empty()) { continue; }
		const TextPos start = cursor->Start(), end = cursor->End();
		const float left = start.line == line ? XOf(start) : 0, right = end.line == line ? XOf(end) : WidthOf(line) + charWidth_; // (改行の分)
		if (right > left) { ui_.Draw().Fill({ at.x + left, at.y }, { at.x + right, at.y + lineHeight_ }, colors_.selection); }
	}
}

void TextEditor::DrawTextOf(int line, Vec2 at) {
	DrawList& draw = ui_.Draw();
	const TextLine& source = lines_[(std::size_t)line];
	const std::string_view text = source.text;
	float x = 0;
	for (std::size_t i = 0; i < text.size() && at.x + x < view_.max.x;) {
		if (text[i] == '\t') {
			x = Step(x, "\t");
			++i;
			continue;
		}
		const std::uint8_t color = source.colors[i];
		std::size_t end = i + 1;
		while (end < text.size() && text[end] != '\t' && source.colors[end] == color) { ++end; }
		const std::string_view run = text.substr(i, end - i);
		draw.Text({ at.x + x, at.y }, colors_.text[color < colors_.text.size() ? color : 0], run);
		x += ui_.TextWidth(run);
		i = end;
	}
	if (!IsFolded(line)) { return; }
	// 畳んだ行の数
	const std::string label = std::format(" \xE2\x80\xA6 +{} ", RegionEnd(line) - line); // (…)
	const Vec2 from(at.x + WidthOf(line) + spaceWidth_, at.y);
	draw.Fill(from, { from.x + ui_.TextWidth(label), from.y + lineHeight_ }, colors_.lineEdge, 3);
	draw.Text(from, colors_.lineNumber, label);
}

void TextEditor::DrawCarets(int line, Vec2 at) {
	if (!focused_ || std::fmod(ui_.Time() - blinkFrom_, kBlink * 2) >= kBlink) { return; }
	auto cursor = std::partition_point(cursors_.begin(), cursors_.end(), [&](const Cursor& item) { return item.End().line < line; });
	for (; cursor != cursors_.end() && cursor->Start().line <= line; ++cursor) {
		if (cursor->caret.line != line) { continue; }
		const float x = XOf(cursor->caret), left = std::floor(at.x + x);
		// (上書きなら、替わる文字に重ねる)
		const float next = overwrite_ ? XOf({ line, NextColumn(cursor->caret, 1) }) - x : 0;
		const bool block = next > kCaretWidth;
		ui_.Draw().Fill({ left, at.y }, { left + (block ? next : kCaretWidth), at.y + lineHeight_ }, block ? WithAlpha(colors_.cursor, 110) : colors_.cursor);
	}
}

} // namespace tmg::gui
