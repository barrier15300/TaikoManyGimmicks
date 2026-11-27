// ImGuiColorTextEdit の TextEditor (クラスの private) に足す、矩形選択と複数のカーソルの宣言 (TaikoManyGimmicks で足したもの)。
// cmake/PatchTextEditor.cmake が、取ってきた TextEditor.h のクラスの中に、このファイルの #include を足す。中身は TextEditorBox.inl

public:
// TMG_KEYS: テキストの部品が受けるキーの割り当て (動かすキー Left〜DocEnd は、Shift を足すと選びながら動かす)
enum class TmgKey
{
	Undo, Redo, Copy, Cut, Paste, SelectAll, Delete, Backspace, Overwrite, NewLine, Indent, Outdent,
	Left, Right, Up, Down, WordLeft, WordRight, PageUp, PageDown, LineStart, LineEnd, DocStart, DocEnd,
	ColumnLeft, ColumnRight, ColumnUp, ColumnDown, ColumnPageUp, ColumnPageDown, AddCursorAbove, AddCursorBelow,
	MoveLinesUp, MoveLinesDown, MoveTextLeft, MoveTextRight, AddNextOccurrence, SelectAllOccurrences, SingleCursor,
	Count
};
using TmgKeyTable = std::array<std::vector<ImGuiKeyChord>, (size_t)TmgKey::Count>;
static TmgKeyTable DefaultKeyTable();
// 割り当ての表を使う (持ち主が持っておく。nullptr なら既定のもの)
void SetKeyTable(const TmgKeyTable* aTable) { mTmgKeys = aTable; }
// 行ごと写した文を覚えておく入れ物 (ほかのタブと共有する。貼り付けるとき、クリップボードの文がこれと同じなら、行の頭に入れる)
void SetLineClipboard(std::string* aShared) { mTmgLineClip = aShared; }
// 選ぶところを、いくつも決める (1 つ目が主なカーソル)
void SetSelections(const std::vector<std::pair<Coordinates, Coordinates>>& aRanges);
// 選んでいるところ (どのカーソルも) を aText に置き換える (1 回で元に戻せる)
void ReplaceSelections(const std::string& aText);
// カーソルのある行 (選んでいる行) を、上 (aDirection = -1)・下 (1) の行の向こうへ移す
void MoveLines(int aDirection);
// 選んでいる文と同じ、次のところにもカーソルを足す (VS Code の Ctrl+D)・同じところ全部を選ぶ (Ctrl+Shift+L)
void AddNextOccurrence();
void SelectAllOccurrences();

private:
// カーソル 1 つ: 今の位置と、選び始めた位置 (同じなら選んでいない)
struct TmgCursor
{
	Coordinates mAnchor;
	Coordinates mCaret;
	float mX = -1.0f; // 上下へ動かすときの横の位置 (1 文字の幅を 1 とする。-1 なら今の列から)
	bool mPrimary = false; // 主なカーソル (Esc で残る・行や列の表示に使う)

	const Coordinates& Start() const { return mAnchor < mCaret ? mAnchor : mCaret; }
	const Coordinates& End() const { return mAnchor < mCaret ? mCaret : mAnchor; }
	bool Empty() const { return mAnchor == mCaret; }
};
// 書き換え 1 つ: [mStart, mEnd) を mText にする
struct TmgEdit
{
	Coordinates mStart;
	Coordinates mEnd;
	std::string mText;
};
// 元に戻す・やり直すときに戻すカーソル (書き換えの前と後)
struct TmgUndoCursors
{
	std::vector<TmgCursor> mBefore;
	std::vector<TmgCursor> mAfter;
};
// 書き換えた後のカーソル: 書き換え (カーソルの順に 1 つずつ) の終わり・元の位置のまま・元の位置のまま (始まりに入れた文は、選んでいるところの外)
// (Push: 元の位置のまま。そこに入れた文の後ろ)
enum class TmgAfter { Collapse, Keep, Carry, Push };
enum class TmgMove { Left, Right, Up, Down, PageUp, PageDown, Home, End, Top, Bottom };

bool mTmgBox = false; // カーソルが 2 つ以上ある
std::vector<TmgCursor> mTmgCursors; // (文の順。重ならない)
// 矩形 (列の選択): 始まりと今の行・横の位置 (1 文字の幅を 1 とする)。ほかの操作をしたら無効
bool mTmgColumn = false;
int mTmgBoxLineA = 0, mTmgBoxLineB = 0;
float mTmgBoxXA = 0.0f, mTmgBoxXB = 0.0f;
// マウス: 矩形をドラッグしている・Alt で押したところ (動かしたら、そこから矩形)・ドラッグのボタン
bool mTmgBoxDrag = false;
bool mTmgAltPress = false;
int mTmgDragButton = 0;
int mTmgBoxVersion = 0;
const TmgKeyTable* mTmgKeys = nullptr;
std::string* mTmgLineClip = nullptr;
std::string mTmgLineClipOwn;
std::map<int, TmgUndoCursors> mTmgUndoCursors; // (元に戻す記録の番号ごと)

int TmgColumnAt(int aLine, float aX) const;
int TmgNextColumn(int aLine, int aColumn, int aDirection) const;
int TmgWordColumn(int aLine, int aColumn, int aDirection) const;
float TmgLineWidth(int aLine) const;
float TmgXOf(const Coordinates& aAt) const;
const TmgCursor& TmgPrimary() const;
void TmgEnterMulti();
void TmgLeaveMulti();
void TmgNormalize();
void TmgSyncState();
void TmgEnsureVisible(const Coordinates& aAt);
void TmgBoxUpdate();
void TmgBoxPrepare();
void TmgBoxMouse(bool aBegin);
void TmgBoxMouseInput(bool aCtrl, bool aShift, bool aAlt);
const TmgKeyTable& TmgKeys() const;
void TmgHandleKeys(bool aCtrl, bool aShift, bool aAlt);
void TmgBoxExtend(int aDx, int aDy);
void TmgToggleCursor(const Coordinates& aAt);
void TmgAddCursors(int aDirection);
Coordinates TmgMoved(const TmgCursor& aCursor, TmgMove aMove, bool aSelect, bool aWord, float& aX) const;
void TmgMoveCursors(TmgMove aMove, bool aSelect, bool aWord);
bool TmgBoxWide() const;
std::string TmgBoxText() const;
std::string TmgCopyText(bool& aLines) const;
std::string& TmgLineClip();
void TmgCopy();
bool TmgCut();
std::vector<std::pair<Coordinates, Coordinates>> TmgFindAll(const std::string& aText, bool aWholeWord) const;
void TmgWordAt(const Coordinates& aAt, Coordinates& aStart, Coordinates& aEnd) const;
bool TmgWholeWord(const Coordinates& aStart, const Coordinates& aEnd) const;
void TmgApply(std::vector<TmgEdit> aEdits, TmgAfter aAfter, const std::vector<TmgCursor>* aCursors = nullptr);
void TmgBoxReplace(const std::vector<std::string>& aTexts);
void TmgBoxErase(int aDirection);
void TmgIndent(bool aOut);
int TmgRowEnd(int aLine) const;
bool TmgMoveText(int aDirection);
bool TmgBoxCharacter(ImWchar aChar, bool aShift);
bool TmgBoxPaste(const char* aText);
void TmgForgetCursors(int aFrom);
void TmgRestoreCursors(int aIndex, bool aAfter);
void TmgBoxDraw(int aLine, const ImVec2& aLineStart) const;
