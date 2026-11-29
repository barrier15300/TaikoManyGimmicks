# スキンの書き方（skinconfig.json と Lua）

TaikoManyGimmicks の画面に見えるものは、すべてスキンが描きます。
スキンのフォルダには、次の 2 つを置きます。

- `skinconfig.json`：どの画面に、どの Lua のファイルを並べるか。ゲームの処理に使う寸法（画面・レーンなど）と効果音。遊ぶ人が変えられる、スキンの設定。
- `….lua`（要素）：**何を読むか**（画像・フォント）と、**どう描くか**。画像やフォントを実際に読み、持っておくのは本体です。

> ゲームの使い方は README.txt にまとめてあります（同じフォルダに入っています）。

---

## 1. はじめの一歩

`Skins\Default` をフォルダごと写して、`Skins\MySkin` のような名前にし、設定の SkinFolderName で選びます。

`Skins\MySkin\judge_count.lua` を作ります（文字コードは UTF-8）：

```lua
local M = {}

-- 何を読むか
M.load = {
	number = { image = "Image/Playing/number.png", dx = 10 },
}

-- どう描くか
function M.draw(res)
	res.number:number(game.good, 300, 420)
	res.number:number(game.ok, 300, 460)
	res.number:number(game.bad, 300, 500)
end

return M
```

`Skins\MySkin\skinconfig.json` の `Playing` の `elems` の最後に足します（後に並べたものほど手前に描きます）。

```json
"Playing": {
  "elems": [
    "Elements/background.lua",
    …
    "Elements/titles.lua",
    "judge_count.lua"
  ],
```

ゲームの中で **F6** を押すと、スキンを読み直します。書き換えたら F6、で確かめられます。

- 要素はいくつでも並べられます。同じ Lua を 2 回並べると、別々の 2 つとして動きます。
- `Skins\Default\Elements` の Lua が、そのまま見本になります。

---

## 2. skinconfig.json

文字コードは UTF-8 です。`//` と `/* */` のコメントを書けます。
`Skins\Default\skinconfig.json` を写して書き換えるのが簡単です。

```json
{
  "Info": { "name": "MySkin", "rx": 1280, "ry": 720 },
  "Settings": {
    "color": { "label": "色", "choices": { "1p": "1P (赤)", "2p": "2P (青)" }, "default": "1p" }
  },
  "Sound": {
    "DON": { "filepath": "Sound/don.wav", "buffernum": 2 },
    "KA": "Sound/ka.wav",
    "BALLOON": "Sound/balloon.wav"
  },
  "Title":      { "elems": [ "Elements/title.lua" ] },
  "SongSelect": { "elems": [ "Elements/songselect_background.lua", "Elements/song_boxes.lua", "Elements/course_list.lua" ] },
  "Loading":    { "elems": [ "Elements/loading.lua" ] },
  "Playing": {
    "elems": [ "Elements/background.lua", "Elements/lane.lua", "Elements/notes.lua" ],
    "Lane": { "x": 802.5, "y": 255, "width": 955, "height": 130, "judge": 75 },
    "Note": { "width": 128, "height": 128 },
    "Barline": { "width": 2, "height": 130, "branchwidth": 4 }
  },
  "Result": { "elems": [ "Elements/result.lua" ] }
}
```

| 場所 | 意味 |
|---|---|
| `Info.name` | スキンの名前 |
| `Info.rx`・`Info.ry` | 画面の大きさ（px。変えたら再起動） |
| `Settings` | 遊ぶ人が設定画面で変えられる、スキンの設定（下の「スキンの設定」） |
| `Sound.DON`・`KA`・`BALLOON` | 効果音（面・縁・風船が割れた）。ファイルだけか、`filepath` と `buffernum`（同時に鳴らせる数。省くと 3） |
| （画面）`.elems` | その画面に描く Lua のファイルを、奥から順に。`"Elements/combo.lua"` のようにフォルダの中も指せます |
| `Playing.Lane` | レーンの真ん中（`x`・`y`）・大きさ（`width`・`height`）・左端から判定枠の中心まで（`judge`）。音符の流れる速さと位置が変わります |
| `Playing.Note` | 音符の画像 1 コマを描く大きさ |
| `Playing.Barline` | 小節線の太さ・長さ・分岐の始まりの小節線の太さ（.tmg の `#BARLINESIZE` の初めの値） |

画面は `Title`（タイトル）・`SongSelect`（選曲）・`Loading`（読み込み）・`Playing`（演奏）・`Result`（結果）・`Pause`（一時停止）です。`elems` の無い画面には何も描かれません。

`Pause` は、演奏中に Esc で一時停止している間、演奏画面の上に重ねて描く画面です（書かなくてもかまいません。無ければ本体が描きます）。`game` の値は演奏画面と同じものが読めます（`game.now` だけは、一時停止してからの秒）。一時停止の間は、演奏の時計が止まるので、演奏画面の要素も止まって見えます。既定のスキンの `Elements/pause.lua` が例です。

遊ぶ人は、設定画面の「隠すスキンの要素」（設定 `HiddenSkinElements`）で、`elems` の要素を 1 つずつ隠せます（スキンごとに覚えます）。隠した要素は `draw` だけが呼ばれません（`start`・`hit`・`update` は呼ばれるので、出し直すと続きから動きます）。見せたいものは、要素のファイルを分けておくと、遊ぶ人が選びやすくなります。

書いていない寸法は、上の例の値になります。読めない値・知らない名前があっても止まらず、読み込んだときにまとめて知らせます。

### スキンの設定（Settings）

スキンが、遊ぶ人に選んでほしいこと（色・出すもの・速さなど）を `Settings` に書くと、設定画面の「スキン」のページに出ます。
遊ぶ人が変えた値は、スキンごとに config.json の `"SkinSettings"` に残ります。要素の Lua では `settings.<名前>` で読みます（読むだけ）。
値を変えると、スキンを読み直します（`load` で画像を選び分けられます）。

```json
"Settings": {
  "color":  { "label": { "ja": "色", "en": "Color" }, "description": "背景などの色",
              "choices": { "1p": { "ja": "1P (赤)", "en": "1P (red)" }, "2p": "2P" }, "default": "1p" },
  "names":  { "label": "音符の名前を出す", "default": true },
  "flight": { "label": "飛ぶ秒", "default": 0.5, "min": 0.1, "max": 2, "step": 0.1, "unit": "秒" },
  "count":  { "label": "粒の数", "default": 28, "min": 0, "max": 100, "step": 4 }
}
```

| 名前 | 意味 |
|---|---|
| `label` | 設定画面に出す名前（省くと設定の名前） |
| `description` | 設定画面の下に出す説明 |
| `default` | 既定値。`true`・`false` ならオン・オフの設定、数なら数の設定 |
| `choices` | 選ぶ設定の、選べる値。`{ "値": "出す名前", … }` か `[ "値", … ]`。`default` は値のどれか（省くと初めのもの） |
| `min`・`max`・`step` | 数の設定の範囲と、←→ 1 回で変える量（省くと範囲なし・1）。`default`・`min`・`max`・`step` がすべて整数なら、整数の設定 |
| `unit` | 数の後ろに出す単位 |

- `label`・`description`・`unit`・`choices` の出す名前は、文字列か、言語ごとの `{ "ja": "…", "en": "…" }` で書けます（今の言語が無ければ `ja`、それも無ければ初めのもの）。
- Lua で読む値は、オン・オフは `true`・`false`、数は数、選ぶ設定は値の文字列（`"2p"` など）です。
- config.json の値が今のスキンで使えない（選べる値に無い・範囲の外）ときは、既定値になります。
- `/SkinSetting 名前 値` のコマンドでも変えられます（`/SkinSetting` だけで一覧）。

```lua
-- Skins\Default\Elements\layout.lua: 色の設定で 1pColor・2pColor の画像を選ぶ
function layout.color(name)
	return (settings.color == "2p" and "2pColor/" or "1pColor/") .. name
end
```

---

## 3. 要素のファイル

ファイルの最後で、次のものを入れた表を返します。どれも省けます。知らない名前を入れるとエラーになります（書き間違いに気づけるように）。

| 名前 | いつ呼ばれるか |
|---|---|
| `load` | スキンを読むとき。読むものの表か、その表を返す関数 |
| `start(res)` | その画面に入ったとき。演奏画面では、譜面制作モードで途中から再生したときも |
| `hit(res, hit)` | 演奏画面で音符を叩いたとき（1 回につき 1 度） |
| `update(res, dt)` | 毎フレーム、描く前に。`dt` は前のフレームからの秒 |
| `draw(res)` | 毎フレーム、その要素を描くとき |

- `res` は、`load` で読んだものの表です（`load` と同じ名前で入っています）。
- `load` でも `game` の値とスキンの設定（`settings`）を読めます（例：`settings.color` で 1P・2P の色の画像を選ぶ。`Skins\Default\Elements\layout.lua` の `layout.color`）。設定 SkinFolderName やスキンの設定を変えると、スキンを読み直します。
- 描く関数は `draw` の中でだけ使えます。
- 要素ごとに変数（グローバル）は分かれています。ほかの要素と名前がぶつかりません。共有したいときは `require` を使います（6 章）。

### load（読むもの）

```lua
M.load = {
	bg     = "Image/Playing/bg.png",                                  -- 画像（パスだけ）
	number = { image = "Image/number.png", dx = 10, dy = 1 },          -- 横 10・縦 1 のコマに分ける
	icon   = { image = "Image/icon.png", width = 64, height = 64 },    -- 描く大きさを決める
	title  = { font = "myfont.ttf", name = "フォントの名前", size = 40, thick = 10, edge = 3 },
}
```

- パスは、スキンのフォルダの中だけです。`/` で区切って書きます（`..`・`\`・ドライブは使えません）。
- 同じ画像は 1 回だけ読み、要素どうしで共有します。
- 画像が読めなくても止まりません（何も描かれず、読み込んだときに知らせます）。
- フォントの `name` は、`font` のファイルに入っているフォントの名前です。見つからなければ既定のフォントになります（ファイルが読めないことは `Skin.log` にだけ書きます）。`thick` は太さ（12 が標準）、`edge` は縁の太さ（px）、`space` は文字の間隔に足す px です。
- いくつも読むときは、関数にして作れます。

```lua
function M.load()
	local list = {}
	for i = 1, 8 do list["star" .. i] = "Image/star" .. i .. ".png" end
	return list
end
```

### hit（叩いたとき）

`hit` は、次の値の入った表です。見逃したときは呼ばれません。

| 名前 | 意味 |
|---|---|
| `judge` | `"good"`（良）・`"ok"`（可）・`"bad"`（不可）・`"roll"`（連打・風船） |
| `type` | 音符の種類の文字（`"1"` 面・`"2"` 縁・`"3"` 大面・`"4"` 大縁・`"5"` 連打・`"6"` 大連打。風船が割れたときは `"3"`） |
| `score` | 足した点 |
| `time` | 叩いた時刻（`game.now` と同じ時計の秒） |

---

## 4. 描く

座標は画面の左上が (0, 0) で、右・下へ増えます。描く設定は、要素ごとに初めの状態から始まり、終わると元に戻ります。

### 画像

```lua
res.bg:draw(640, 360)                 -- 真ん中を (640, 360) に
res.number:draw(100, 50, 3)           -- 3 番のコマ（コマは 0 から）
res.icon:draw(100, 50, { alpha = 128, scale = 1.5, angle = 45 })
res.number:number(game.score, 300, 80, { align = "right", step = 20 })
```

`画像:draw(x, y [, コマの番号か、描き方の表])`

| 描き方 | 意味 |
|---|---|
| `frame` | コマの番号（0 から） |
| `alpha` | 濃さ（0〜255） |
| `scale`・`scale_x`・`scale_y` | 拡大 |
| `angle` | 角度（度。時計回り） |
| `anchor_x`・`anchor_y` | 画像のどこを (x, y) に置くか（0〜1。0 が左・上、0.5 が真ん中、1 が右・下）。回すときの中心にもなります |
| `rect` | 画像の一部だけを描く（`{ x, y, 幅, 高さ }`） |

`画像:number(値, x, y [, 描き方の表])`：0〜9 のコマがある画像で数を描きます（小数・符号は描きません）。

| 描き方 | 意味 |
|---|---|
| `align` | `"right"`（省いたとき。x が右端の数字の真ん中）・`"center"`・`"left"` |
| `step` | 数字の間隔（px。拡大する前の大きさで書きます。省くと画像の幅） |
| `stretch` | 上へ伸ばす量（高さの何倍か） |
| `alpha`・`scale`・`scale_x`・`scale_y` | 上と同じ |

`画像.width`・`画像.height`・`画像.frames` で、1 コマの大きさとコマの数が分かります。

### 文字

`フォント:draw(文, x, y [, 描き方の表])`：(x, y) は左上です。

| 描き方 | 意味 |
|---|---|
| `color`・`edge` | 色・縁の色（`0xFF8800` か `gfx.rgb(255, 136, 0)`） |
| `align` | `"left"`（省いたとき）・`"center"`・`"right"` |
| `alpha` | 濃さ |

`フォント:width(文)` で幅、`フォント.size` で大きさが分かります。
`gfx.text(文, x, y [, 色, 濃さ])` は、既定のフォント（16px）で描きます。

### 図形・設定

| 関数 | 意味 |
|---|---|
| `gfx.rect(x1, y1, x2, y2, 色 [, { alpha, fill }])` | 四角形（`fill = false` なら枠だけ） |
| `gfx.line(x1, y1, x2, y2, 色 [, { alpha, thickness }])` | 線 |
| `gfx.circle(x, y, 半径, 色 [, { alpha, fill, thickness }])` | 円 |
| `gfx.rgb(赤, 緑, 青)` | 色（各 0〜255） |
| `gfx.bright(赤, 緑, 青)` | この後に描くものに掛ける明るさ（255 で元のまま） |
| `gfx.add_color(赤, 緑, 青)` | この後に描くものに足す色（-255〜255） |
| `gfx.clip(x1, y1, x2, y2)` | この後に描く範囲。`gfx.clip()` で元に戻します |

### 音符（演奏画面）

```lua
gfx.notes(res.note, { barline = 0xFFFFFF, branch_barline = 0xFFFF00 })
```

このフレームに描く音符と小節線を、全部描きます（数が多いので、本体がまとめて描きます）。並べ方・大きさ・向き・色は譜面が決めます。
音符の大きさは skinconfig.json の `Note`、小節線の太さと長さは `Barline` です。

| 描き方 | 意味 |
|---|---|
| `barline`・`branch_barline` | 小節線の色・分岐の始まりの小節線の色 |

画像は、横に 15 コマ並べたものを `dx = 15` で読みます。コマの並びは、0 判定枠・1 面・2 縁・3 大面・4 大縁・5 連打の頭・6 胴体・7 尻尾・8〜10 大連打・11 風船・12 風船の後ろ・13 くす玉・14 くす玉の後ろ、です。

`for type, x, y, size, name, end_x, end_y in notes() do … end` で、描く音符を 1 つずつ（奥から順に）見ることもできます。`notes(x1, y1, x2, y2)` のように範囲を渡すと、位置がその中にある音符だけを返します（連打は、頭から終わりまでのどこかが x の範囲に入るもの。音符の多い譜面でも、Lua で全部を見ずに済みます）。

| 値 | 意味 |
|---|---|
| `type` | 音符の種類の文字（`"1"` 面・`"2"` 縁・`"3"` 大面・`"4"` 大縁・`"5"` 連打・`"6"` 大連打・`"7"` 風船・`"9"` くす玉） |
| `x`・`y`・`size` | 位置と拡大率 |
| `name` | 音符の名前の番号（0 ドン・1 ド・2 コ・3 カッ・4 カ・5 ドン(大)・6 カッ(大)・7 連打・8 連打(大)・10 ふうせん・11 くす玉。ダミーは nil）。面・縁は前後の間隔で決まります（後ろが 8 分音符まで詰まっていれば「ド」「カ」、まとまりの最後は「ドン」「カッ」。前後が空いた 3 連・5 連は「ドコドン」「ドコドコドン」） |
| `end_x`・`end_y` | 連打・大連打の終わりの位置（ほかは nil） |

`Skins\Default\Elements\senotes.lua` が、名前をレーンの下に出す見本です（画像 `senote.png` のコマが、この番号の順。9 は連打の線）。

### 選曲画面の箱とクリック

`for box in boxes(13) do … end` で、選んでいる箱を真ん中にして、曲・ジャンルの箱を上から順に 13 個返します。`box` は次の値の入った表です。

| 名前 | 意味 |
|---|---|
| `offset` | 選んでいる箱からいくつ離れているか（選んでいる箱が 0） |
| `position` | 今の位置（選んでいる箱が 0。動いている間は小数） |
| `title`・`subtitle`・`bpm`・`levels` | 曲名・サブタイトル・BPM・★の数の表（`{ easy = 3, oni = 8 }`） |
| `genre`・`open`・`caption` | ジャンルの箱か・開いているか・説明（ジャンルの箱の `title` はジャンルの名前） |
| `r`・`g`・`b` | ジャンルの色（`gfx.add_color` に渡す） |

`clickable(x1, y1, x2, y2, …)` で、その範囲をマウスでクリックできるようにします（`draw` のたびに呼びます。重なったら後に呼んだものが手前）。

| 書き方 | クリックすると |
|---|---|
| `clickable(x1, y1, x2, y2, "box", box.offset)` | その箱へ移る（選んでいる箱なら決定） |
| `clickable(x1, y1, x2, y2, "course", "oni")` | その難易度を選ぶ（選んでいる難易度なら始める） |
| `clickable(x1, y1, x2, y2, "back")` | 難易度の選択から戻る |
| `clickable(x1, y1, x2, y2, "pause", 番号)` | 一時停止の画面で、その項目（`game.pause_items` の番号）を選ぶ（選んでいる項目なら決める） |

### そのほか

| 関数 | 意味 |
|---|---|
| `ease(割合, "out", "back")` | 動きの緩急。2 つ目は `in`・`out`・`inout`・`outin`、3 つ目は `linear`・`sine`・`quad`・`cubic`・`quart`・`quint`・`expo`・`circ`・`back`・`elastic`・`bounce` |
| `require("名前")` | スキンのフォルダの `名前.lua` を動かして、その結果を返します（2 回目からは同じ結果） |
| `print(…)` | exe の横の `Skin.log` に書きます（確認用） |
| `value_names()` | `game` で読める名前の並び |

Lua の標準の関数では、`string`・`table`・`math`・`utf8`・`coroutine` と基本の関数が使えます。ファイルを開く・プログラムを動かすもの（`io`・`os`・`load` など）は使えません。

---

## 5. 本体の値（game）

`game.combo` のように読みます（書き換えられません）。その画面で使えない値は `nil` です。無い名前を読むとエラーになります。
スキンの設定は `game` ではなく `settings.<名前>` で読みます（2 章の「スキンの設定」）。

### どの画面でも

| 名前 | 意味 |
|---|---|
| `scene` | `"title"`・`"songselect"`・`"loading"`・`"playing"`・`"result"` |
| `now` | 時刻（秒）。演奏画面では演奏の時計、ほかの画面ではその画面に入ってから |
| `delta` | 前のフレームからの秒 |
| `fps`・`screen_width`・`screen_height`・`mouse_x`・`mouse_y` | FPS・画面の大きさ・マウスの位置 |
| `skin_name`・`language`・`autoplay` | スキンの名前・言語（`"ja"` など）・オート演奏か |
| `hit_note_display` | 設定 HitNoteDisplay（叩いた音符を飛ばして見せるか） |
| `lane_x`・`lane_y`・`lane_width`・`lane_height`・`note_width`・`note_height` | skinconfig.json の `Lane`・`Note` |

### 演奏画面・結果画面

| 名前 | 意味 |
|---|---|
| `title`・`subtitle`・`title_visible`・`subtitle_visible` | 曲名・サブタイトルと、表示する設定か |
| `course`・`course_name`・`level` | コース（0〜4）・名前（`"easy"`・`"normal"`・`"hard"`・`"oni"`・`"edit"`）・★の数（選曲画面から始めたときだけ） |
| `chart_type`・`environment`・`scroll_type` | `"tja"`・`"tmg"` / 演奏環境（`"default"`・`"taikojiro"`・`"taikodaijiro"`・`"tjaplayer"`） / `"normal"`・`"bmscroll"`・`"hbscroll"` |
| `play_speed`・`note_total` | 再生速度・音符の数（魂ゲージの計算に使う数） |
| `time` | 曲の中の時刻（秒。曲の前の空白を除く） |
| `bpm`・`hispeed` | 今の BPM・HISPEED |
| `bar`・`bar_count`・`bar_progress` | 今の小節・小節の数・小節の中の割合（0〜1） |
| `gogo`・`lyric`・`paused` | ゴーゴー中か・今の歌詞・譜面制作モードで止めているか |
| `branch`・`branch_from`・`branch_to`・`branch_progress` | 今の分岐（`"none"`・`"normal"`・`"expert"`・`"master"`）・切り替えの動きの元と先・進み具合（0〜1。動いていなければ 3 つとも nil） |
| `level_hold` | LEVELHOLD 中か |
| `judge_x`・`judge_y` | 判定枠の位置 |
| `score`・`good`・`ok`・`bad`・`roll`・`combo`・`max_combo`・`rate` | 成績 |
| `soul`・`soul_max`・`soul_rate` | 魂ゲージ（`soul_rate` は 0〜1。0.8 を越えるとクリア） |
| `roll_count`・`roll_kind`・`rolling`・`balloon_remaining` | 叩いている（最後に叩いた）連打・風船：そのノーツを叩いた数・種類（`"roll"`・`"big_roll"`・`"balloon"`・`"kusudama"`。まだ叩いていなければ nil）・まだ続いているか・風船とくす玉の残りの打数（連打なら nil） |
| `branch_good`・`branch_ok`・`branch_bad`・`branch_roll`・`branch_score`・`branch_rate` | 分岐の判定に使う成績 |
| `pause_menu`・`pause_cursor`・`pause_items` | 一時停止しているか・選んでいる項目の番号（1 から）・項目の名前の並び（`"続ける"`・`"やり直す"`・`"選曲画面へ"`。言語の設定の言葉） |
| `pause_title`・`pause_hint` | 一時停止の画面の見出しと、操作の説明（言語の設定の言葉） |

### 起きてからの秒（演奏画面・結果画面。まだなら nil）

| 名前 | 意味 |
|---|---|
| `since_don_left`・`since_don_right`・`since_ka_left`・`since_ka_right` | 太鼓の面・縁を叩いてから |
| `since_combo`・`since_score` | コンボ・スコアが増えてから |
| `since_lane_don`・`since_lane_ka`・`since_lane_roll`・`since_lane_hit` | レーンが光ってから（面・縁・連打・音符に当たった） |
| `since_branch` | 分岐が切り替わってから |
| `since_gogo` | ゴーゴーが始まってから（ゴーゴーでなければ nil） |

### 読み込み画面

| 名前 | 意味 |
|---|---|
| `loading_title`・`loading_status`・`tip` | 譜面の種類・今何をしているか・Tips（どれも文） |
| `loading_rate` | 進み具合（0〜1。分からない間は nil） |

### 選曲画面（曲の箱を選んでいるとき）

| 名前 | 意味 |
|---|---|
| `song_title`・`song_subtitle`・`song_bpm` | 選んでいる曲 |
| `song_levels` | コースの名前 → ★の数の表（`{ easy = 3, oni = 8 }`。無いコースは入りません） |
| `choosing_course`・`cursor_course` | コースを選んでいるところか（どの画面でも読めます）・選んでいるコースの名前 |

---

## 6. 例

### 曲の進み具合のバー

```lua
local M = {}

function M.draw()
	local rate = (game.bar + game.bar_progress) / math.max(1, game.bar_count)
	gfx.rect(0, 712, 1280, 720, 0x202020)
	gfx.rect(0, 712, 1280 * math.min(1, rate), 720, 0xFF5050)
end

return M
```

### 叩いたところから広がる輪（いくつでも増える）

```lua
local M = {}
local rings = {}

function M.start() rings = {} end

function M.hit(res, hit)
	if hit.judge == "good" or hit.judge == "ok" then
		rings[#rings + 1] = { time = hit.time, color = hit.judge == "good" and 0xFFD040 or 0xFFFFFF }
	end
end

function M.draw()
	for i = #rings, 1, -1 do
		local t = (game.now - rings[i].time) / 0.4
		if t < 0 or t > 1 then
			table.remove(rings, i)
		else
			gfx.circle(game.judge_x, game.judge_y, 40 + 80 * ease(t, "out", "cubic"), rings[i].color,
				{ fill = false, thickness = 4, alpha = 255 * (1 - t) })
		end
	end
end

return M
```

### 音符の下に影（`notes.lua` より前に並べる）

```lua
local M = {}

function M.draw()
	for type, x, y, size in notes() do
		gfx.circle(x + 4, y + 6, 34 * size, 0x000000, { alpha = 90 })
	end
end

return M
```

### 要素どうしで値を共有する

`Elements/shared.lua` に `return { count = 0 }` と書いておくと、どの要素からも同じ表を使えます。

```lua
local shared = require("Elements/shared")
shared.count = shared.count + 1
```

---

## 7. うまく動かないとき

- 読み込みのときの間違いは、まとめて知らせます。動いている間のエラーは、その要素のその関数だけを止めて画面に出します。どちらも exe の横の `Skin.log` に、どのファイルの何行目かを書きます。直して F6 で読み直すと、また動きます。
- 使えない値は `nil` です。`nil` と数を比べる・足すとエラーになるので、`if game.since_combo and game.since_combo < 0.2 then` のように確かめます。
- 終わらないループは、自動で止めてエラーにします。使えるメモリは、スキン全体で 256MB（画像・フォントを除く）までです。
- 何百回も描くときは、描き方の表 `{ … }` を毎回作らず、1 つ作っておいて値だけ書き換えると速くなります（コマの番号だけなら、`res.bar:draw(x, y, 3)` のように数で渡すのがいちばん速いです）。同じ `game` の値・`res` の画像を何度も使うときは、`local` に入れておきます。
- 動きは `game.now`・`dt` から決めてください。録画の書き出しでも同じ絵になります。乱数（`math.random`）の並びは、演奏画面では譜面ごとに決まっています。
- 画面が真っ黒なときは、その画面の `elems` が空か、並べた Lua が読めていません（`Skin.log` を見てください）。
