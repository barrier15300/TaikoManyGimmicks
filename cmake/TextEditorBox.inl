// ImGuiColorTextEdit の TextEditor に足す、矩形選択と複数のカーソル (TaikoManyGimmicks で足したもの)。動きは VS Code に合わせる。
// cmake/PatchTextEditor.cmake が、取ってきた TextEditor.cpp の終わりにこのファイルの #include を足す (宣言は TextEditorBoxMembers.inl)。
//
// 矩形に選ぶと、行ごとにカーソル (TmgCursor) を作る。作った後は、それぞれが 1 つのカーソルとして動く:
//   移動・選択 (行をまたぐ)・入力・改行・消す (行の結合も)・字下げ・写す・貼り付ける。重なったカーソルは 1 つにまとめる。1 つになったら、ふつうのカーソルに戻る
// カーソルが 1 つのときは、元の TextEditor の処理のまま (mState)。2 つ以上のときは mTmgBox で、mState は主なカーソルの位置 (選択は無し) にしておく

// ------------------------------------------------------------ 位置

int TextEditor::TmgColumnAt(int aLine, float aX) const
{
	// 左から aX (px) に一番近い、文字の境目の列 (ScreenPosToCoordinates と同じ数え方)
	const auto& line = mLines[aLine];
	const float spaceSize = ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, -1.0f, " ").x;
	float x = 0.0f;
	int column = 0;
	for (size_t i = 0; i < line.size();)
	{
		if (line[i].mChar == '\t')
		{
			const float next = (1.0f + std::floor((1.0f + x) / (float(mTabSize) * spaceSize))) * (float(mTabSize) * spaceSize);
			if ((x + next) * 0.5f > aX)
				break;
			x = next;
			column = (column / mTabSize) * mTabSize + mTabSize;
			++i;
		}
		else
		{
			char buf[7];
			int n = 0;
			for (int d = UTF8CharLength(line[i].mChar); n < 6 && d-- > 0 && i < line.size();)
				buf[n++] = (char)line[i++].mChar;
			buf[n] = '\0';
			const float width = ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, -1.0f, buf).x;
			if (x + width * 0.5f > aX)
				break;
			x += width;
			++column;
		}
	}
	return column;
}

// aLine 行目の列 aColumn の、aDirection (1: 右・-1: 左) の隣の列 (無ければそのまま)
int TextEditor::TmgNextColumn(int aLine, int aColumn, int aDirection) const
{
	const auto& line = mLines[aLine];
	int index = GetCharacterIndex(Coordinates(aLine, aColumn));
	if (aDirection > 0)
	{
		if (index >= (int)line.size())
			return aColumn;
		index = std::min(index + UTF8CharLength(line[index].mChar), (int)line.size());
	}
	else
	{
		if (index <= 0)
			return aColumn;
		--index;
		while (index > 0 && IsUTFSequence(line[index].mChar))
			--index;
	}
	return GetCharacterColumn(aLine, index);
}

// aLine 行目の列 aColumn から、aDirection の向きの語の端の列 (空白を飛ばして、同じ種類の文字が続くところまで)
int TextEditor::TmgWordColumn(int aLine, int aColumn, int aDirection) const
{
	const auto& line = mLines[aLine];
	const int size = (int)line.size();
	// 空白 0・語の文字 (英数・'_'・日本語など) 1・記号 2
	auto kind = [&line](int index) {
		const auto c = line[index].mChar;
		return c == ' ' || c == '\t' ? 0 : c >= 0x80 || isalnum(c) != 0 || c == '_' ? 1 : 2;
	};
	int index = GetCharacterIndex(Coordinates(aLine, aColumn));
	if (aDirection > 0)
	{
		while (index < size && kind(index) == 0)
			++index;
		if (index < size)
		{
			for (const int first = kind(index); index < size && kind(index) == first;)
				++index;
		}
	}
	else
	{
		while (index > 0 && kind(index - 1) == 0)
			--index;
		if (index > 0)
		{
			for (const int first = kind(index - 1); index > 0 && kind(index - 1) == first;)
				--index;
		}
	}
	return GetCharacterColumn(aLine, index);
}

float TextEditor::TmgLineWidth(int aLine) const
{
	return TextDistanceToLineStart(Coordinates(aLine, GetLineMaxColumn(aLine)));
}

float TextEditor::TmgXOf(const Coordinates& aAt) const
{
	return TextDistanceToLineStart(aAt) / mCharAdvance.x;
}

// ------------------------------------------------------------ カーソルの一覧

const TextEditor::TmgCursor& TextEditor::TmgPrimary() const
{
	for (const TmgCursor& cursor : mTmgCursors)
	{
		if (cursor.mPrimary)
			return cursor;
	}
	return mTmgCursors.front();
}

// ふつうのカーソルを、一覧の 1 つ目にする
void TextEditor::TmgEnterMulti()
{
	if (mTmgBox)
		return;
	TmgCursor cursor;
	cursor.mCaret = GetActualCursorCoordinates();
	cursor.mAnchor = cursor.mCaret;
	if (mState.mSelectionEnd > mState.mSelectionStart)
		cursor.mAnchor = SanitizeCoordinates(mState.mSelectionStart == cursor.mCaret ? mState.mSelectionEnd : mState.mSelectionStart);
	cursor.mPrimary = true;
	mTmgCursors = { cursor };
	mTmgBox = true;
}

// 主なカーソルだけにする (選んでいるところは残す)
void TextEditor::TmgLeaveMulti()
{
	if (!mTmgBox)
		return;
	const TmgCursor primary = TmgPrimary();
	ClearBoxSelection();
	mState.mCursorPosition = primary.mCaret;
	mState.mSelectionStart = primary.Start();
	mState.mSelectionEnd = primary.End();
	mInteractiveStart = primary.Start();
	mInteractiveEnd = primary.End();
	mSelectionMode = SelectionMode::Normal;
	mCursorPositionChanged = true;
}

// 文の順に並べ、重なったカーソルを 1 つにまとめる。1 つになったら、ふつうのカーソルに戻る
void TextEditor::TmgNormalize()
{
	for (TmgCursor& cursor : mTmgCursors)
	{
		cursor.mAnchor = SanitizeCoordinates(cursor.mAnchor);
		cursor.mCaret = SanitizeCoordinates(cursor.mCaret);
	}
	std::stable_sort(mTmgCursors.begin(), mTmgCursors.end(), [](const TmgCursor& a, const TmgCursor& b) { return a.Start() < b.Start() || (a.Start() == b.Start() && a.End() < b.End()); });
	std::vector<TmgCursor> merged;
	for (const TmgCursor& cursor : mTmgCursors)
	{
		// (どちらかが選んでいなければ、触れたら重なり。両方選んでいれば、中が重なったら)
		const bool overlaps = !merged.empty() && (merged.back().Empty() || cursor.Empty() ? cursor.Start() <= merged.back().End() : cursor.Start() < merged.back().End());
		if (!overlaps)
		{
			merged.push_back(cursor);
			continue;
		}
		TmgCursor& last = merged.back();
		const Coordinates start = last.Start();
		const Coordinates end = last.End() < cursor.End() ? cursor.End() : last.End();
		const bool forward = cursor.Empty() ? last.mAnchor <= last.mCaret : cursor.mAnchor <= cursor.mCaret;
		last.mAnchor = forward ? start : end;
		last.mCaret = forward ? end : start;
		last.mPrimary = last.mPrimary || cursor.mPrimary;
	}
	mTmgCursors = std::move(merged);
	if (mTmgCursors.size() <= 1)
		TmgLeaveMulti();
	else
		TmgSyncState();
}

// mState を主なカーソルの位置に (選択は、一覧のほうで持つ)
void TextEditor::TmgSyncState()
{
	if (std::none_of(mTmgCursors.begin(), mTmgCursors.end(), [](const TmgCursor& cursor) { return cursor.mPrimary; }))
		mTmgCursors.front().mPrimary = true;
	mState.mCursorPosition = TmgPrimary().mCaret;
	mInteractiveStart = mInteractiveEnd = mState.mSelectionStart = mState.mSelectionEnd = mState.mCursorPosition;
	mCursorPositionChanged = true;
	++mTmgBoxVersion;
}

void TextEditor::TmgEnsureVisible(const Coordinates& aAt)
{
	const Coordinates cursor = mState.mCursorPosition;
	mState.mCursorPosition = aAt;
	EnsureCursorVisible();
	mState.mCursorPosition = cursor;
}

TextEditor::Coordinates TextEditor::GetSelectionStart() const
{
	return mTmgBox ? mTmgCursors.front().Start() : mState.mSelectionStart;
}

TextEditor::Coordinates TextEditor::GetSelectionEnd() const
{
	return mTmgBox ? mTmgCursors.back().End() : mState.mSelectionEnd;
}

void TextEditor::ClearBoxSelection()
{
	mTmgBox = false;
	mTmgColumn = false;
	mTmgCursors.clear();
	++mTmgBoxVersion;
}

// ------------------------------------------------------------ 矩形

// 長方形の始まりと今の位置から、行ごとのカーソルを作り直す (始まりの行が主なカーソル)
void TextEditor::TmgBoxUpdate()
{
	const int lineMax = (int)mLines.size() - 1;
	mTmgBoxLineA = std::max(0, std::min(mTmgBoxLineA, lineMax));
	mTmgBoxLineB = std::max(0, std::min(mTmgBoxLineB, lineMax));
	const float from = mTmgBoxXA * mCharAdvance.x, to = mTmgBoxXB * mCharAdvance.x, half = mCharAdvance.x * 0.5f;
	const int step = mTmgBoxLineB >= mTmgBoxLineA ? 1 : -1;
	std::vector<TmgCursor> cursors;
	auto add = [&](int line, int anchor, int caret) {
		TmgCursor cursor;
		cursor.mAnchor = Coordinates(line, anchor);
		cursor.mCaret = Coordinates(line, caret);
		cursor.mX = mTmgBoxXB;
		cursor.mPrimary = cursors.empty();
		cursors.push_back(cursor);
	};
	for (int line = mTmgBoxLineA; line != mTmgBoxLineB + step; line += step)
	{
		if (TmgLineOfRow(TmgRowOfLine(line)) != line)
			continue; // (畳んだ中)
		const int start = TmgColumnAt(line, from), end = TmgColumnAt(line, to);
		const float startX = TextDistanceToLineStart(Coordinates(line, start)), endX = TextDistanceToLineStart(Coordinates(line, end));
		// (幅があるとき、短くて届かない行は飛ばす。幅が無ければ、行の終わりに置く)
		if (from < to - half && (startX > to + half || endX < from - half))
			continue;
		if (from > to + half && (endX > from + half || startX < to - half))
			continue;
		add(line, start, end);
	}
	if (cursors.empty())
	{
		// (どの行にも届かない: 行の終わりに)
		for (int line = mTmgBoxLineA; line != mTmgBoxLineB + step; line += step)
		{
			if (TmgLineOfRow(TmgRowOfLine(line)) == line)
				add(line, GetLineMaxColumn(line), GetLineMaxColumn(line));
		}
	}
	mTmgCursors = std::move(cursors);
	mTmgBox = true;
	TmgNormalize();
	mTmgColumn = true; // (1 行だけの矩形も、続けて広げられるように)
}

// 始まりが決まっていなければ、主なカーソル (選んでいれば、選び始めた位置) から
void TextEditor::TmgBoxPrepare()
{
	if (mTmgColumn)
		return;
	TmgEnterMulti();
	const TmgCursor primary = TmgPrimary();
	mTmgBoxLineA = primary.mAnchor.mLine;
	mTmgBoxXA = TmgXOf(primary.mAnchor);
	mTmgBoxLineB = primary.mCaret.mLine;
	mTmgBoxXB = TmgXOf(primary.mCaret);
}

// マウスの位置へ (aBegin: そこから長方形を始める)
void TextEditor::TmgBoxMouse(bool aBegin)
{
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	auto lineAt = [&](const ImVec2& pos) { return std::max(0, std::min((int)mLines.size() - 1, TmgLineOfRow(std::max(0, (int)floor((pos.y - origin.y) / mCharAdvance.y))))); };
	auto xAt = [&](const ImVec2& pos) { return std::max(0.0f, pos.x - origin.x - mTextStart) / mCharAdvance.x; };
	if (mTmgAltPress)
	{
		// Alt + ドラッグ: 押したところから (押したときに足したカーソルはやめる)
		const ImVec2 press = ImGui::GetIO().MouseClickedPos[0];
		mTmgAltPress = false;
		mTmgBoxLineA = lineAt(press);
		mTmgBoxXA = xAt(press);
	}
	else if (!aBegin)
		TmgBoxPrepare();
	mTmgBoxLineB = lineAt(ImGui::GetMousePos());
	mTmgBoxXB = xAt(ImGui::GetMousePos());
	if (aBegin)
	{
		mTmgBoxLineA = mTmgBoxLineB;
		mTmgBoxXA = mTmgBoxXB;
	}
	TmgBoxUpdate();
}

// Shift + Alt + ドラッグ・真ん中のボタンのドラッグ・Alt + ドラッグ: 矩形。Alt + クリック: カーソルを足す (あれば外す)
void TextEditor::TmgBoxMouseInput(bool aCtrl, bool aShift, bool aAlt)
{
	if (!ImGui::IsMouseDown(mTmgDragButton))
	{
		mTmgBoxDrag = mTmgAltPress = false;
		mTmgDragButton = 0;
	}
	if (!ImGui::IsWindowHovered())
		return;
	const bool left = aAlt && !aCtrl && ImGui::IsMouseClicked(0);
	if (!left && !ImGui::IsMouseClicked(2))
		return;
	if (!left)
	{
		ImGui::SetWindowFocus();
		mTmgDragButton = 2;
		TmgBoxMouse(true);
	}
	else if (aShift)
		TmgBoxMouse(false);
	else
	{
		mTmgAltPress = true;
		TmgToggleCursor(ScreenPosToCoordinates(ImGui::GetMousePos()));
	}
	mTmgBoxDrag = mTmgDragSelecting = true;
	mLastClick = -1.0f;
}

// 長方形を伸び縮みさせる (横は 1 文字の幅ずつ。矩形の行の一番長いところまで)
void TextEditor::TmgBoxExtend(int aDx, int aDy)
{
	TmgBoxPrepare();
	if (aDy != 0)
		mTmgBoxLineB = std::max(0, std::min((int)mLines.size() - 1, TmgLineOfRow(std::max(0, std::min(TmgRowCount() - 1, TmgRowOfLine(mTmgBoxLineB) + aDy)))));
	if (aDx != 0)
	{
		float width = 0.0f;
		for (int line = std::min(mTmgBoxLineA, mTmgBoxLineB); line <= std::max(mTmgBoxLineA, mTmgBoxLineB); ++line)
			width = std::max(width, TmgLineWidth(line) / mCharAdvance.x);
		mTmgBoxXB = std::max(0.0f, aDx > 0 ? std::min(mTmgBoxXB + 1.0f, std::max(width, mTmgBoxXB)) : mTmgBoxXB - 1.0f);
	}
	TmgBoxUpdate();
	TmgEnsureVisible(Coordinates(mTmgBoxLineB, TmgColumnAt(mTmgBoxLineB, mTmgBoxXB * mCharAdvance.x)));
}

// ------------------------------------------------------------ カーソルを足す・動かす

void TextEditor::TmgToggleCursor(const Coordinates& aAt)
{
	TmgEnterMulti();
	mTmgColumn = false;
	const auto same = std::find_if(mTmgCursors.begin(), mTmgCursors.end(), [&](const TmgCursor& cursor) { return cursor.Empty() ? cursor.mCaret == aAt : cursor.Start() <= aAt && aAt <= cursor.End(); });
	if (same != mTmgCursors.end() && mTmgCursors.size() > 1)
		mTmgCursors.erase(same);
	else if (same == mTmgCursors.end())
	{
		// (足したものが主なカーソル)
		for (TmgCursor& cursor : mTmgCursors)
			cursor.mPrimary = false;
		TmgCursor cursor;
		cursor.mAnchor = cursor.mCaret = aAt;
		cursor.mPrimary = true;
		mTmgCursors.push_back(cursor);
	}
	TmgNormalize();
}

// それぞれのカーソルの、上 (下) の行にもカーソルを足す
void TextEditor::TmgAddCursors(int aDirection)
{
	TmgEnterMulti();
	mTmgColumn = false;
	std::vector<TmgCursor> added;
	for (const TmgCursor& cursor : mTmgCursors)
	{
		const int anchorRow = TmgRowOfLine(cursor.mAnchor.mLine) + aDirection, caretRow = TmgRowOfLine(cursor.mCaret.mLine) + aDirection;
		if (std::min(anchorRow, caretRow) < 0 || std::max(anchorRow, caretRow) >= TmgRowCount())
			continue;
		TmgCursor copy = cursor;
		const float caretX = cursor.mX >= 0.0f ? cursor.mX : TmgXOf(cursor.mCaret);
		const float anchorX = cursor.Empty() ? caretX : TmgXOf(cursor.mAnchor);
		copy.mAnchor = Coordinates(TmgLineOfRow(anchorRow), TmgColumnAt(TmgLineOfRow(anchorRow), anchorX * mCharAdvance.x));
		copy.mCaret = Coordinates(TmgLineOfRow(caretRow), TmgColumnAt(TmgLineOfRow(caretRow), caretX * mCharAdvance.x));
		copy.mX = caretX;
		copy.mPrimary = false;
		added.push_back(copy);
	}
	const Coordinates seen = added.empty() ? mState.mCursorPosition : (aDirection > 0 ? added.back() : added.front()).mCaret;
	mTmgCursors.insert(mTmgCursors.end(), added.begin(), added.end());
	TmgNormalize();
	TmgEnsureVisible(seen);
}

// aCursor を動かした先 (aX: 上下へ動かすときの横の位置)
TextEditor::Coordinates TextEditor::TmgMoved(const TmgCursor& aCursor, TmgMove aMove, bool aSelect, bool aWord, float& aX) const
{
	const bool collapse = !aSelect && !aCursor.Empty(); // (選んでいるところをやめる)
	const Coordinates at = aCursor.mCaret;
	const int lineMax = (int)mLines.size() - 1;
	if (aMove != TmgMove::Up && aMove != TmgMove::Down && aMove != TmgMove::PageUp && aMove != TmgMove::PageDown)
		aX = -1.0f;
	switch (aMove)
	{
	case TmgMove::Left:
	{
		if (collapse && !aWord)
			return aCursor.Start();
		if (at.mColumn > 0)
			return Coordinates(at.mLine, aWord ? TmgWordColumn(at.mLine, at.mColumn, -1) : TmgNextColumn(at.mLine, at.mColumn, -1));
		const int row = TmgRowOfLine(at.mLine) - 1;
		return row < 0 ? at : Coordinates(TmgLineOfRow(row), GetLineMaxColumn(TmgLineOfRow(row)));
	}
	case TmgMove::Right:
	{
		if (collapse && !aWord)
			return aCursor.End();
		if (at.mColumn < GetLineMaxColumn(at.mLine))
			return Coordinates(at.mLine, aWord ? TmgWordColumn(at.mLine, at.mColumn, 1) : TmgNextColumn(at.mLine, at.mColumn, 1));
		const int row = TmgRowOfLine(at.mLine) + 1;
		return row >= TmgRowCount() ? at : Coordinates(TmgLineOfRow(row), 0);
	}
	case TmgMove::Up: case TmgMove::Down: case TmgMove::PageUp: case TmgMove::PageDown:
	{
		const bool up = aMove == TmgMove::Up || aMove == TmgMove::PageUp;
		const Coordinates from = collapse ? (up ? aCursor.Start() : aCursor.End()) : at;
		if (aX < 0.0f || from != at)
			aX = TmgXOf(from);
		const int amount = aMove == TmgMove::PageUp || aMove == TmgMove::PageDown ? std::max(1, GetPageSize() - 4) : 1;
		const int row = TmgRowOfLine(from.mLine) + (up ? -amount : amount);
		// (文の始まりより上は始まりへ、終わりより下は終わりへ)
		if (row < 0 && TmgRowOfLine(from.mLine) == 0)
			return Coordinates(0, 0);
		if (row >= TmgRowCount() && TmgRowOfLine(from.mLine) == TmgRowCount() - 1)
			return Coordinates(from.mLine, GetLineMaxColumn(from.mLine));
		const int line = TmgLineOfRow(std::max(0, std::min(TmgRowCount() - 1, row)));
		return Coordinates(line, TmgColumnAt(line, aX * mCharAdvance.x));
	}
	case TmgMove::Home:
		return Coordinates(at.mLine, 0);
	case TmgMove::End:
		return Coordinates(at.mLine, GetLineMaxColumn(at.mLine));
	case TmgMove::Top:
		return Coordinates(0, 0);
	default:
		return Coordinates(lineMax, GetLineMaxColumn(lineMax));
	}
}

void TextEditor::TmgMoveCursors(TmgMove aMove, bool aSelect, bool aWord)
{
	mTmgColumn = false;
	for (TmgCursor& cursor : mTmgCursors)
	{
		float x = cursor.mX;
		cursor.mCaret = TmgMoved(cursor, aMove, aSelect, aWord, x);
		cursor.mX = x;
		if (!aSelect)
			cursor.mAnchor = cursor.mCaret;
	}
	TmgNormalize();
	EnsureCursorVisible();
}

// TMG_KEYS: 既定のキーの割り当て
TextEditor::TmgKeyTable TextEditor::DefaultKeyTable()
{
	TmgKeyTable table;
	auto set = [&table](TmgKey key, std::initializer_list<ImGuiKeyChord> chords) { table[(size_t)key] = chords; };
	set(TmgKey::Undo, { ImGuiMod_Ctrl | ImGuiKey_Z, ImGuiMod_Alt | ImGuiKey_Backspace });
	set(TmgKey::Redo, { ImGuiMod_Ctrl | ImGuiKey_Y, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z });
	set(TmgKey::Copy, { ImGuiMod_Ctrl | ImGuiKey_C, ImGuiMod_Ctrl | ImGuiKey_Insert });
	set(TmgKey::Cut, { ImGuiMod_Ctrl | ImGuiKey_X, ImGuiMod_Shift | ImGuiKey_Delete });
	set(TmgKey::Paste, { ImGuiMod_Ctrl | ImGuiKey_V, ImGuiMod_Shift | ImGuiKey_Insert });
	set(TmgKey::SelectAll, { ImGuiMod_Ctrl | ImGuiKey_A });
	set(TmgKey::Delete, { ImGuiKey_Delete });
	set(TmgKey::Backspace, { ImGuiKey_Backspace, ImGuiMod_Shift | ImGuiKey_Backspace });
	set(TmgKey::Overwrite, { ImGuiKey_Insert });
	set(TmgKey::NewLine, { ImGuiKey_Enter, ImGuiKey_KeypadEnter });
	set(TmgKey::Indent, { ImGuiKey_Tab });
	set(TmgKey::Outdent, { ImGuiMod_Shift | ImGuiKey_Tab });
	set(TmgKey::Left, { ImGuiKey_LeftArrow });
	set(TmgKey::Right, { ImGuiKey_RightArrow });
	set(TmgKey::Up, { ImGuiKey_UpArrow });
	set(TmgKey::Down, { ImGuiKey_DownArrow });
	set(TmgKey::WordLeft, { ImGuiMod_Ctrl | ImGuiKey_LeftArrow });
	set(TmgKey::WordRight, { ImGuiMod_Ctrl | ImGuiKey_RightArrow });
	set(TmgKey::PageUp, { ImGuiKey_PageUp });
	set(TmgKey::PageDown, { ImGuiKey_PageDown });
	set(TmgKey::LineStart, { ImGuiKey_Home });
	set(TmgKey::LineEnd, { ImGuiKey_End });
	set(TmgKey::DocStart, { ImGuiMod_Ctrl | ImGuiKey_Home });
	set(TmgKey::DocEnd, { ImGuiMod_Ctrl | ImGuiKey_End });
	set(TmgKey::ColumnLeft, { ImGuiMod_Shift | ImGuiMod_Alt | ImGuiKey_LeftArrow, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiMod_Alt | ImGuiKey_LeftArrow });
	set(TmgKey::ColumnRight, { ImGuiMod_Shift | ImGuiMod_Alt | ImGuiKey_RightArrow, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiMod_Alt | ImGuiKey_RightArrow });
	set(TmgKey::ColumnUp, { ImGuiMod_Shift | ImGuiMod_Alt | ImGuiKey_UpArrow, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiMod_Alt | ImGuiKey_UpArrow });
	set(TmgKey::ColumnDown, { ImGuiMod_Shift | ImGuiMod_Alt | ImGuiKey_DownArrow, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiMod_Alt | ImGuiKey_DownArrow });
	set(TmgKey::ColumnPageUp, { ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiMod_Alt | ImGuiKey_PageUp });
	set(TmgKey::ColumnPageDown, { ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiMod_Alt | ImGuiKey_PageDown });
	set(TmgKey::AddCursorAbove, { ImGuiMod_Ctrl | ImGuiMod_Alt | ImGuiKey_UpArrow });
	set(TmgKey::AddCursorBelow, { ImGuiMod_Ctrl | ImGuiMod_Alt | ImGuiKey_DownArrow });
	set(TmgKey::MoveLinesUp, { ImGuiMod_Alt | ImGuiKey_UpArrow });
	set(TmgKey::MoveLinesDown, { ImGuiMod_Alt | ImGuiKey_DownArrow });
	set(TmgKey::MoveTextLeft, { ImGuiMod_Alt | ImGuiKey_LeftArrow });
	set(TmgKey::MoveTextRight, { ImGuiMod_Alt | ImGuiKey_RightArrow });
	set(TmgKey::AddNextOccurrence, { ImGuiMod_Ctrl | ImGuiKey_D });
	set(TmgKey::SelectAllOccurrences, { ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_L });
	set(TmgKey::SingleCursor, { ImGuiKey_Escape });
	return table;
}

const TextEditor::TmgKeyTable& TextEditor::TmgKeys() const
{
	static const TmgKeyTable kDefault = DefaultKeyTable();
	return mTmgKeys != nullptr ? *mTmgKeys : kDefault;
}

// キーを受ける (HandleKeyboardInputs の、文字の入力の前)。割り当ての表の、修飾キー (Ctrl・Shift・Alt) まで同じものを押したら、その操作をする
void TextEditor::TmgHandleKeys(bool aCtrl, bool aShift, bool aAlt)
{
	const TmgKeyTable& table = TmgKeys();
	const int mods = (aCtrl ? ImGuiMod_Ctrl : 0) | (aShift ? ImGuiMod_Shift : 0) | (aAlt ? ImGuiMod_Alt : 0) | (ImGui::GetIO().KeySuper ? ImGuiMod_Super : 0);
	bool select = false;
	// (aSelectable: Shift を足して押したら、選びながら)
	auto pressed = [&](TmgKey aKey, bool aSelectable) {
		for (const ImGuiKeyChord chord : table[(size_t)aKey])
		{
			const int want = chord & ImGuiMod_Mask_;
			const ImGuiKey key = (ImGuiKey)(chord & ~ImGuiMod_Mask_);
			if (key == ImGuiKey_None || !ImGui::IsKeyPressed(key))
				continue;
			if (want == mods || (aSelectable && (want & ImGuiMod_Shift) == 0 && (want | ImGuiMod_Shift) == mods))
			{
				select = want != mods;
				return true;
			}
		}
		return false;
	};
	const bool editable = !IsReadOnly();
	const int page = std::max(1, GetPageSize() - 4);
	if (editable && pressed(TmgKey::Undo, false))
		Undo();
	else if (editable && pressed(TmgKey::Redo, false))
		Redo();
	else if (pressed(TmgKey::Copy, false))
		Copy();
	else if (editable && pressed(TmgKey::Cut, false))
		Cut();
	else if (editable && pressed(TmgKey::Paste, false))
		Paste();
	else if (pressed(TmgKey::SelectAll, false))
		SelectAll();
	else if (editable && pressed(TmgKey::Delete, false))
		Delete();
	else if (editable && pressed(TmgKey::Backspace, false))
		Backspace();
	else if (pressed(TmgKey::Overwrite, false))
		mOverwrite ^= true;
	else if (editable && pressed(TmgKey::NewLine, false))
		EnterCharacter('\n', false);
	else if (editable && pressed(TmgKey::Indent, false))
		EnterCharacter('\t', false);
	else if (editable && pressed(TmgKey::Outdent, false))
		EnterCharacter('\t', true);
	else if (pressed(TmgKey::ColumnLeft, false))
		TmgBoxExtend(-1, 0);
	else if (pressed(TmgKey::ColumnRight, false))
		TmgBoxExtend(1, 0);
	else if (pressed(TmgKey::ColumnUp, false))
		TmgBoxExtend(0, -1);
	else if (pressed(TmgKey::ColumnDown, false))
		TmgBoxExtend(0, 1);
	else if (pressed(TmgKey::ColumnPageUp, false))
		TmgBoxExtend(0, -page);
	else if (pressed(TmgKey::ColumnPageDown, false))
		TmgBoxExtend(0, page);
	else if (pressed(TmgKey::AddCursorAbove, false))
		TmgAddCursors(-1);
	else if (pressed(TmgKey::AddCursorBelow, false))
		TmgAddCursors(1);
	else if (editable && pressed(TmgKey::MoveLinesUp, false))
		MoveLines(-1);
	else if (editable && pressed(TmgKey::MoveLinesDown, false))
		MoveLines(1);
	else if (editable && pressed(TmgKey::MoveTextLeft, false))
		TmgMoveText(-1);
	else if (editable && pressed(TmgKey::MoveTextRight, false))
		TmgMoveText(1);
	else if (pressed(TmgKey::AddNextOccurrence, false))
		AddNextOccurrence();
	else if (pressed(TmgKey::SelectAllOccurrences, false))
		SelectAllOccurrences();
	else if (mTmgBox && pressed(TmgKey::SingleCursor, false))
		TmgLeaveMulti();
	else
	{
		// 動かす (Shift を足して押したら、選びながら)
		struct Move
		{
			TmgKey mKey;
			TmgMove mMove;
			bool mWord;
		};
		const Move moves[] = {
			{ TmgKey::Left, TmgMove::Left, false }, { TmgKey::Right, TmgMove::Right, false }, { TmgKey::Up, TmgMove::Up, false }, { TmgKey::Down, TmgMove::Down, false },
			{ TmgKey::WordLeft, TmgMove::Left, true }, { TmgKey::WordRight, TmgMove::Right, true }, { TmgKey::PageUp, TmgMove::PageUp, false }, { TmgKey::PageDown, TmgMove::PageDown, false },
			{ TmgKey::LineStart, TmgMove::Home, false }, { TmgKey::LineEnd, TmgMove::End, false }, { TmgKey::DocStart, TmgMove::Top, false }, { TmgKey::DocEnd, TmgMove::Bottom, false },
		};
		for (const Move& move : moves)
		{
			if (!pressed(move.mKey, true))
				continue;
			if (mTmgBox)
			{
				TmgMoveCursors(move.mMove, select, move.mWord);
				break;
			}
			switch (move.mMove)
			{
			case TmgMove::Left: MoveLeft(1, select, move.mWord); break;
			case TmgMove::Right: MoveRight(1, select, move.mWord); break;
			case TmgMove::Up: MoveUp(1, select); break;
			case TmgMove::Down: MoveDown(1, select); break;
			case TmgMove::PageUp: MoveUp(page, select); break;
			case TmgMove::PageDown: MoveDown(page, select); break;
			case TmgMove::Home: MoveHome(select); break;
			case TmgMove::End: MoveEnd(select); break;
			case TmgMove::Top: MoveTop(select); break;
			default: MoveBottom(select); break;
			}
			break;
		}
	}
}

// ------------------------------------------------------------ 選んでいる文

bool TextEditor::TmgBoxWide() const
{
	return std::any_of(mTmgCursors.begin(), mTmgCursors.end(), [](const TmgCursor& cursor) { return !cursor.Empty(); });
}

std::string TextEditor::TmgBoxText() const
{
	std::string text;
	bool first = true;
	for (const TmgCursor& cursor : mTmgCursors)
	{
		if (cursor.Empty())
			continue;
		if (!first)
			text += '\n';
		first = false;
		text += GetText(cursor.Start(), cursor.End());
	}
	return text;
}

// 写す文: 選んでいるところを改行でつなぐ (選んでいないカーソルは、その行。同じ行は 1 度だけ)。
// aLines: どのカーソルも選んでいない (行ごと写す: 行のそれぞれの後ろに改行を付ける。VS Code と同じ)
std::string TextEditor::TmgCopyText(bool& aLines) const
{
	std::vector<TmgCursor> cursors = mTmgCursors;
	if (!mTmgBox)
	{
		TmgCursor cursor;
		cursor.mAnchor = mState.mSelectionStart;
		cursor.mCaret = mState.mSelectionEnd;
		if (!(mState.mSelectionStart < mState.mSelectionEnd))
			cursor.mAnchor = cursor.mCaret = GetActualCursorCoordinates();
		cursors = { cursor };
	}
	aLines = std::all_of(cursors.begin(), cursors.end(), [](const TmgCursor& cursor) { return cursor.Empty(); });
	std::string text;
	int previous = -1;
	for (const TmgCursor& cursor : cursors)
	{
		const int line = cursor.mCaret.mLine;
		if (cursor.Empty() && line == previous)
			continue;
		if (!aLines && previous >= 0)
			text += '\n';
		previous = line;
		text += cursor.Empty() ? GetText(Coordinates(line, 0), Coordinates(line, GetLineMaxColumn(line))) : GetText(cursor.Start(), cursor.End());
		if (aLines)
			text += '\n';
	}
	return text;
}

std::string& TextEditor::TmgLineClip()
{
	return mTmgLineClip != nullptr ? *mTmgLineClip : mTmgLineClipOwn;
}

// 写す (Copy の中身。行ごと写したら、その文を覚えておく)
void TextEditor::TmgCopy()
{
	bool lines = false;
	const std::string text = TmgCopyText(lines);
	if (text.empty())
		return;
	ImGui::SetClipboardText(text.c_str());
	TmgLineClip() = lines ? text : std::string();
}

// 切り取る (Cut の中身): 複数のカーソル・選んでいないとき (行ごと) はここで。カーソルが 1 つで選んでいれば false (元の処理)
bool TextEditor::TmgCut()
{
	if (!mTmgBox && HasSelection())
		return false;
	TmgEnterMulti();
	TmgCopy();
	if (TmgBoxWide())
	{
		TmgBoxReplace({ std::string() });
		return true;
	}
	// 行ごと消す (カーソルは、同じ列のまま次の行へ。最後の行なら前の行へ)
	const int lineMax = (int)mLines.size() - 1;
	std::vector<int> lines;
	for (const TmgCursor& cursor : mTmgCursors)
	{
		if (lines.empty() || lines.back() != cursor.mCaret.mLine)
			lines.push_back(cursor.mCaret.mLine);
	}
	std::vector<TmgEdit> edits;
	for (const int line : lines)
	{
		if (line < lineMax)
			edits.push_back({ Coordinates(line, 0), Coordinates(line + 1, 0), std::string() });
		else if (line > 0)
			edits.push_back({ Coordinates(line - 1, GetLineMaxColumn(line - 1)), Coordinates(line, GetLineMaxColumn(line)), std::string() });
		else
			edits.push_back({ Coordinates(line, 0), Coordinates(line, GetLineMaxColumn(line)), std::string() });
	}
	std::vector<TmgCursor> cursors = mTmgCursors;
	for (TmgCursor& cursor : cursors)
	{
		const int line = cursor.mCaret.mLine;
		const int before = (int)(std::lower_bound(lines.begin(), lines.end(), line) - lines.begin());
		cursor.mCaret.mLine = std::max(0, line - before - (line == lineMax && line > 0 ? 1 : 0));
		cursor.mAnchor = cursor.mCaret;
	}
	TmgApply(std::move(edits), TmgAfter::Keep, &cursors);
	return true;
}

// aText のあるところ全部 (文の順。大文字と小文字は区別する。aWholeWord: 前後が語の文字でないところだけ)
std::vector<std::pair<TextEditor::Coordinates, TextEditor::Coordinates>> TextEditor::TmgFindAll(const std::string& aText, bool aWholeWord) const
{
	std::vector<std::pair<Coordinates, Coordinates>> found;
	if (aText.empty())
		return found;
	// (文全体を、行を '\n' でつないで探す)
	std::string all;
	std::vector<size_t> heads;
	for (size_t i = 0; i < mLines.size(); ++i)
	{
		heads.push_back(all.size());
		for (const auto& glyph : mLines[i])
			all += (char)glyph.mChar;
		if (i + 1 < mLines.size())
			all += '\n';
	}
	auto isWord = [](char c) { return (unsigned char)c >= 0x80 || isalnum((unsigned char)c) != 0 || c == '_'; };
	auto at = [&](size_t offset) {
		const int line = (int)(std::upper_bound(heads.begin(), heads.end(), offset) - heads.begin()) - 1;
		return Coordinates(line, GetCharacterColumn(line, (int)(offset - heads[(size_t)line])));
	};
	for (size_t start = all.find(aText); start != std::string::npos; start = all.find(aText, start + 1))
	{
		const size_t end = start + aText.size();
		if (aWholeWord && ((start > 0 && isWord(all[start - 1])) || (end < all.size() && isWord(all[end]))))
			continue;
		found.emplace_back(at(start), at(end));
	}
	return found;
}

// 語の文字 (英数・'_'・日本語など。UTF-8 の 2 バイト目からも)
static bool TmgIsWordByte(TextEditor::Char aChar)
{
	return aChar >= 0x80 || isalnum((int)aChar) != 0 || aChar == '_';
}

// aAt のところの語 (aAt が語の終わりなら、その前の語)。無ければ aStart == aEnd
void TextEditor::TmgWordAt(const Coordinates& aAt, Coordinates& aStart, Coordinates& aEnd) const
{
	aStart = aEnd = aAt;
	if (aAt.mLine < 0 || aAt.mLine >= (int)mLines.size())
		return;
	const auto& line = mLines[aAt.mLine];
	int index = GetCharacterIndex(aAt);
	if ((index >= (int)line.size() || !TmgIsWordByte(line[index].mChar)) && (index == 0 || !TmgIsWordByte(line[index - 1].mChar)))
		return;
	int first = index, last = index;
	while (first > 0 && TmgIsWordByte(line[first - 1].mChar))
		--first;
	while (last < (int)line.size() && TmgIsWordByte(line[last].mChar))
		++last;
	aStart = Coordinates(aAt.mLine, GetCharacterColumn(aAt.mLine, first));
	aEnd = Coordinates(aAt.mLine, GetCharacterColumn(aAt.mLine, last));
}

// [aStart, aEnd) がちょうど 1 つの語か (語の文字だけで、前後が語の文字でない)
bool TextEditor::TmgWholeWord(const Coordinates& aStart, const Coordinates& aEnd) const
{
	if (aStart.mLine != aEnd.mLine || !(aStart < aEnd))
		return false;
	Coordinates start, end;
	TmgWordAt(aStart, start, end);
	return start == aStart && end == aEnd;
}

void TextEditor::SetSelections(const std::vector<std::pair<Coordinates, Coordinates>>& aRanges)
{
	if (aRanges.empty())
		return;
	ClearBoxSelection();
	for (const auto& range : aRanges)
	{
		TmgCursor cursor;
		cursor.mAnchor = range.first;
		cursor.mCaret = range.second;
		cursor.mPrimary = mTmgCursors.empty();
		mTmgCursors.push_back(cursor);
	}
	mTmgBox = true;
	TmgNormalize();
	EnsureCursorVisible();
}

void TextEditor::ReplaceSelections(const std::string& aText)
{
	if (IsReadOnly())
		return;
	TmgEnterMulti();
	TmgBoxReplace({ aText });
}

// VS Code の Ctrl+D: 選んでいなければ、カーソルのところの語を選ぶ。選んでいれば、主なカーソルの文と同じ次のところにカーソルを足す (それが主なカーソル)
void TextEditor::AddNextOccurrence()
{
	if (!mTmgBox && !HasSelection())
	{
		const Coordinates at = GetActualCursorCoordinates();
		Coordinates start, end;
		TmgWordAt(at, start, end);
		if (start < end)
		{
			SetSelection(start, end);
			mState.mCursorPosition = end;
		}
		return;
	}
	TmgEnterMulti();
	mTmgColumn = false;
	const TmgCursor primary = TmgPrimary();
	if (primary.Empty())
	{
		// (選んでいないカーソルは、それぞれの語を選ぶ)
		for (TmgCursor& cursor : mTmgCursors)
		{
			if (!cursor.Empty())
				continue;
			const Coordinates at = cursor.mCaret;
			TmgWordAt(at, cursor.mAnchor, cursor.mCaret);
		}
		TmgNormalize();
		return;
	}
	const auto found = TmgFindAll(GetText(primary.Start(), primary.End()), TmgWholeWord(primary.Start(), primary.End()));
	// (主なカーソルの後ろから探し、終わりまで行ったら頭から。もうカーソルのあるところは飛ばす)
	auto taken = [&](const std::pair<Coordinates, Coordinates>& range) {
		return std::any_of(mTmgCursors.begin(), mTmgCursors.end(), [&](const TmgCursor& cursor) { return cursor.Start() == range.first && cursor.End() == range.second; });
	};
	const auto after = std::find_if(found.begin(), found.end(), [&](const auto& range) { return !(range.first < primary.End()) && !taken(range); });
	const auto next = after != found.end() ? after : std::find_if(found.begin(), found.end(), [&](const auto& range) { return !taken(range); });
	if (next != found.end())
	{
		for (TmgCursor& cursor : mTmgCursors)
			cursor.mPrimary = false;
		TmgCursor cursor;
		cursor.mAnchor = next->first;
		cursor.mCaret = next->second;
		cursor.mPrimary = true;
		mTmgCursors.push_back(cursor);
	}
	TmgNormalize();
	EnsureCursorVisible();
}

// VS Code の Ctrl+Shift+L: 選んでいる文 (選んでいなければ、カーソルのところの語) と同じところを、全部選ぶ
void TextEditor::SelectAllOccurrences()
{
	Coordinates start, end;
	bool word = false;
	if (mTmgBox)
	{
		start = TmgPrimary().Start();
		end = TmgPrimary().End();
	}
	else if (HasSelection())
	{
		start = mState.mSelectionStart;
		end = mState.mSelectionEnd;
	}
	if (!(start < end))
	{
		const Coordinates at = mTmgBox ? TmgPrimary().mCaret : GetActualCursorCoordinates();
		TmgWordAt(at, start, end);
		word = true;
	}
	if (!(start < end))
		return;
	auto found = TmgFindAll(GetText(start, end), word || TmgWholeWord(start, end));
	// (今のところを主なカーソルに)
	const auto here = std::find_if(found.begin(), found.end(), [&](const auto& range) { return range.first == start; });
	if (here != found.end())
		std::rotate(found.begin(), here, here + 1);
	SetSelections(found);
}

// ------------------------------------------------------------ 書き換え

// aEdits (文の順。重なっていれば詰める) をまとめて書き換え、1 つの「元に戻す」の記録にする。
// aAfter: 書き換えた後のカーソル。aCursors があれば、それにする
void TextEditor::TmgApply(std::vector<TmgEdit> aEdits, TmgAfter aAfter, const std::vector<TmgCursor>* aCursors)
{
	if (IsReadOnly() || aEdits.empty())
		return;
	mTmgColumn = false;
	for (size_t i = 1; i < aEdits.size(); ++i)
	{
		if (aEdits[i].mStart < aEdits[i - 1].mEnd)
			aEdits[i].mStart = aEdits[i - 1].mEnd;
		if (aEdits[i].mEnd < aEdits[i].mStart)
			aEdits[i].mEnd = aEdits[i].mStart;
	}
	// 書き換えの前の位置 (バイト) と、後の位置
	struct Place
	{
		int mLine = 0;
		int mByte = 0;
	};
	struct Span
	{
		Place mOldStart, mOldEnd, mNewStart, mNewEnd;
	};
	auto placeOf = [&](const Coordinates& at) { return Place{ at.mLine, GetCharacterIndex(at) }; };
	std::vector<Span> spans;
	int lineDelta = 0;
	for (const TmgEdit& edit : aEdits)
	{
		Span span;
		span.mOldStart = placeOf(edit.mStart);
		span.mOldEnd = placeOf(edit.mEnd);
		span.mNewStart = Place{ span.mOldStart.mLine + lineDelta, span.mOldStart.mByte };
		if (!spans.empty() && spans.back().mOldEnd.mLine == span.mOldStart.mLine)
			span.mNewStart.mByte = spans.back().mNewEnd.mByte + (span.mOldStart.mByte - spans.back().mOldEnd.mByte);
		const int breaks = (int)std::count(edit.mText.begin(), edit.mText.end(), '\n');
		const size_t tail = edit.mText.rfind('\n');
		span.mNewEnd = breaks == 0 ? Place{ span.mNewStart.mLine, span.mNewStart.mByte + (int)edit.mText.size() } : Place{ span.mNewStart.mLine + breaks, (int)(edit.mText.size() - tail - 1) };
		lineDelta = span.mNewEnd.mLine - span.mOldEnd.mLine;
		spans.push_back(span);
	}
	// (inclusive: そこに入れた文の後ろ)
	auto mapped = [&](const Place& at, bool inclusive) {
		const Span* last = nullptr;
		for (const Span& span : spans)
		{
			if (span.mOldStart.mLine < at.mLine || (span.mOldStart.mLine == at.mLine && (span.mOldStart.mByte < at.mByte || (inclusive && span.mOldStart.mByte == at.mByte))))
				last = &span;
		}
		if (last == nullptr)
			return at;
		if (at.mLine == last->mOldEnd.mLine && at.mByte >= last->mOldEnd.mByte)
			return Place{ last->mNewEnd.mLine, last->mNewEnd.mByte + (at.mByte - last->mOldEnd.mByte) };
		if (at.mLine > last->mOldEnd.mLine)
			return Place{ at.mLine + (last->mNewEnd.mLine - last->mOldEnd.mLine), at.mByte };
		return last->mNewEnd; // (消した中)
	};
	std::vector<std::pair<Place, Place>> places; // (カーソルの選び始め・今の位置)
	for (size_t i = 0; i < mTmgCursors.size(); ++i)
	{
		const TmgCursor& cursor = mTmgCursors[i];
		if (aAfter == TmgAfter::Collapse && i < spans.size())
			places.emplace_back(spans[i].mNewEnd, spans[i].mNewEnd);
		else
		{
			const bool carry = aAfter == TmgAfter::Carry && !cursor.Empty(), push = aAfter == TmgAfter::Push;
			places.emplace_back(mapped(placeOf(cursor.mAnchor), push || (carry && cursor.mAnchor == cursor.Start())), mapped(placeOf(cursor.mCaret), push || (carry && cursor.mCaret == cursor.Start())));
		}
	}

	TmgUndoCursors cursors;
	cursors.mBefore = mTmgCursors;
	const int first = aEdits.front().mStart.mLine, last = aEdits.back().mEnd.mLine;
	UndoRecord u;
	u.mBefore = mState;
	u.mRemovedStart = u.mAddedStart = Coordinates(first, 0);
	u.mRemovedEnd = Coordinates(last, GetLineMaxColumn(last));
	u.mRemoved = GetText(u.mRemovedStart, u.mRemovedEnd);
	for (size_t i = aEdits.size(); i-- > 0;)
	{
		const TmgEdit& edit = aEdits[i];
		if (edit.mStart < edit.mEnd)
			DeleteRange(edit.mStart, edit.mEnd);
		Coordinates at = edit.mStart;
		if (!edit.mText.empty())
			InsertTextAt(at, edit.mText.c_str());
	}
	const int newLast = last + lineDelta;
	u.mAddedEnd = Coordinates(newLast, GetLineMaxColumn(newLast));
	u.mAdded = GetText(u.mAddedStart, u.mAddedEnd);
	for (size_t i = 0; i < mTmgCursors.size(); ++i)
	{
		TmgCursor& cursor = mTmgCursors[i];
		cursor.mAnchor = Coordinates(places[i].first.mLine, GetCharacterColumn(places[i].first.mLine, places[i].first.mByte));
		cursor.mCaret = Coordinates(places[i].second.mLine, GetCharacterColumn(places[i].second.mLine, places[i].second.mByte));
		cursor.mX = -1.0f;
	}
	if (aCursors != nullptr)
		mTmgCursors = *aCursors;
	TmgNormalize();
	u.mAfter = mState;
	if (u.mAdded != u.mRemoved)
	{
		cursors.mAfter = mTmgCursors;
		AddUndo(u);
		mTmgUndoCursors[mUndoIndex - 1] = std::move(cursors);
		mTextChanged = true;
		Colorize(first - 1, newLast - first + 2);
	}
	EnsureCursorVisible();
}

// カーソルごとに、選んでいるところを aTexts に置き換える (1 つなら、全部に同じもの)
void TextEditor::TmgBoxReplace(const std::vector<std::string>& aTexts)
{
	std::vector<TmgEdit> edits;
	for (size_t i = 0; i < mTmgCursors.size() && !aTexts.empty(); ++i)
		edits.push_back({ mTmgCursors[i].Start(), mTmgCursors[i].End(), aTexts[std::min(i, aTexts.size() - 1)] });
	TmgApply(std::move(edits), TmgAfter::Collapse);
}

// Backspace (aDirection = -1)・Delete (1): 選んでいればその中を、選んでいなければ隣の 1 文字 (行の端なら改行) を消す
void TextEditor::TmgBoxErase(int aDirection)
{
	std::vector<TmgEdit> edits;
	for (const TmgCursor& cursor : mTmgCursors)
	{
		TmgEdit edit{ cursor.Start(), cursor.End(), std::string() };
		if (cursor.Empty())
		{
			const Coordinates at = cursor.mCaret;
			if (aDirection < 0)
			{
				if (at.mColumn > 0)
					edit.mStart = Coordinates(at.mLine, TmgNextColumn(at.mLine, at.mColumn, -1));
				else if (at.mLine > 0)
					edit.mStart = Coordinates(at.mLine - 1, GetLineMaxColumn(at.mLine - 1));
			}
			else if (at.mColumn < GetLineMaxColumn(at.mLine))
				edit.mEnd = Coordinates(at.mLine, TmgNextColumn(at.mLine, at.mColumn, 1));
			else if (at.mLine + 1 < (int)mLines.size())
				edit.mEnd = Coordinates(at.mLine + 1, 0);
		}
		edits.push_back(edit);
	}
	TmgApply(std::move(edits), TmgAfter::Collapse);
}

// 選んでいる行の字下げを足す (aOut: 減らす)
void TextEditor::TmgIndent(bool aOut)
{
	std::vector<TmgEdit> edits;
	int previous = -1;
	for (const TmgCursor& cursor : mTmgCursors)
	{
		// (選んだ終わりが行の頭なら、その行は含めない)
		const int last = cursor.End().mColumn == 0 && cursor.End().mLine > cursor.Start().mLine ? cursor.End().mLine - 1 : cursor.End().mLine;
		for (int line = std::max(cursor.Start().mLine, previous + 1); line <= last; ++line)
		{
			previous = line;
			if (!aOut)
			{
				edits.push_back({ Coordinates(line, 0), Coordinates(line, 0), "\t" });
				continue;
			}
			int column = 0;
			if (!mLines[line].empty() && mLines[line].front().mChar == '\t')
				column = mTabSize;
			else
			{
				while (column < mTabSize && column < (int)mLines[line].size() && mLines[line][column].mChar == ' ')
					++column;
			}
			if (column > 0)
				edits.push_back({ Coordinates(line, 0), Coordinates(line, column), std::string() });
		}
	}
	TmgApply(std::move(edits), TmgAfter::Keep);
}

// aLine 行目の、畳んだ中も含めた終わりの行
int TextEditor::TmgRowEnd(int aLine) const
{
	const int row = TmgRowOfLine(aLine);
	return row + 1 < TmgRowCount() ? TmgLineOfRow(row + 1) - 1 : (int)mLines.size() - 1;
}

// Alt + 上下: 行を移す (VS Code と同じ)。畳んだ行は、中も一緒に移す・またぐ
void TextEditor::MoveLines(int aDirection)
{
	if (IsReadOnly())
		return;
	TmgEnterMulti();
	mTmgColumn = false;
	const int lineMax = (int)mLines.size() - 1;
	// 移す行のまとまり (隣り合うものは 1 つに) と、入れ替える相手の行
	struct Block
	{
		int mFirst = 0, mLast = 0;
		int mOtherFirst = 0, mOtherLast = -1;

		int Size() const { return mLast - mFirst + 1; }
		int OtherSize() const { return mOtherLast - mOtherFirst + 1; }
	};
	std::vector<Block> blocks;
	std::vector<size_t> blockOf; // (カーソルごと)
	for (const TmgCursor& cursor : mTmgCursors)
	{
		// (選んだ終わりが行の頭なら、その行は含めない)
		const int end = cursor.End().mColumn == 0 && cursor.End().mLine > cursor.Start().mLine ? cursor.End().mLine - 1 : cursor.End().mLine;
		const int first = TmgLineOfRow(TmgRowOfLine(cursor.Start().mLine)), last = TmgRowEnd(end);
		if (blocks.empty() || first > blocks.back().mLast + 1)
			blocks.push_back({ first, last });
		else
			blocks.back().mLast = std::max(blocks.back().mLast, last);
		blockOf.push_back(blocks.size() - 1);
	}
	std::vector<TmgEdit> edits;
	for (Block& block : blocks)
	{
		const Coordinates blockEnd(block.mLast, GetLineMaxColumn(block.mLast));
		if (aDirection < 0 && block.mFirst > 0)
		{
			block.mOtherLast = block.mFirst - 1;
			block.mOtherFirst = TmgLineOfRow(TmgRowOfLine(block.mOtherLast));
			const Coordinates from(block.mOtherFirst, 0), to(block.mOtherLast, GetLineMaxColumn(block.mOtherLast));
			edits.push_back({ from, Coordinates(block.mFirst, 0), std::string() });
			edits.push_back({ blockEnd, blockEnd, "\n" + GetText(from, to) });
		}
		else if (aDirection > 0 && block.mLast < lineMax)
		{
			block.mOtherFirst = block.mLast + 1;
			block.mOtherLast = TmgRowEnd(block.mOtherFirst);
			const Coordinates from(block.mOtherFirst, 0), to(block.mOtherLast, GetLineMaxColumn(block.mOtherLast));
			edits.push_back({ Coordinates(block.mFirst, 0), Coordinates(block.mFirst, 0), GetText(from, to) + "\n" });
			edits.push_back({ blockEnd, to, std::string() });
		}
	}
	if (edits.empty())
	{
		TmgNormalize();
		return;
	}
	std::vector<TmgCursor> cursors = mTmgCursors;
	for (size_t i = 0; i < cursors.size(); ++i)
	{
		const int shift = aDirection * blocks[blockOf[i]].OtherSize();
		cursors[i].mAnchor.mLine += shift;
		cursors[i].mCaret.mLine += shift;
	}
	// (畳んでいる範囲も、行と一緒に移す)
	auto movedLine = [&](int line) {
		for (const Block& block : blocks)
		{
			if (line >= block.mFirst && line <= block.mLast)
				return line + aDirection * block.OtherSize();
			if (line >= block.mOtherFirst && line <= block.mOtherLast)
				return line - aDirection * block.Size();
		}
		return line;
	};
	std::unordered_set<int> folded;
	for (int line : mTmgFolded)
		folded.insert(movedLine(line));
	std::vector<std::pair<int, int>> regions;
	for (const auto& region : mTmgFoldRegions)
	{
		if (const std::pair<int, int> moved(movedLine(region.first), movedLine(region.second)); moved.second > moved.first)
			regions.push_back(moved);
	}
	TmgApply(std::move(edits), TmgAfter::Keep, &cursors);
	mTmgFolded = std::move(folded);
	mTmgFoldRegions = std::move(regions);
	std::sort(mTmgFoldRegions.begin(), mTmgFoldRegions.end());
	mTmgFoldDirty = true;
	EnsureCursorVisible();
}

// Alt + 左右: 選んでいるところを、隣の 1 文字の向こうへ移す (行の端では止まる)。選んでいなければ false
bool TextEditor::TmgMoveText(int aDirection)
{
	if (IsReadOnly() || !HasSelection())
		return false;
	TmgEnterMulti();
	mTmgColumn = false;
	std::vector<TmgEdit> edits;
	for (size_t i = 0; i < mTmgCursors.size();)
	{
		// (続けて選んでいるものは、まとめて)
		size_t last = i;
		while (last + 1 < mTmgCursors.size() && mTmgCursors[last].End() == mTmgCursors[last + 1].Start())
			++last;
		const Coordinates start = mTmgCursors[i].Start(), end = mTmgCursors[last].End();
		i = last + 1;
		if (start == end)
			continue;
		if (aDirection < 0 && start.mColumn > 0)
		{
			const Coordinates previous(start.mLine, TmgNextColumn(start.mLine, start.mColumn, -1));
			edits.push_back({ previous, start, std::string() });
			edits.push_back({ end, end, GetText(previous, start) });
		}
		else if (aDirection > 0 && end.mColumn < GetLineMaxColumn(end.mLine))
		{
			const Coordinates next(end.mLine, TmgNextColumn(end.mLine, end.mColumn, 1));
			edits.push_back({ start, start, GetText(end, next) });
			edits.push_back({ end, next, std::string() });
		}
	}
	if (edits.empty())
		TmgNormalize();
	else
		TmgApply(std::move(edits), TmgAfter::Carry);
	return true;
}

// 文字を入れる (いつも true: 元の処理はしない)
bool TextEditor::TmgBoxCharacter(ImWchar aChar, bool aShift)
{
	if (aChar == '\n')
	{
		// (字下げをそろえる)
		std::vector<std::string> texts;
		for (const TmgCursor& cursor : mTmgCursors)
		{
			std::string text = "\n";
			const auto& line = mLines[cursor.Start().mLine];
			const int limit = GetCharacterIndex(cursor.Start());
			for (int i = 0; mLanguageDefinition.mAutoIndentation && i < limit && (line[i].mChar == ' ' || line[i].mChar == '\t'); ++i)
				text += (char)line[i].mChar;
			texts.push_back(text);
		}
		TmgBoxReplace(texts);
		return true;
	}
	if (aChar == '\t')
	{
		const bool lines = std::any_of(mTmgCursors.begin(), mTmgCursors.end(), [](const TmgCursor& cursor) { return cursor.Start().mLine != cursor.End().mLine; });
		if (aShift || lines)
		{
			TmgIndent(aShift);
			return true;
		}
	}
	char buf[7];
	const int length = ImTextCharToUtf8(buf, 7, aChar);
	if (length > 0)
		TmgBoxReplace({ std::string(buf, (size_t)length) });
	return true;
}

// 貼り付け: 行の数がカーソルの数と同じなら 1 行ずつ、違えばそれぞれに全部。
// 行ごと写した文 (TmgCopy) を、選んでいないカーソルに貼るなら、その行の頭に入れる (VS Code と同じ)。カーソルが 1 つで、そうでなければ元の処理 (false)
bool TextEditor::TmgBoxPaste(const char* aText)
{
	std::string text;
	for (const char* p = aText; *p != '\0'; ++p)
	{
		if (*p != '\r')
			text += *p;
	}
	const bool lines = !text.empty() && text == TmgLineClip() && !HasSelection();
	if (!mTmgBox && !lines)
		return false;
	TmgEnterMulti();
	std::vector<std::string> pieces(1);
	for (size_t i = 0; i < text.size(); ++i)
	{
		if (text[i] != '\n')
			pieces.back() += text[i];
		else if (i + 1 < text.size()) // (終わりの改行は数えない)
			pieces.emplace_back();
	}
	if (lines)
	{
		std::vector<std::string> parts;
		for (size_t start = 0; start < text.size();)
		{
			const size_t end = text.find('\n', start);
			parts.push_back(text.substr(start, end == std::string::npos ? std::string::npos : end + 1 - start));
			start = end == std::string::npos ? text.size() : end + 1;
		}
		std::vector<TmgEdit> edits;
		for (size_t i = 0; i < mTmgCursors.size(); ++i)
		{
			const Coordinates head(mTmgCursors[i].mCaret.mLine, 0);
			edits.push_back({ head, head, parts.size() == mTmgCursors.size() ? parts[i] : text });
		}
		TmgApply(std::move(edits), TmgAfter::Push);
		return true;
	}
	if (pieces.size() == mTmgCursors.size())
		TmgBoxReplace(pieces);
	else
		TmgBoxReplace({ text });
	return true;
}

// ------------------------------------------------------------ 元に戻す

// aFrom 番目から後ろの記録を捨てる (AddUndo が、そこから書き直す)
void TextEditor::TmgForgetCursors(int aFrom)
{
	mTmgUndoCursors.erase(mTmgUndoCursors.lower_bound(aFrom), mTmgUndoCursors.end());
}

// aIndex 番目の記録を元に戻した (やり直した) 後: そのときのカーソルに
void TextEditor::TmgRestoreCursors(int aIndex, bool aAfter)
{
	const auto found = mTmgUndoCursors.find(aIndex);
	if (found == mTmgUndoCursors.end())
		return;
	const std::vector<TmgCursor>& cursors = aAfter ? found->second.mAfter : found->second.mBefore;
	if (cursors.size() < 2)
		return;
	mTmgCursors = cursors;
	mTmgBox = true;
	TmgNormalize();
}

// ------------------------------------------------------------ 描画

// aLine 行目の、選んでいるところとカーソル (主なカーソルは、ふつうに描く)
void TextEditor::TmgBoxDraw(int aLine, const ImVec2& aLineStart) const
{
	auto drawList = ImGui::GetWindowDrawList();
	auto xOf = [&](int column) { return aLineStart.x + mTextStart + TextDistanceToLineStart(Coordinates(aLine, column)); };
	const auto now = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
	const bool blink = ImGui::IsWindowFocused() && now - mStartTime > 400;
	auto cursor = std::lower_bound(mTmgCursors.begin(), mTmgCursors.end(), aLine, [](const TmgCursor& a, int line) { return a.End().mLine < line; });
	for (; cursor != mTmgCursors.end() && cursor->Start().mLine <= aLine; ++cursor)
	{
		if (!cursor->Empty())
		{
			const float left = xOf(cursor->Start().mLine == aLine ? cursor->Start().mColumn : 0);
			const float right = cursor->End().mLine == aLine ? xOf(cursor->End().mColumn) : xOf(GetLineMaxColumn(aLine)) + mCharAdvance.x;
			if (right > left)
				drawList->AddRectFilled(ImVec2(left, aLineStart.y), ImVec2(right, aLineStart.y + mCharAdvance.y), mPalette[(int)PaletteIndex::Selection]);
		}
		if (blink && !cursor->mPrimary && cursor->mCaret.mLine == aLine)
		{
			const float x = xOf(cursor->mCaret.mColumn);
			drawList->AddRectFilled(ImVec2(x, aLineStart.y), ImVec2(x + 1.0f, aLineStart.y + mCharAdvance.y), mPalette[(int)PaletteIndex::Cursor]);
		}
	}
}
