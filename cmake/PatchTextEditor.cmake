# ImGuiColorTextEdit (取ってきたソース。作業フォルダはそのソースのフォルダ) に、色分けを行単位で自分で行う入り口を足す。
# (FetchContent の PATCH_COMMAND から cmake -P で呼ぶ。外のツール (patch・git) は使わない)
#
#   - LanguageDefinition::mColorizeRange: あれば、行 [from, to) の色を決めるときに、字句ごとの mTokenize と正規表現の代わりに呼ぶ。
#     全部の行 (Lines) を渡すので、前の行の様子 (譜面の #START〜#END の中か) やその行全体を見て色を決められる
#   - TextEditor::Recolorize(): 全部の行を色分けし直す (#START・#END を書き換えて、後ろの行の色が変わるとき)
#   - PaletteIndex::Chart0〜Chart3: 譜面の音符の色に使う欄 (大音符・大連打・風船。Chart3 は今は使っていない)
#   - カーソルを動かした・入力したときは、カーソルの点滅を出したままから始め直す (動かしている間は消えない)
#   - 行番号を押したら、その行を (改行も含めて) 選ぶ。ドラッグで選んでいる間は、窓の外に出ても選択を伸ばし、窓の端の外なら送る (上下・左右)
#   - マウスが乗っている文字の位置・カーソルの画面の位置を外から使える (命令の説明・入力の候補を出すため)
#   - 畳める範囲を渡して、行を畳む・開く (行番号と文の間の印を押す。畳んだ中にカーソルが入ったら開く)
#   - Shift を押したままの Backspace でも消す (元は Shift を押していると何もしない)
#   - コードからカーソルを動かした (書き換えた) 後は、カーソルの見えるところへ送るだけで、フォーカスは移さない
#   - 矩形選択と複数のカーソル (動きは VS Code に合わせる)・キーの割り当ての表・選んでいないときの行ごとの切り取り。中身は cmake/TextEditorBox.inl (TextEditor.cpp の終わりで読み込む)・宣言は cmake/TextEditorBoxMembers.inl (TextEditor.h のクラスの中で読み込む)
#   - mColorizeRange があるときは、色分けをまとめて (1 フレームに 4000 行ずつ。元は 10 行ずつ) 行い、
#     コメントを探す全文の走査 (書き換えるたびに全部の文字を見る) をしない (譜面の色分けはコメントも自分で塗る。大きな譜面で重いため)
#
# 取ってきたときのほか、CMake の構成のたびにも当てる (CMakeLists.txt。足した欄を、前に取ってきたソースにも当てるため)
#
# 何度当てても同じ (当ててあれば何もしない)。元の文が見つからなければ止める (ImGuiColorTextEdit を上げたら、ここを直す)

set(marker "TMG_COLORIZE_RANGE")

function(patch_file file anchor replacement)
	file(READ "${file}" text)
	string(FIND "${text}" "${marker}" found)
	if(NOT found EQUAL -1)
		return()
	endif()
	string(FIND "${text}" "${anchor}" at)
	if(at EQUAL -1)
		message(FATAL_ERROR "PatchTextEditor: '${anchor}' not found in ${file}")
	endif()
	string(REPLACE "${anchor}" "${replacement}" text "${text}")
	file(WRITE "${file}" "${text}")
endfunction()

patch_file("TextEditor.h" "		TokenizeCallback mTokenize;"
"		TokenizeCallback mTokenize;

		// ${marker}: (TaikoManyGimmicks で足したもの) 行 [from, to) の色を自分で決める (あれば mTokenize と正規表現は使わない)
		typedef void(*ColorizeRangeCallback)(Lines& lines, int from, int to);
		ColorizeRangeCallback mColorizeRange = nullptr;")

file(READ "TextEditor.h" header)
string(FIND "${header}" "Chart0," hasChartPalette)
if(hasChartPalette EQUAL -1)
	string(FIND "${header}" "		CurrentLineEdge,\n		Max" at)
	if(at EQUAL -1)
		message(FATAL_ERROR "PatchTextEditor: PaletteIndex not found in TextEditor.h")
	endif()
	string(REPLACE "		CurrentLineEdge,\n		Max" "		CurrentLineEdge,\n		// (TaikoManyGimmicks で足したもの) 譜面の音符の色\n		Chart0,\n		Chart1,\n		Chart2,\n		Chart3,\n		Max" header "${header}")
	file(WRITE "TextEditor.h" "${header}")
endif()

file(READ "TextEditor.h" header)
string(FIND "${header}" "void Recolorize()" hasRecolorize)
if(hasRecolorize EQUAL -1)
	string(REPLACE "	void SetColorizerEnable(bool aValue);"
"	void SetColorizerEnable(bool aValue);
	// (TaikoManyGimmicks で足したもの) 全部の行を色分けし直す
	void Recolorize() { Colorize(); }
	// (TaikoManyGimmicks で足したもの) [aStart, aEnd) を aText に置き換える (元に戻す (Undo) で戻せる。読み取り専用なら何もしない)
	void ReplaceRange(const Coordinates& aStart, const Coordinates& aEnd, const std::string& aText);" header "${header}")
	file(WRITE "TextEditor.h" "${header}")
endif()

file(READ "TextEditor.h" header)
string(FIND "${header}" "GetLineText(" hasLineText)
if(hasLineText EQUAL -1)
	string(REPLACE "	void SetColorizerEnable(bool aValue);"
"	void SetColorizerEnable(bool aValue);
	// (TaikoManyGimmicks で足したもの) aLine 行目の文 (範囲の外なら空。全部の行を写す GetTextLines の代わりに、少しの行だけ見るとき)
	std::string GetLineText(int aLine) const
	{
		std::string text;
		if (aLine < 0 || aLine >= (int)mLines.size())
			return text;
		text.resize(mLines[aLine].size());
		for (size_t i = 0; i < mLines[aLine].size(); ++i)
			text[i] = mLines[aLine][i].mChar;
		return text;
	}" header "${header}")
	file(WRITE "TextEditor.h" "${header}")
endif()

file(READ "TextEditor.h" header)
string(FIND "${header}" "GetLineTextInto(" hasLineTextInto)
if(hasLineTextInto EQUAL -1)
	string(REPLACE "	void SetColorizerEnable(bool aValue);"
"	void SetColorizerEnable(bool aValue);
	// (TaikoManyGimmicks で足したもの) aLine 行目の文を aText に入れる (同じ入れ物を使い回して、全部の行を順に見るとき)
	void GetLineTextInto(int aLine, std::string& aText) const
	{
		aText.clear();
		if (aLine < 0 || aLine >= (int)mLines.size())
			return;
		aText.resize(mLines[aLine].size());
		for (size_t i = 0; i < mLines[aLine].size(); ++i)
			aText[i] = mLines[aLine][i].mChar;
	}" header "${header}")
	file(WRITE "TextEditor.h" "${header}")
endif()

file(READ "TextEditor.h" header)
string(FIND "${header}" "SetTextKeepView(" hasKeepView)
if(hasKeepView EQUAL -1)
	string(REPLACE "	void SetColorizerEnable(bool aValue);"
"	void SetColorizerEnable(bool aValue);
	// (TaikoManyGimmicks で足したもの) 文を置き換えるが、見ている位置 (スクロール) とカーソル・選んでいる範囲は残す (文の外に出るなら端へ)。
	// ファイルが外で書き換えられて読み直すときに、先頭へ戻らないように
	void SetTextKeepView(const std::string& aText)
	{
		const EditorState state = mState;
		SetText(aText);
		mScrollToTop = false;
		auto clamp = [this](Coordinates at) {
			at.mLine = std::max(0, std::min(at.mLine, (int)mLines.size() - 1));
			at.mColumn = std::max(0, std::min(at.mColumn, GetLineMaxColumn(at.mLine)));
			return at;
		};
		mState.mCursorPosition = clamp(state.mCursorPosition);
		mState.mSelectionStart = clamp(state.mSelectionStart);
		mState.mSelectionEnd = clamp(state.mSelectionEnd);
	}" header "${header}")
	file(WRITE "TextEditor.h" "${header}")
endif()

file(READ "TextEditor.h" header)
string(FIND "${header}" "GetSelectionStart(" hasSelectionGetters)
if(hasSelectionGetters EQUAL -1)
	string(REPLACE "	void SetColorizerEnable(bool aValue);"
"	void SetColorizerEnable(bool aValue);
	// (TaikoManyGimmicks で足したもの) 選んでいる範囲の始まりと終わり (選んでいなければ、どちらもカーソル)
	Coordinates GetSelectionStart() const { return mState.mSelectionStart; }
	Coordinates GetSelectionEnd() const { return mState.mSelectionEnd; }" header "${header}")
	file(WRITE "TextEditor.h" "${header}")
endif()

file(READ "TextEditor.cpp" source)
string(FIND "${source}" "void TextEditor::ReplaceRange(" hasReplace)
if(hasReplace EQUAL -1)
	file(APPEND "TextEditor.cpp" "
// (TaikoManyGimmicks で足したもの) Paste と同じく、消した文と入れた文を 1 つの「元に戻す」の記録にする
void TextEditor::ReplaceRange(const Coordinates& aStart, const Coordinates& aEnd, const std::string& aText)
{
	if (IsReadOnly())
		return;
	SetSelection(aStart, aEnd);
	UndoRecord u;
	u.mBefore = mState;
	if (HasSelection())
	{
		u.mRemoved = GetSelectedText();
		u.mRemovedStart = mState.mSelectionStart;
		u.mRemovedEnd = mState.mSelectionEnd;
		DeleteSelection();
	}
	else
	{
		SetCursorPosition(mState.mSelectionStart);
	}
	if (!aText.empty())
	{
		u.mAdded = aText;
		u.mAddedStart = GetActualCursorCoordinates();
		InsertText(aText);
		u.mAddedEnd = GetActualCursorCoordinates();
	}
	u.mAfter = mState;
	if (!u.mRemoved.empty() || !u.mAdded.empty())
		AddUndo(u);
}
")
endif()

# (カーソルを動かした・入力したときは点滅をやめて、出したままにする。印は TMG_STEADY_CURSOR)
file(READ "TextEditor.cpp" source)
string(FIND "${source}" "TMG_STEADY_CURSOR" hasSteady)
if(hasSteady EQUAL -1)
	string(FIND "${source}" "	/* Update palette with the current alpha from style */" atPalette)
	if(atPalette EQUAL -1)
		message(FATAL_ERROR "PatchTextEditor: Render not found in TextEditor.cpp")
	endif()
	string(REPLACE "	/* Update palette with the current alpha from style */" "	// TMG_STEADY_CURSOR: (TaikoManyGimmicks で足したもの) カーソルを動かした・入力したフレームは、点滅を「出している」ところから始め直す (400ms たつと、また点滅する)\n	if (mCursorPositionChanged || mTextChanged)\n		mStartTime = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count() - 401;\n\n	/* Update palette with the current alpha from style */" source "${source}")
	file(WRITE "TextEditor.cpp" "${source}")
endif()

# (まとめて色分けする・コメントの走査をしない。印は TMG_FAST_COLORIZE)
file(READ "TextEditor.cpp" source)
string(FIND "${source}" "TMG_FAST_COLORIZE" hasFast)
if(hasFast EQUAL -1)
	string(FIND "${source}" "	if (mCheckComments)\n	{" atComments)
	string(FIND "${source}" "const int increment = (mLanguageDefinition.mTokenize == nullptr) ? 10 : 10000;" atIncrement)
	if(atComments EQUAL -1 OR atIncrement EQUAL -1)
		message(FATAL_ERROR "PatchTextEditor: ColorizeInternal not found in TextEditor.cpp")
	endif()
	string(REPLACE "	if (mCheckComments)\n	{" "	// TMG_FAST_COLORIZE: (TaikoManyGimmicks で足したもの) 自分で色分けするときは、コメントを探す全文の走査をしない\n	if (mCheckComments && mLanguageDefinition.mColorizeRange != nullptr)\n		mCheckComments = false;\n\n	if (mCheckComments)\n	{" source "${source}")
	string(REPLACE "const int increment = (mLanguageDefinition.mTokenize == nullptr) ? 10 : 10000;" "const int increment = mLanguageDefinition.mColorizeRange != nullptr ? 4000 : (mLanguageDefinition.mTokenize == nullptr) ? 10 : 10000; // TMG_FAST_COLORIZE" source "${source}")
	file(WRITE "TextEditor.cpp" "${source}")
endif()

patch_file("TextEditor.cpp" "	if (mLines.empty() || aFromLine >= aToLine)
		return;
"
"	if (mLines.empty() || aFromLine >= aToLine)
		return;

	// ${marker}
	if (mLanguageDefinition.mColorizeRange != nullptr)
	{
		mLanguageDefinition.mColorizeRange(mLines, aFromLine, std::max(0, std::min((int)mLines.size(), aToLine)));
		return;
	}
")

# (行番号をクリックしたら、その行を選ぶ。ドラッグで選んでいる間は、窓の外に出ても選択を伸ばし、端の外なら送る。印は TMG_MOUSE_SELECT)
file(READ "TextEditor.h" header)
string(FIND "${header}" "mTmgDragSelecting" hasDragFlag)
if(hasDragFlag EQUAL -1)
	string(FIND "${header}" "	float mLastClick;" atLastClick)
	if(atLastClick EQUAL -1)
		message(FATAL_ERROR "PatchTextEditor: mLastClick not found in TextEditor.h")
	endif()
	string(REPLACE "	float mLastClick;" "	float mLastClick;\n	bool mTmgDragSelecting = false; // (TaikoManyGimmicks で足したもの) 文の中で左ボタンを押して、まだ離していない (ドラッグで選んでいる)" header "${header}")
	file(WRITE "TextEditor.h" "${header}")
endif()

file(READ "TextEditor.cpp" source)
string(FIND "${source}" "TMG_MOUSE_SELECT" hasMouseSelect)
if(hasMouseSelect EQUAL -1)
	set(tripleAnchor "			auto tripleClick = click && !doubleClick && (mLastClick != -1.0f && (t - mLastClick) < io.MouseDoubleClickTime);\n")
	set(doubleAnchor "					if (mSelectionMode == SelectionMode::Line)\n						mSelectionMode = SelectionMode::Normal;\n					else\n						mSelectionMode = SelectionMode::Word;")
	set(clickAnchor "				if (ctrl)\n					mSelectionMode = SelectionMode::Word;\n				else\n					mSelectionMode = SelectionMode::Normal;")
	set(dragAnchor "			// Mouse left button dragging (=> update selection)\n			else if (ImGui::IsMouseDragging(0) && ImGui::IsMouseDown(0))\n			{\n				io.WantCaptureMouse = true;\n				mState.mCursorPosition = mInteractiveEnd = ScreenPosToCoordinates(ImGui::GetMousePos());\n				SetSelection(mInteractiveStart, mInteractiveEnd, mSelectionMode);\n			}\n		}\n	}\n}")
	string(FIND "${source}" "${tripleAnchor}" atTriple)
	string(FIND "${source}" "${doubleAnchor}" atDouble)
	string(FIND "${source}" "${clickAnchor}" atClick)
	string(FIND "${source}" "${dragAnchor}" atDrag)
	if(atTriple EQUAL -1 OR atDouble EQUAL -1 OR atClick EQUAL -1 OR atDrag EQUAL -1)
		message(FATAL_ERROR "PatchTextEditor: HandleMouseInputs not found in TextEditor.cpp")
	endif()
	string(REPLACE "${tripleAnchor}" "${tripleAnchor}\n			// TMG_MOUSE_SELECT: (TaikoManyGimmicks で足したもの) 行番号の欄 (文の左) を押したか。押したら、離すまでドラッグで選ぶ\n			const bool gutter = ImGui::GetMousePos().x - ImGui::GetCursorScreenPos().x < mTextStart - mLeftMargin;\n			if (click)\n				mTmgDragSelecting = true;\n" source "${source}")
	string(REPLACE "${doubleAnchor}" "					if (gutter)\n						mSelectionMode = SelectionMode::Line;\n					else if (mSelectionMode == SelectionMode::Line)\n						mSelectionMode = SelectionMode::Normal;\n					else\n						mSelectionMode = SelectionMode::Word;" source "${source}")
	string(REPLACE "${clickAnchor}" "				if (ctrl)\n					mSelectionMode = SelectionMode::Word;\n				else if (gutter) // TMG_MOUSE_SELECT: 行番号を押したら、その行を選ぶ (ドラッグで何行も)\n					mSelectionMode = SelectionMode::Line;\n				else\n					mSelectionMode = SelectionMode::Normal;" source "${source}")
	string(REPLACE "${dragAnchor}" "		}\n	}\n\n	// TMG_MOUSE_SELECT: ドラッグで選んでいる間は、窓の外に出ても選択を伸ばす。窓の端の外なら、その向きへ送る (遠いほど速く)\n	if (!ImGui::IsMouseDown(0))\n		mTmgDragSelecting = false;\n	else if (mTmgDragSelecting && ImGui::IsMouseDragging(0))\n	{\n		io.WantCaptureMouse = true;\n		const ImVec2 mouse = ImGui::GetMousePos();\n		mState.mCursorPosition = mInteractiveEnd = ScreenPosToCoordinates(mouse);\n		SetSelection(mInteractiveStart, mInteractiveEnd, mSelectionMode);\n\n		const ImVec2 windowPos = ImGui::GetWindowPos();\n		const ImVec2 windowSize = ImGui::GetWindowSize();\n		const float bar = ImGui::GetStyle().ScrollbarSize;\n		const float top = windowPos.y;\n		const float bottom = windowPos.y + windowSize.y - bar;\n		const float left = windowPos.x;\n		const float right = windowPos.x + windowSize.x - (ImGui::GetScrollMaxY() > 0.0f ? bar : 0.0f);\n		auto speed = [&io](float distance) { return (distance + 8.0f) * 12.0f * io.DeltaTime; };\n		if (mouse.y < top)\n			ImGui::SetScrollY(std::max(0.0f, ImGui::GetScrollY() - speed(top - mouse.y)));\n		else if (mouse.y > bottom)\n			ImGui::SetScrollY(std::min(ImGui::GetScrollMaxY(), ImGui::GetScrollY() + speed(mouse.y - bottom)));\n		if (mouse.x < left)\n			ImGui::SetScrollX(std::max(0.0f, ImGui::GetScrollX() - speed(left - mouse.x)));\n		else if (mouse.x > right)\n			ImGui::SetScrollX(std::min(ImGui::GetScrollMaxX(), ImGui::GetScrollX() + speed(mouse.x - right)));\n	}\n}" source "${source}")
	file(WRITE "TextEditor.cpp" "${source}")
endif()

# (行ごとに選ぶとき (行番号を押す・3 回押す) は、行の終わりの改行も含める。Delete でその行が消えるように。印は TMG_LINE_NEWLINE)
file(READ "TextEditor.cpp" source)
string(FIND "${source}" "TMG_LINE_NEWLINE" hasLineNewline)
if(hasLineNewline EQUAL -1)
	set(lineAnchor "		mState.mSelectionEnd = Coordinates(lineNo, GetLineMaxColumn(lineNo));\n		break;")
	string(FIND "${source}" "${lineAnchor}" atLine)
	if(atLine EQUAL -1)
		message(FATAL_ERROR "PatchTextEditor: SelectionMode::Line not found in TextEditor.cpp")
	endif()
	string(REPLACE "${lineAnchor}" "		mState.mSelectionEnd = Coordinates(lineNo, GetLineMaxColumn(lineNo));\n		// TMG_LINE_NEWLINE: (TaikoManyGimmicks で足したもの) 次の行があれば、その行の始まりまで (改行も含める)\n		if (lineNo + 1 < (int)mLines.size())\n			mState.mSelectionEnd = Coordinates(lineNo + 1, 0);\n		break;" source "${source}")
	file(WRITE "TextEditor.cpp" "${source}")
endif()

# (マウスが乗っている文字の位置・カーソルの画面の位置を外から使えるようにする。命令の説明・入力の候補を出すため。印は TMG_HOVER_INFO)
file(READ "TextEditor.h" header)
string(FIND "${header}" "mTmgHoveredAt" hasHoverInfo)
if(hasHoverInfo EQUAL -1)
	string(REPLACE "	void SetColorizerEnable(bool aValue);"
"	void SetColorizerEnable(bool aValue);
	// (TaikoManyGimmicks で足したもの) マウスが乗っている文字の位置 (前の Render で決めたもの。文字の上でなければ false)
	bool GetHoveredCoordinates(Coordinates& aOut) const
	{
		if (!mTmgHovered)
			return false;
		aOut = mTmgHoveredAt;
		return true;
	}
	// (TaikoManyGimmicks で足したもの) カーソルの画面の位置 (前の Render で決めたもの。行の上の端) と、1 行の高さ
	ImVec2 GetCursorScreenPosition() const { return mTmgCursorScreenPos; }
	float GetLineHeight() const { return mCharAdvance.y; }" header "${header}")
	string(REPLACE "	float mLastClick;" "	float mLastClick;\n	bool mTmgHovered = false; // (TaikoManyGimmicks で足したもの) GetHoveredCoordinates\n	Coordinates mTmgHoveredAt;\n	ImVec2 mTmgCursorScreenPos; // (TaikoManyGimmicks で足したもの) GetCursorScreenPosition" header "${header}")
	file(WRITE "TextEditor.h" "${header}")
endif()

file(READ "TextEditor.cpp" source)
string(FIND "${source}" "TMG_HOVER_INFO" hasHoverSource)
if(hasHoverSource EQUAL -1)
	set(textStartAnchor "	mTextStart = ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, -1.0f, buf, nullptr, nullptr).x + mLeftMargin;\n")
	string(FIND "${source}" "${textStartAnchor}" atTextStart)
	if(atTextStart EQUAL -1)
		message(FATAL_ERROR "PatchTextEditor: mTextStart not found in TextEditor.cpp")
	endif()
	string(REPLACE "${textStartAnchor}" "${textStartAnchor}\n	// TMG_HOVER_INFO: (TaikoManyGimmicks で足したもの) カーソルの画面の位置と、マウスが乗っている文字の位置 (外から使う)\n	{\n		const Coordinates cursor = GetActualCursorCoordinates();\n		mTmgCursorScreenPos = ImVec2(cursorScreenPos.x + mTextStart + TextDistanceToLineStart(cursor), cursorScreenPos.y + cursor.mLine * mCharAdvance.y);\n		mTmgHovered = false;\n		if (ImGui::IsWindowHovered())\n		{\n			const ImVec2 mouse = ImGui::GetMousePos();\n			const float localX = mouse.x - cursorScreenPos.x;\n			const int line = (int)floor((mouse.y - cursorScreenPos.y) / mCharAdvance.y);\n			if (line >= 0 && line < (int)mLines.size() && localX >= mTextStart && localX < mTextStart + TextDistanceToLineStart(Coordinates(line, GetLineMaxColumn(line))))\n			{\n				mTmgHovered = true;\n				mTmgHoveredAt = ScreenPosToCoordinates(mouse);\n			}\n		}\n	}\n" source "${source}")
	file(WRITE "TextEditor.cpp" "${source}")
endif()

# (var の文の anchor を replacement に置き換える。見つからなければ止める。var: 文を入れた変数の名前)
function(tmg_replace var anchor replacement)
	string(FIND "${${var}}" "${anchor}" at)
	if(at EQUAL -1)
		message(FATAL_ERROR "PatchTextEditor: '${anchor}' not found")
	endif()
	string(REPLACE "${anchor}" "${replacement}" result "${${var}}")
	set(${var} "${result}" PARENT_SCOPE)
endfunction()

# (畳める範囲を渡して、行を畳む・開く。印は TMG_FOLDING)
#   畳んだ範囲の 2 行目から後ろは描かず、見える行 (row) と行 (line) の対応で、描く位置・マウスの位置・上下の移動・スクロールを決める。
#   行を足す・消す (InsertLine・RemoveLine) と、畳んでいる範囲の行もずらす。カーソルが畳んだ中に入ったら開く
file(READ "TextEditor.h" header)
string(FIND "${header}" "TMG_FOLDING" hasFoldHeader)
if(hasFoldHeader EQUAL -1)
	string(FIND "${header}" "		SetText(aText);\n		mScrollToTop = false;" atKeepView)
	if(atKeepView EQUAL -1)
		message(FATAL_ERROR "PatchTextEditor: SetTextKeepView not found in TextEditor.h")
	endif()
	string(REPLACE "		SetText(aText);\n		mScrollToTop = false;" "		const auto folded = mTmgFolded; // TMG_FOLDING: (畳んでいる範囲も残す。範囲を渡し直したときに、無くなったものは開く)\n		const auto regions = mTmgFoldRegions;\n		SetText(aText);\n		mTmgFolded = folded;\n		mTmgFoldRegions = regions;\n		mTmgFoldDirty = true;\n		mScrollToTop = false;" header "${header}")
	string(REPLACE "	void SetColorizerEnable(bool aValue);"
"	void SetColorizerEnable(bool aValue);
	// TMG_FOLDING: (TaikoManyGimmicks で足したもの) 畳める範囲 (行 [first, last]。first の行は見せて、その次から last までを畳む)。
	// 文を書き換えるたびに渡し直す (畳んでいる範囲は、始まりの行から始まる範囲が無くなったら開く)
	void SetFoldRegions(const std::vector<std::pair<int, int>>& aRegions)
	{
		mTmgFoldRegions = aRegions;
		std::sort(mTmgFoldRegions.begin(), mTmgFoldRegions.end());
		for (auto it = mTmgFolded.begin(); it != mTmgFolded.end();)
			it = TmgRegionEnd(*it) > *it ? std::next(it) : mTmgFolded.erase(it);
		mTmgFoldDirty = true;
	}
	// aLine から始まる範囲を畳む・開く (範囲が無ければ何もしない)。畳んだ中にカーソルがあれば、範囲の始まりの行へ
	void ToggleFold(int aLine)
	{
		const int last = TmgRegionEnd(aLine);
		if (last <= aLine)
			return;
		if (mTmgFolded.erase(aLine) == 0)
		{
			mTmgFolded.insert(aLine);
			const auto cursor = GetActualCursorCoordinates();
			if (cursor.mLine > aLine && cursor.mLine <= last)
			{
				mState.mCursorPosition = mInteractiveStart = mInteractiveEnd = Coordinates(aLine, 0);
				SetSelection(mInteractiveStart, mInteractiveEnd);
			}
		}
		mTmgFoldDirty = true;
	}
	// すべて畳む・開く
	void FoldAll()
	{
		for (const auto& region : mTmgFoldRegions)
			if (region.second > region.first && mTmgFolded.count(region.first) == 0)
				ToggleFold(region.first);
	}
	void UnfoldAll()
	{
		mTmgFolded.clear();
		mTmgFoldDirty = true;
	}
	bool IsFolded(int aLine) const { return mTmgFolded.count(aLine) != 0; }
	bool IsFoldStart(int aLine) const { return TmgRegionEnd(aLine) > aLine; }
	bool HasFolds() const { return !mTmgFolded.empty(); }" header "${header}")
	string(REPLACE "	float mLastClick;"
"	float mLastClick;
	// TMG_FOLDING: 畳める範囲 (始まりの行の順)・畳んでいる範囲の始まりの行・見える行と行の対応 (畳んでいなければ空)
	std::vector<std::pair<int, int>> mTmgFoldRegions;
	std::unordered_set<int> mTmgFolded;
	mutable std::vector<int> mTmgRowLine; // 見える行 → 行
	mutable std::vector<int> mTmgLineRow; // 行 → 見える行 (畳んだ中の行は、範囲の始まりの行の見える行)
	mutable bool mTmgFoldDirty = true;
	// aLine から始まる範囲の終わりの行 (無ければ -1)
	int TmgRegionEnd(int aLine) const
	{
		int last = -1;
		auto it = std::lower_bound(mTmgFoldRegions.begin(), mTmgFoldRegions.end(), std::make_pair(aLine, -1));
		for (; it != mTmgFoldRegions.end() && it->first == aLine; ++it)
			last = std::max(last, it->second);
		return last;
	}
	void TmgUpdateRows() const
	{
		if (!mTmgFoldDirty && (mTmgFolded.empty() || mTmgLineRow.size() == mLines.size()))
			return;
		mTmgFoldDirty = false;
		mTmgRowLine.clear();
		mTmgLineRow.clear();
		if (mTmgFolded.empty())
			return;
		const int count = (int)mLines.size();
		mTmgLineRow.resize(count);
		int hideUntil = -1;
		for (int line = 0; line < count; ++line)
		{
			if (line <= hideUntil)
			{
				mTmgLineRow[line] = (int)mTmgRowLine.size() - 1;
				continue;
			}
			mTmgLineRow[line] = (int)mTmgRowLine.size();
			mTmgRowLine.push_back(line);
			if (mTmgFolded.count(line) != 0)
				hideUntil = std::max(hideUntil, TmgRegionEnd(line));
		}
	}
	int TmgRowOfLine(int aLine) const
	{
		TmgUpdateRows();
		if (mTmgLineRow.empty() || aLine < 0)
			return aLine;
		if (aLine >= (int)mTmgLineRow.size())
			return (int)mTmgRowLine.size() + (aLine - (int)mTmgLineRow.size());
		return mTmgLineRow[aLine];
	}
	// (範囲の外の見える行は、そのまま外の行にする: 呼ぶ側が端に合わせる)
	int TmgLineOfRow(int aRow) const
	{
		TmgUpdateRows();
		if (mTmgRowLine.empty() || aRow < 0)
			return aRow;
		if (aRow >= (int)mTmgRowLine.size())
			return (int)mLines.size() + (aRow - (int)mTmgRowLine.size());
		return mTmgRowLine[aRow];
	}
	int TmgRowCount() const
	{
		TmgUpdateRows();
		return mTmgRowLine.empty() ? (int)mLines.size() : (int)mTmgRowLine.size();
	}
	// 行 aLine が畳んだ中なら開く
	void TmgRevealLine(int aLine)
	{
		for (auto it = mTmgFolded.begin(); it != mTmgFolded.end();)
		{
			if (aLine > *it && aLine <= TmgRegionEnd(*it))
			{
				it = mTmgFolded.erase(it);
				mTmgFoldDirty = true;
			}
			else
				++it;
		}
	}
	// aIndex から後ろの行が aDelta 行ずれた (負なら aIndex から -aDelta 行が消えた)
	void TmgShiftLines(int aIndex, int aDelta)
	{
		if (mTmgFolded.empty() && mTmgFoldRegions.empty())
			return;
		std::unordered_set<int> folded;
		for (int start : mTmgFolded)
		{
			if (aDelta < 0 && start >= aIndex && start < aIndex - aDelta)
				continue;
			folded.insert(start >= aIndex ? start + aDelta : start);
		}
		mTmgFolded = std::move(folded);
		for (auto& region : mTmgFoldRegions)
		{
			if (region.first >= aIndex)
				region.first = std::max(aIndex, region.first + aDelta);
			if (region.second >= aIndex)
				region.second = std::max(aIndex, region.second + aDelta);
		}
		mTmgFoldDirty = true;
	}" header "${header}")
	string(FIND "${header}" "#include <map>" atMapInclude)
	if(atMapInclude EQUAL -1)
		message(FATAL_ERROR "PatchTextEditor: includes not found in TextEditor.h")
	endif()
	string(REPLACE "#include <map>" "#include <map>\n#include <algorithm> // TMG_FOLDING" header "${header}")
	file(WRITE "TextEditor.h" "${header}")
endif()

file(READ "TextEditor.cpp" source)
string(FIND "${source}" "TMG_FOLDING" hasFoldSource)
if(hasFoldSource EQUAL -1)
	tmg_replace(source "	auto lineNo = (int)floor(scrollY / mCharAdvance.y);\n	auto globalLineMax = (int)mLines.size();\n	auto lineMax = std::max(0, std::min((int)mLines.size() - 1, lineNo + (int)floor((scrollY + contentSize.y) / mCharAdvance.y)));"
"	// TMG_FOLDING: (TaikoManyGimmicks で足したもの) 見える行 (畳んだ範囲を除く) で数える。カーソルが畳んだ中に入ったら開く
	TmgRevealLine(mState.mCursorPosition.mLine);
	auto rowNo = (int)floor(scrollY / mCharAdvance.y);
	auto globalLineMax = (int)mLines.size();
	auto rowMax = std::max(0, std::min(TmgRowCount() - 1, rowNo + (int)floor((scrollY + contentSize.y) / mCharAdvance.y)));")
	tmg_replace(source "		while (lineNo <= lineMax)\n		{\n			ImVec2 lineStartScreenPos = ImVec2(cursorScreenPos.x, cursorScreenPos.y + lineNo * mCharAdvance.y);"
"		while (rowNo <= rowMax)
		{
			const int lineNo = TmgLineOfRow(rowNo); // TMG_FOLDING
			ImVec2 lineStartScreenPos = ImVec2(cursorScreenPos.x, cursorScreenPos.y + rowNo * mCharAdvance.y);")
	tmg_replace(source "			++lineNo;\n		}\n\n		// Draw a tooltip on known identifiers/preprocessor symbols"
"			// TMG_FOLDING: 畳める行の印 (行番号と文の間。開いていれば下向き、畳んでいれば右向き)。畳んでいれば、行の後ろに畳んだ行の数
			const int foldEnd = TmgRegionEnd(lineNo);
			if (foldEnd > lineNo)
			{
				const bool folded = mTmgFolded.count(lineNo) != 0;
				const float half = std::max(2.0f, std::min(mLeftMargin * 0.3f, mCharAdvance.y * 0.22f));
				const ImVec2 center(lineStartScreenPos.x + mTextStart - mLeftMargin * 0.5f, lineStartScreenPos.y + mCharAdvance.y * 0.5f);
				const ImU32 color = mPalette[(int)PaletteIndex::LineNumber];
				if (folded)
					drawList->AddTriangleFilled(ImVec2(center.x - half * 0.6f, center.y - half), ImVec2(center.x - half * 0.6f, center.y + half), ImVec2(center.x + half * 0.8f, center.y), color);
				else
					drawList->AddTriangle(ImVec2(center.x - half, center.y - half * 0.6f), ImVec2(center.x + half, center.y - half * 0.6f), ImVec2(center.x, center.y + half * 0.8f), color);
				if (folded)
				{
					char label[32];
					snprintf(label, sizeof(label), \" ... +%d \", foldEnd - lineNo);
					const ImVec2 at(textScreenPos.x + TextDistanceToLineStart(lineEndCoord) + spaceSize, lineStartScreenPos.y);
					const ImVec2 size = ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, -1.0f, label, nullptr, nullptr);
					drawList->AddRectFilled(at, ImVec2(at.x + size.x, at.y + mCharAdvance.y), mPalette[(int)PaletteIndex::CurrentLineEdge], 3.0f);
					drawList->AddText(at, color, label);
				}
			}

			++rowNo;
		}

		// Draw a tooltip on known identifiers/preprocessor symbols")
	tmg_replace(source "	ImGui::Dummy(ImVec2((longest + 2), mLines.size() * mCharAdvance.y));" "	ImGui::Dummy(ImVec2((longest + 2), TmgRowCount() * mCharAdvance.y)); // TMG_FOLDING")
	tmg_replace(source "	int lineNo = std::max(0, (int)floor(local.y / mCharAdvance.y));" "	int lineNo = TmgLineOfRow(std::max(0, (int)floor(local.y / mCharAdvance.y))); // TMG_FOLDING")
	tmg_replace(source "void TextEditor::EnsureCursorVisible()\n{\n" "void TextEditor::EnsureCursorVisible()\n{\n	TmgRevealLine(GetActualCursorCoordinates().mLine); // TMG_FOLDING: (畳んだ中なら開く)\n")
	tmg_replace(source "	if (pos.mLine < top)\n		ImGui::SetScrollY(std::max(0.0f, (pos.mLine - 1) * mCharAdvance.y));\n	if (pos.mLine > bottom - 4)\n		ImGui::SetScrollY(std::max(0.0f, (pos.mLine + 4) * mCharAdvance.y - height));"
"	const int row = TmgRowOfLine(pos.mLine); // TMG_FOLDING: (見える行で)
	if (row < top)
		ImGui::SetScrollY(std::max(0.0f, (row - 1) * mCharAdvance.y));
	if (row > bottom - 4)
		ImGui::SetScrollY(std::max(0.0f, (row + 4) * mCharAdvance.y - height));")
	tmg_replace(source "	mState.mCursorPosition.mLine = std::max(0, mState.mCursorPosition.mLine - aAmount);" "	mState.mCursorPosition.mLine = std::max(0, TmgLineOfRow(std::max(0, TmgRowOfLine(mState.mCursorPosition.mLine) - aAmount))); // TMG_FOLDING")
	tmg_replace(source "	mState.mCursorPosition.mLine = std::max(0, std::min((int)mLines.size() - 1, mState.mCursorPosition.mLine + aAmount));" "	mState.mCursorPosition.mLine = std::max(0, std::min((int)mLines.size() - 1, TmgLineOfRow(TmgRowOfLine(mState.mCursorPosition.mLine) + aAmount))); // TMG_FOLDING")
	tmg_replace(source "	auto& result = *mLines.insert(mLines.begin() + aIndex, Line());\n" "	TmgShiftLines(aIndex, 1); // TMG_FOLDING\n	auto& result = *mLines.insert(mLines.begin() + aIndex, Line());\n")
	tmg_replace(source "	mLines.erase(mLines.begin() + aStart, mLines.begin() + aEnd);\n" "	TmgShiftLines(aStart, aStart - aEnd); // TMG_FOLDING\n	mLines.erase(mLines.begin() + aStart, mLines.begin() + aEnd);\n")
	tmg_replace(source "	mLines.erase(mLines.begin() + aIndex);\n" "	TmgShiftLines(aIndex, -1); // TMG_FOLDING\n	mLines.erase(mLines.begin() + aIndex);\n")
	tmg_replace(source "void TextEditor::SetText(const std::string & aText)\n{\n" "void TextEditor::SetText(const std::string & aText)\n{\n	mTmgFolded.clear(); // TMG_FOLDING\n	mTmgFoldRegions.clear();\n	mTmgFoldDirty = true;\n")
	tmg_replace(source "void TextEditor::SetTextLines(const std::vector<std::string> & aLines)\n{\n" "void TextEditor::SetTextLines(const std::vector<std::string> & aLines)\n{\n	mTmgFolded.clear(); // TMG_FOLDING\n	mTmgFoldRegions.clear();\n	mTmgFoldDirty = true;\n")
	tmg_replace(source "		mTmgCursorScreenPos = ImVec2(cursorScreenPos.x + mTextStart + TextDistanceToLineStart(cursor), cursorScreenPos.y + cursor.mLine * mCharAdvance.y);" "		mTmgCursorScreenPos = ImVec2(cursorScreenPos.x + mTextStart + TextDistanceToLineStart(cursor), cursorScreenPos.y + TmgRowOfLine(cursor.mLine) * mCharAdvance.y); // TMG_FOLDING")
	tmg_replace(source "			const int line = (int)floor((mouse.y - cursorScreenPos.y) / mCharAdvance.y);" "			const int line = TmgLineOfRow((int)floor((mouse.y - cursorScreenPos.y) / mCharAdvance.y)); // TMG_FOLDING")
	tmg_replace(source "			if (click)\n				mTmgDragSelecting = true;\n"
"			// TMG_FOLDING: 畳む印 (行番号と文の間) を押したら、その範囲を畳む・開く
			if (click)
			{
				const float foldX = ImGui::GetMousePos().x - ImGui::GetCursorScreenPos().x;
				const int foldLine = ScreenPosToCoordinates(ImGui::GetMousePos()).mLine;
				if (foldX >= mTextStart - mLeftMargin && foldX < mTextStart && IsFoldStart(foldLine))
				{
					ToggleFold(foldLine);
					mLastClick = -1.0f;
					return;
				}
			}
			if (click)
				mTmgDragSelecting = true;
")
	tmg_replace(source "	, mLeftMargin(10)" "	, mLeftMargin(16) // TMG_FOLDING: (畳む印の分を広く。元は 10)")
	file(WRITE "TextEditor.cpp" "${source}")
endif()

# (Shift を押したままの Backspace でも、Backspace と同じく消す。元は Shift を押していると何もしない。印は TMG_SHIFT_BACKSPACE)
#   大文字を打って Shift を離す前に Backspace を押すと消えなかったため (ほかのエディターでは Shift+Backspace も Backspace と同じ)
file(READ "TextEditor.cpp" source)
string(FIND "${source}" "TMG_SHIFT_BACKSPACE" hasShiftBackspace)
if(hasShiftBackspace EQUAL -1)
	tmg_replace(source "		else if (!IsReadOnly() && !ctrl && !shift && !alt && ImGui::IsKeyPressed(ImGuiKey_Backspace))\n			Backspace();"
"		else if (!IsReadOnly() && !ctrl && !alt && ImGui::IsKeyPressed(ImGuiKey_Backspace)) // TMG_SHIFT_BACKSPACE: (Shift を押していても消す)\n			Backspace();")
	file(WRITE "TextEditor.cpp" "${source}")
endif()

# (コードからカーソルを動かした後は、送るだけで、フォーカスは移さない。印は TMG_SCROLL_KEEP_FOCUS)
#   元は、Render の外で EnsureCursorVisible を呼ぶと (SetCursorPosition・ReplaceRange など)、次の Render で窓にフォーカスを移す。
#   ノーツエディターで音符を置く (譜面の文を書き換える) たびに、フォーカスがテキストに移っていたため。
#   テキストに入力を移したいところ (定義へ移る・編集のメニューなど) は、呼ぶ側が移す (ChartEditor::FocusText)
file(READ "TextEditor.cpp" source)
string(FIND "${source}" "TMG_SCROLL_KEEP_FOCUS" hasKeepFocus)
if(hasKeepFocus EQUAL -1)
	tmg_replace(source "		EnsureCursorVisible();\n		ImGui::SetWindowFocus();\n		mScrollToCursor = false;"
"		EnsureCursorVisible(); // TMG_SCROLL_KEEP_FOCUS: (TaikoManyGimmicks で直したもの) 送るだけで、フォーカスは移さない (元は、ここで ImGui::SetWindowFocus())\n		mScrollToCursor = false;")
	file(WRITE "TextEditor.cpp" "${source}")
endif()

# (矩形選択。印は TMG_BOX。中身は cmake/TextEditorBox.inl: TextEditor.cpp の終わりに #include を足す (場所は CMakeLists.txt が渡す))
#   ふつうの選択・カーソルの移動 (SetSelection・SetCursorPosition)・元に戻す・文の入れ替えで、矩形はやめる
file(READ "TextEditor.h" header)
string(FIND "${header}" "TMG_BOX" hasBoxHeader)
if(hasBoxHeader EQUAL -1)
	tmg_replace(header "	Coordinates GetSelectionStart() const { return mState.mSelectionStart; }\n	Coordinates GetSelectionEnd() const { return mState.mSelectionEnd; }"
"	Coordinates GetSelectionStart() const { return mTmgBoxRows.empty() ? mState.mSelectionStart : Coordinates(mTmgBoxRows.front().mLine, std::max(0, mTmgBoxRows.front().mStart)); }
	Coordinates GetSelectionEnd() const { return mTmgBoxRows.empty() ? mState.mSelectionEnd : Coordinates(mTmgBoxRows.back().mLine, std::max(0, mTmgBoxRows.back().mEnd)); }
	// TMG_BOX: (TaikoManyGimmicks で足したもの) 矩形選択。選んでいるか・やめる・選び直した回数
	bool HasBoxSelection() const { return mTmgBox; }
	void ClearBoxSelection()
	{
		mTmgBox = false;
		mTmgBoxRows.clear();
		++mTmgBoxVersion;
	}
	int GetBoxVersion() const { return mTmgBoxVersion; }
	// 矩形で写した文を覚えておく入れ物 (ほかのタブと共有する。貼り付けるとき、クリップボードの文がこれと同じなら矩形で入れる)
	void SetBoxClipboard(std::string* aShared) { mTmgBoxClip = aShared; }")
	tmg_replace(header "	bool mTmgDragSelecting = false;"
"	// TMG_BOX: 矩形の中の行と、その行で選んでいる列 (短くて届かない行は mStart = -1)・始まりと今の位置 (横は、1 文字の幅を 1 とする)
	struct TmgBoxRow
	{
		int mLine;
		int mStart;
		int mEnd;
	};
	bool mTmgBox = false;
	std::vector<TmgBoxRow> mTmgBoxRows;
	int mTmgBoxLineA = 0, mTmgBoxLineB = 0;
	float mTmgBoxXA = 0.0f, mTmgBoxXB = 0.0f;
	bool mTmgBoxSync = false; // 書き換えたので、横の位置をカーソルから求め直す
	int mTmgBoxVersion = 0;
	std::string* mTmgBoxClip = nullptr;
	std::string TmgBoxClip() const { return mTmgBoxClip != nullptr ? *mTmgBoxClip : std::string(); }
	int TmgColumnAt(int aLine, float aX) const;
	int TmgNextColumn(int aLine, int aColumn, int aDirection) const;
	float TmgLineWidth(int aLine) const;
	void TmgBoxUpdate();
	void TmgBoxPrepare();
	void TmgBoxMouse(bool aBegin);
	bool TmgBoxKeys();
	bool TmgBoxWide() const;
	std::string TmgBoxText() const;
	void TmgEditLines(int aFirst, int aLast, const std::function<int()>& aEdit);
	void TmgBoxReplace(const std::vector<std::string>& aTexts);
	void TmgBoxErase(int aDirection);
	bool TmgBoxCharacter(ImWchar aChar, bool aShift);
	bool TmgBoxPaste(const char* aText);
	void TmgBoxDraw(int aLine, const ImVec2& aLineStart) const;
	bool mTmgDragSelecting = false;")
	tmg_replace(header "#include <algorithm> // TMG_FOLDING" "#include <algorithm> // TMG_FOLDING\n#include <functional> // TMG_BOX")
	file(WRITE "TextEditor.h" "${header}")
endif()

file(READ "TextEditor.cpp" source)
string(FIND "${source}" "TMG_BOX" hasBoxSource)
if(hasBoxSource EQUAL -1)
	tmg_replace(source "		if (!IsReadOnly() && ctrl && !shift && !alt && ImGui::IsKeyPressed(ImGuiKey_Z))\n			Undo();"
"		// TMG_BOX: (TaikoManyGimmicks で足したもの) Shift + Alt + 矢印で矩形に選ぶ。Esc で矩形をやめる
		if (alt && shift && !ctrl && TmgBoxKeys())
			;
		else if (mTmgBox && ImGui::IsKeyPressed(ImGuiKey_Escape))
			ClearBoxSelection();
		else if (!IsReadOnly() && ctrl && !shift && !alt && ImGui::IsKeyPressed(ImGuiKey_Z))
			Undo();")
	tmg_replace(source "	if (ImGui::IsWindowHovered())\n	{\n		if (!shift && !alt)\n		{"
"	// TMG_BOX: Alt を押しながら押すと、そこから矩形に選ぶ (Shift も押していれば、今の位置からそこまで)
	if (ImGui::IsWindowHovered() && alt && !ctrl && ImGui::IsMouseClicked(0))
	{
		TmgBoxMouse(!shift);
		mTmgDragSelecting = true;
		mLastClick = -1.0f;
	}

	if (ImGui::IsWindowHovered())
	{
		if (!shift && !alt)
		{")
	tmg_replace(source "		mState.mCursorPosition = mInteractiveEnd = ScreenPosToCoordinates(mouse);\n		SetSelection(mInteractiveStart, mInteractiveEnd, mSelectionMode);"
"		if (mTmgBox) // TMG_BOX
			TmgBoxMouse(false);
		else
		{
			mState.mCursorPosition = mInteractiveEnd = ScreenPosToCoordinates(mouse);
			SetSelection(mInteractiveStart, mInteractiveEnd, mSelectionMode);
		}")
	tmg_replace(source "			// Draw breakpoints\n" "			if (mTmgBox) // TMG_BOX\n				TmgBoxDraw(lineNo, lineStartScreenPos);\n\n			// Draw breakpoints\n")
	tmg_replace(source "void TextEditor::EnterCharacter(ImWchar aChar, bool aShift)\n{\n	assert(!mReadOnly);\n"
"void TextEditor::EnterCharacter(ImWchar aChar, bool aShift)
{
	assert(!mReadOnly);

	if (mTmgBox && TmgBoxCharacter(aChar, aShift)) // TMG_BOX
		return;
")
	tmg_replace(source "void TextEditor::SetCursorPosition(const Coordinates & aPosition)\n{\n" "void TextEditor::SetCursorPosition(const Coordinates & aPosition)\n{\n	ClearBoxSelection(); // TMG_BOX\n")
	tmg_replace(source "void TextEditor::SetSelection(const Coordinates & aStart, const Coordinates & aEnd, SelectionMode aMode)\n{\n" "void TextEditor::SetSelection(const Coordinates & aStart, const Coordinates & aEnd, SelectionMode aMode)\n{\n	ClearBoxSelection(); // TMG_BOX\n")
	tmg_replace(source "void TextEditor::Delete()\n{\n	assert(!mReadOnly);\n" "void TextEditor::Delete()\n{\n	assert(!mReadOnly);\n\n	if (mTmgBox) // TMG_BOX\n	{\n		TmgBoxErase(1);\n		return;\n	}\n")
	tmg_replace(source "void TextEditor::Backspace()\n{\n	assert(!mReadOnly);\n" "void TextEditor::Backspace()\n{\n	assert(!mReadOnly);\n\n	if (mTmgBox) // TMG_BOX\n	{\n		TmgBoxErase(-1);\n		return;\n	}\n")
	tmg_replace(source "	return mState.mSelectionEnd > mState.mSelectionStart;" "	return mTmgBox ? TmgBoxWide() : mState.mSelectionEnd > mState.mSelectionStart; // TMG_BOX")
	tmg_replace(source "	return GetText(mState.mSelectionStart, mState.mSelectionEnd);" "	return mTmgBox ? TmgBoxText() : GetText(mState.mSelectionStart, mState.mSelectionEnd); // TMG_BOX")
	tmg_replace(source "void TextEditor::Copy()\n{\n" "void TextEditor::Copy()\n{\n	if (mTmgBoxClip != nullptr && (HasSelection() || !mLines.empty())) // TMG_BOX: (矩形で写した文を覚えておく)\n		*mTmgBoxClip = mTmgBox ? TmgBoxText() : std::string();\n")
	tmg_replace(source "void TextEditor::Cut()\n{\n	if (IsReadOnly())\n	{\n		Copy();\n	}\n	else\n	{\n" "void TextEditor::Cut()\n{\n	if (IsReadOnly())\n	{\n		Copy();\n	}\n	else if (mTmgBox) // TMG_BOX\n	{\n		if (!HasSelection())\n			return;\n		Copy();\n		TmgBoxReplace({ std::string() });\n	}\n	else\n	{\n")
	tmg_replace(source "	if (clipText != nullptr && strlen(clipText) > 0)\n	{\n		UndoRecord u;" "	if (clipText != nullptr && strlen(clipText) > 0)\n	{\n		if (TmgBoxPaste(clipText)) // TMG_BOX\n			return;\n		UndoRecord u;")
	tmg_replace(source "void TextEditor::Undo(int aSteps)\n{\n" "void TextEditor::Undo(int aSteps)\n{\n	ClearBoxSelection(); // TMG_BOX\n")
	tmg_replace(source "void TextEditor::Redo(int aSteps)\n{\n" "void TextEditor::Redo(int aSteps)\n{\n	ClearBoxSelection(); // TMG_BOX\n")
	tmg_replace(source "	mTmgFolded.clear(); // TMG_FOLDING\n" "	ClearBoxSelection(); // TMG_BOX\n	mTmgFolded.clear(); // TMG_FOLDING\n")
	string(APPEND source "\n#include \"TextEditorBox.inl\" // TMG_BOX: (TaikoManyGimmicks で足したもの) 矩形選択の中身\n")
	file(WRITE "TextEditor.cpp" "${source}")
endif()

# (矩形選択の行ごとのカーソル。印は TMG_BOX_CARETS。上の TMG_BOX で TextEditor.h に書いた宣言を cmake/TextEditorBoxMembers.inl の #include に替え、
#   キーの受け取りを TmgBoxKeys にまとめる: これからの変更は .inl だけで済む)
file(READ "TextEditor.h" header)
string(FIND "${header}" "TMG_BOX_CARETS" hasBoxCarets)
if(hasBoxCarets EQUAL -1)
	string(FIND "${header}" "	// TMG_BOX: 矩形の中の行と" atMembers)
	string(FIND "${header}" "	bool mTmgDragSelecting = false;" atMembersEnd)
	if(atMembers EQUAL -1 OR atMembersEnd EQUAL -1 OR atMembersEnd LESS atMembers)
		message(FATAL_ERROR "PatchTextEditor: TMG_BOX members not found in TextEditor.h")
	endif()
	string(SUBSTRING "${header}" 0 ${atMembers} headerBefore)
	string(SUBSTRING "${header}" ${atMembersEnd} -1 headerAfter)
	set(header "${headerBefore}#include \"TextEditorBoxMembers.inl\" // TMG_BOX_CARETS: (TaikoManyGimmicks で足したもの) 矩形選択の宣言\n${headerAfter}")
	tmg_replace(header "	Coordinates GetSelectionStart() const { return mTmgBoxRows.empty() ? mState.mSelectionStart : Coordinates(mTmgBoxRows.front().mLine, std::max(0, mTmgBoxRows.front().mStart)); }
	Coordinates GetSelectionEnd() const { return mTmgBoxRows.empty() ? mState.mSelectionEnd : Coordinates(mTmgBoxRows.back().mLine, std::max(0, mTmgBoxRows.back().mEnd)); }"
"	Coordinates GetSelectionStart() const;
	Coordinates GetSelectionEnd() const;")
	tmg_replace(header "	void ClearBoxSelection()
	{
		mTmgBox = false;
		mTmgBoxRows.clear();
		++mTmgBoxVersion;
	}"
"	void ClearBoxSelection();")
	file(WRITE "TextEditor.h" "${header}")
endif()

file(READ "TextEditor.cpp" source)
string(FIND "${source}" "TMG_BOX_CARETS" hasBoxCaretsSource)
if(hasBoxCaretsSource EQUAL -1)
	tmg_replace(source "		// TMG_BOX: (TaikoManyGimmicks で足したもの) Shift + Alt + 矢印で矩形に選ぶ。Esc で矩形をやめる
		if (alt && shift && !ctrl && TmgBoxKeys())"
"		// TMG_BOX: (TaikoManyGimmicks で足したもの) Shift + Alt + 矢印で矩形に選ぶ・行ごとのカーソルを動かす。Esc で矩形をやめる (TMG_BOX_CARETS)
		if (TmgBoxKeys(ctrl, shift, alt))")
	file(WRITE "TextEditor.cpp" "${source}")
endif()

# (矩形選択を、複数のカーソルに。印は TMG_BOX_MULTI。マウスの受け取りを TmgBoxMouseInput にまとめ、写す文・元に戻すときのカーソルも .inl に任せる)
file(READ "TextEditor.h" header)
string(FIND "${header}" "TMG_BOX_MULTI" hasBoxMulti)
if(hasBoxMulti EQUAL -1)
	tmg_replace(header "	// 矩形で写した文を覚えておく入れ物 (ほかのタブと共有する。貼り付けるとき、クリップボードの文がこれと同じなら矩形で入れる)
	void SetBoxClipboard(std::string* aShared) { mTmgBoxClip = aShared; }"
"	// TMG_BOX_MULTI: カーソルの数
	int GetCursorCount() const { return mTmgBox ? (int)mTmgCursors.size() : 1; }")
	file(WRITE "TextEditor.h" "${header}")
endif()

file(READ "TextEditor.cpp" source)
string(FIND "${source}" "TMG_BOX_MULTI" hasBoxMultiSource)
if(hasBoxMultiSource EQUAL -1)
	tmg_replace(source "	// TMG_BOX: Alt を押しながら押すと、そこから矩形に選ぶ (Shift も押していれば、今の位置からそこまで)
	if (ImGui::IsWindowHovered() && alt && !ctrl && ImGui::IsMouseClicked(0))
	{
		TmgBoxMouse(!shift);
		mTmgDragSelecting = true;
		mLastClick = -1.0f;
	}
"
"	TmgBoxMouseInput(ctrl, shift, alt); // TMG_BOX_MULTI
")
	tmg_replace(source "	if (!ImGui::IsMouseDown(0))
		mTmgDragSelecting = false;
	else if (mTmgDragSelecting && ImGui::IsMouseDragging(0))"
"	if (!ImGui::IsMouseDown(mTmgDragButton)) // TMG_BOX_MULTI
		mTmgDragSelecting = false;
	else if (mTmgDragSelecting && ImGui::IsMouseDragging(mTmgDragButton))")
	tmg_replace(source "		if (mTmgBox) // TMG_BOX
			TmgBoxMouse(false);"
"		if (mTmgBoxDrag) // TMG_BOX_MULTI
			TmgBoxMouse(false);")
	tmg_replace(source "	if (mTmgBoxClip != nullptr && (HasSelection() || !mLines.empty())) // TMG_BOX: (矩形で写した文を覚えておく)
		*mTmgBoxClip = mTmgBox ? TmgBoxText() : std::string();
"
"	if (mTmgBox) // TMG_BOX_MULTI
	{
		ImGui::SetClipboardText(TmgCopyText().c_str());
		return;
	}
")
	tmg_replace(source "	mUndoBuffer.resize((size_t)(mUndoIndex + 1));" "	TmgForgetCursors(mUndoIndex); // TMG_BOX_MULTI\n	mUndoBuffer.resize((size_t)(mUndoIndex + 1));")
	tmg_replace(source "		mUndoBuffer[--mUndoIndex].Undo(this);"
"	{
		mUndoBuffer[--mUndoIndex].Undo(this);
		TmgRestoreCursors(mUndoIndex, false); // TMG_BOX_MULTI
	}")
	tmg_replace(source "		mUndoBuffer[mUndoIndex++].Redo(this);"
"	{
		mUndoBuffer[mUndoIndex++].Redo(this);
		TmgRestoreCursors(mUndoIndex - 1, true); // TMG_BOX_MULTI
	}")
	file(WRITE "TextEditor.cpp" "${source}")
endif()

# (キーを割り当ての表で受ける・選んでいないときは行ごと写す・切り取る。印は TMG_KEYS。中身は .inl)
file(READ "TextEditor.cpp" source)
string(FIND "${source}" "TMG_KEYS" hasKeys)
if(hasKeys EQUAL -1)
	# キー: 矩形のキーから Tab までの並びを、TmgHandleKeys の 1 行に
	set(keysFirst "		// TMG_BOX: (TaikoManyGimmicks で足したもの) Shift + Alt + 矢印で矩形に選ぶ")
	set(keysLast "			EnterCharacter('\\t', shift);\n")
	string(FIND "${source}" "${keysFirst}" keysBegin)
	string(FIND "${source}" "${keysLast}" keysEnd)
	if(keysBegin EQUAL -1 OR keysEnd LESS keysBegin)
		message(FATAL_ERROR "PatchTextEditor.cmake: TMG_KEYS のキーの並びが見つかりません")
	endif()
	string(LENGTH "${keysLast}" keysLastLength)
	math(EXPR keysTail "${keysEnd} + ${keysLastLength}")
	string(SUBSTRING "${source}" 0 ${keysBegin} head)
	string(SUBSTRING "${source}" ${keysTail} -1 tail)
	set(source "${head}		TmgHandleKeys(ctrl, shift, alt); // TMG_KEYS: (TaikoManyGimmicks で足したもの) キーは割り当ての表で受ける (TextEditorBox.inl。前の TMG_SHIFT_BACKSPACE・TMG_BOX_CARETS の替わり)\n${tail}")
	# 写す・切り取る: Copy から Paste の前までを書き直す
	string(FIND "${source}" "void TextEditor::Copy()" copyBegin)
	string(FIND "${source}" "void TextEditor::Paste()" pasteBegin)
	if(copyBegin EQUAL -1 OR pasteBegin LESS copyBegin)
		message(FATAL_ERROR "PatchTextEditor.cmake: TMG_KEYS の Copy・Cut が見つかりません")
	endif()
	string(SUBSTRING "${source}" 0 ${copyBegin} head)
	string(SUBSTRING "${source}" ${pasteBegin} -1 tail)
	set(source "${head}void TextEditor::Copy()
{
	TmgCopy(); // TMG_KEYS: (TaikoManyGimmicks で直したもの) 選んでいなければ行ごと写す (VS Code と同じ)。複数のカーソルも (TextEditorBox.inl)
}

void TextEditor::Cut()
{
	if (IsReadOnly())
	{
		Copy();
		return;
	}
	if (TmgCut()) // TMG_KEYS: (TaikoManyGimmicks で直したもの) 選んでいなければ行ごと切り取る (VS Code と同じ)。複数のカーソルも
		return;
	UndoRecord u;
	u.mBefore = mState;
	u.mRemoved = GetSelectedText();
	u.mRemovedStart = mState.mSelectionStart;
	u.mRemovedEnd = mState.mSelectionEnd;
	Copy();
	DeleteSelection();
	u.mAfter = mState;
	AddUndo(u);
}

${tail}")
	file(WRITE "TextEditor.cpp" "${source}")
endif()
