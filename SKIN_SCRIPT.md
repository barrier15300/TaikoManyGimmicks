# スキンの書き方（skinconfig.json と Lua）

TaikoManyGimmicks の画面に見えるものは、すべてスキンが描きます。
スキンのフォルダには、次の 2 つを置きます。

- `skinconfig.json`：どの画面に、どの Lua のファイルを並べるか。ゲームの処理に使う寸法（画面・レーンなど）と効果音。遊ぶ人が変えられる、スキンの設定。
- `….lua`（要素）：**何を読むか**（画像・フォント）と、**どう描くか**。画像やフォントを実際に読み、持っておくのは本体です。
- `….wasm`（要素。WebAssembly）：Lua の代わりに、C++ などで書いた要素も並べられます（8 章）。Lua の要素と混ぜて並べてかまいません。
- `….hlsl`（カスタムシェーダー・頂点シェーダー）：描いたものにかけるエフェクトや、メッシュ・3D のモデルの頂点の動きを、自分で書くときだけ（4 章の「カスタムシェーダー」・「頂点シェーダー」）。ゲームが読むときに変換します。
- `….glb`・`….fbx` など（3D のモデル）：3D のモデルを描くときだけ（4 章の「3D」）。
- `….ogg`・`….wav` など（音）：打音のほかに、要素から音を鳴らすときだけ（4 章の「音」）。

> ゲームの使い方は README.txt にまとめてあります（同じフォルダに入っています）。

---

## 1. はじめの一歩

同梱のスキンは、`Skins\Default`（1280 × 720）と、同じ見た目を 1920 × 1080 で描き直した `Skins\ClassicFHD` です。1920 × 1080 のスキンを作るときは、`Skins\ClassicFHD` のほうを写すと、位置と大きさを直さずに済みます。

`Skins\Default` をフォルダごと写して、`Skins\MySkin` のような名前にし、設定の SkinFolderName で選びます。

譜面ごとにスキンを決めることもできます。譜面のヘッダーに `SKIN:MySkin`（`Skins` の中のフォルダ名）と書くと、その譜面を遊ぶ間（読み込み・演奏・結果）だけ、そのスキンになります（選曲画面に戻ると、設定のスキンに戻ります）。スキンを譜面と一緒に配るときは、スキンのフォルダを譜面のフォルダに入れて、譜面のフォルダからのパスを書きます（`SKIN:MySkin`・`SKIN:../Skins/MySkin` など。譜面のフォルダからのパスを先に探し、無ければ `Skins` の中を探します）。スキンの設定（Settings）の値は、フォルダの名前ごとに覚えます。遊ぶ人は、設定 UseChartSkin を切ると、譜面が決めたスキンを使わないようにできます。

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

ゲームの中で **F6** を押すと、スキンを読み直します。書き換えたら F6、で確かめられます。変わっていない画像と音はそのまま使うので、すぐ終わります（ファイルの大きさと更新時刻で見分けます。絵が新しくならないときは、続けてもう一度 F6 を押すと、全部読み直します）。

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
| `Info.rx`・`Info.ry` | 画面の大きさ（px。スキンを読み直す（F6・スキンを替える）と変わります。ウィンドウの大きさはそのままで、縦横の比を保って映します） |
| `Info.emulate` | エミュレート解像度 `{ "rx": 1280, "ry": 720 }`（省くとこの値）。譜面に書く px（`#JPOSSCROLL` の動き・`#JUDGEDELAY` の位置・`#BARLINESIZE`・`Screen.Center`・`SCROLLFIELD.width`）と、設定の描画範囲（DrawRange）は、この大きさの画面の px として読み、`rx`・`ry` との割合（縦と横の小さいほう）で大きさを変えます。1280 × 720 のスキンを大きくしただけのスキン（1.5 倍の 1920 × 1080 にしたものなど）は 1280 × 720 にしておくと、1280 × 720 で作られた譜面が同じに見えます |
| `Settings` | 遊ぶ人が設定画面で変えられる、スキンの設定（下の「スキンの設定」） |
| `Sound.DON`・`KA`・`BALLOON` | 効果音（面・縁・風船が割れた）。ファイルだけか、`filepath` と `buffernum`（同時に鳴らせる数。省く・0 なら 1。1〜32 に収めます。演奏中も録画も同じ数。超えると、いちばん古い音を止めて鳴らします） |
| （画面）`.elems` | その画面に描く Lua のファイルを、奥から順に。`"Elements/combo.lua"` のようにフォルダの中も指せます |
| `Playing.Lane` | レーンの真ん中（`x`・`y`）・大きさ（`width`・`height`）・左端から判定枠の中心まで（`judge`）。音符の流れる速さと位置が変わります |
| `Playing.Note` | 音符の画像 1 コマを描く大きさ |
| `Playing.Barline` | 小節線の太さ・長さ・分岐の始まりの小節線の太さ（.tmg の `#BARLINESIZE` の初めの値） |

画面は `Title`（タイトル）・`SongSelect`（選曲）・`Loading`（読み込み）・`Playing`（演奏）・`Result`（結果）・`Pause`（一時停止）です。`elems` の無い画面には何も描かれません。

`Pause` は、演奏中に Esc で一時停止している間、演奏画面の上に重ねて描く画面です（書かなくてもかまいません。無ければ本体が描きます）。`game` の値は演奏画面と同じものが読めます（`game.now` だけは、一時停止してからの秒）。一時停止の間は、演奏の時計が止まるので、演奏画面の要素も止まって見えます。既定のスキンの `Elements/pause.lua` が例です。

遊ぶ人は、設定画面の「隠すスキンの要素」（設定 `HiddenSkinElements`）で、`elems` の要素を 1 つずつ隠せます（スキンごとに覚えます）。隠した要素は `draw` だけが呼ばれません（`start`・`hit`・`update` は呼ばれるので、出し直すと続きから動きます）。要素の拡張子（`.lua`・`.wasm`）は区別しないので、スキンが要素を Lua と WebAssembly（8 章）で入れ替えても、隠したままになります。見せたいものは、要素のファイルを分けておくと、遊ぶ人が選びやすくなります。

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
- Default は、色（`color`）のほかに、飛ばすノーツの数（`hit_note_limit`。既定 128）を持っています。叩いた音符が魂へ飛ぶ `flying_notes` と、魂ではじける `soul_explosion` が、同時に持つ数の上限にします（いっぱいなら一番古いものを上書きする。リングバッファ）。飛ばしたくないときは、遊ぶ人がこの 2 つの要素を隠します。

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
	trail  = { canvas = "trail" },                                      -- キャンバス（描いた絵をためておく画像。4 章）
	wave   = { shader = "Shaders/wave" },                                -- カスタムシェーダー（4 章）
	flag   = { vertex_shader = "Shaders/mesh_wave" },                    -- 頂点シェーダー（4 章）
	robot  = { model = "Models/robot.glb" },                             -- 3D のモデル（4 章）
	cheer  = { sound = "Sound/cheer.ogg", voices = 2 },                  -- 音（4 章）
}
```

- パスは、スキンのフォルダの中だけです。`/` で区切って書きます（`..`・`\`・ドライブは使えません）。
- 同じ画像は 1 回だけ読み、要素どうしで共有します。
- 画像・音が読めなくても止まりません（何も描かれず・鳴らず、読み込んだときに知らせます）。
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
| `blend`・`effects` | 重ね方・エフェクト（下の「重ね方・エフェクト・レイヤー」） |

`画像:number(値, x, y [, 描き方の表])`：0〜9 のコマがある画像で数を描きます（小数・符号は描きません）。

| 描き方 | 意味 |
|---|---|
| `align` | `"right"`（省いたとき。x が右端の数字の真ん中）・`"center"`・`"left"` |
| `step` | 数字の間隔（px。拡大する前の大きさで書きます。省くと画像の幅） |
| `stretch` | 上へ伸ばす量（高さの何倍か） |
| `alpha`・`scale`・`scale_x`・`scale_y`・`blend`・`effects` | 上と同じ |

`画像.width`・`画像.height`・`画像.frames` で、1 コマの大きさとコマの数が分かります。

### 文字

`フォント:draw(文, x, y [, 描き方の表])`：(x, y) は左上です。

| 描き方 | 意味 |
|---|---|
| `color`・`edge` | 色・縁の色（`0xFF8800` か `gfx.rgb(255, 136, 0)`） |
| `align` | `"left"`（省いたとき）・`"center"`・`"right"` |
| `alpha` | 濃さ |
| `blend`・`effects` | 重ね方・エフェクト（下の「重ね方・エフェクト・レイヤー」。縁取り・影・発光など） |

`フォント:width(文)` で幅、`フォント.size` で大きさが分かります。
`gfx.text(文, x, y [, 色, 濃さ])` は、既定のフォント（16px）で描きます。

### 図形・設定

| 関数 | 意味 |
|---|---|
| `gfx.rect(x1, y1, x2, y2, 色 [, { alpha, fill }])` | 四角形（`fill = false` なら枠だけ） |
| `gfx.line(x1, y1, x2, y2, 色 [, { alpha, thickness }])` | 線 |
| `gfx.circle(x, y, 半径, 色 [, { alpha, fill, thickness }])` | 円（縁はなめらか） |
| `gfx.rgb(赤, 緑, 青)` | 色（各 0〜255） |
| `gfx.bright(赤, 緑, 青)` | この後に描くものに掛ける明るさ（255 で元のまま） |
| `gfx.add_color(赤, 緑, 青)` | この後に描くものに足す色（-255〜255） |
| `gfx.clip(x1, y1, x2, y2)` | この後に描く範囲。`gfx.clip()` で元に戻します |
| `gfx.blend(重ね方)` | この後に描くものの重ね方（下の「重ね方・エフェクト・レイヤー」） |
| `gfx.layer(…)`・`gfx.begin_layer(…)`・`gfx.end_layer()` | レイヤー（同じ） |
| `gfx.canvas(…)`・`gfx.begin_canvas(…)`・`gfx.end_canvas()`・`gfx.copy_screen(…)` | キャンバス（下の「キャンバス」） |

`gfx.rect`・`gfx.line`・`gfx.circle` の表にも、`blend`・`effects` を書けます。

### 重ね方・エフェクト・レイヤー

```lua
res.light:draw(640, 360, { blend = "add" })                                       -- 加算で重ねる
res.note:draw(200, 300, { effects = { { "glow", strength = 1.5, radius = 12 } } })  -- 発光
res.title:draw("タイトル", 640, 80, { align = "center", effects = { { "outline", size = 3 }, { "shadow", x = 4, y = 4 } } })
gfx.layer({ effects = { { "shadow", x = 6, y = 6 } }, alpha = 200 }, function()     -- まとめて影を付けて、濃さ 200 で重ねる
	res.panel:draw(640, 360)
	res.font:draw("文字", 600, 340)
end)
```

**重ね方**（`blend`）：画像・文字・図形の描き方の表に `blend = "add"` のように書くか、`gfx.blend("add")` で、この後に描くもの全部の重ね方を決めます（`gfx.blend("normal")` で戻します。要素ごとに `"normal"` から始まります）。濃さ（`alpha`）と一緒に使えます。

| 名前 | 重ね方 |
|---|---|
| `"normal"` | 普通に重ねる（既定） |
| `"add"` | 加算（下の色に足す。光など） |
| `"subtract"` | 減算（下の色から引く） |
| `"multiply"` | 乗算（下の色に掛ける。影・色付けなど） |
| `"screen"` | スクリーン（明るくする） |
| `"lighten"` | 比較（明）：明るいほう |
| `"darken"` | 比較（暗）：暗いほう |
| `"mask"` | 切り抜く：下の絵を、描いたものの形の中だけ残す（外は消える） |
| `"erase"` | 消す：下の絵を、描いたものの形に消す |

`"normal"` 以外は、下の色だけを変えます（レイヤーの中で、透明な所に加算で描いたものは、レイヤーを重ねるときも加算と同じに見えます）。

`"mask"`・`"erase"` は、描いたものの濃さだけを使います（色は何でもかまいません。半透明なら、その分だけ残る・消えます）。レイヤーかキャンバスの中で使ってください（画面に直接描くと、消えた所は黒くなります）。`"mask"` で消えるのは、描く範囲（`gfx.clip`）の中だけです。いくつかの形をまとめて使うときは、`gfx.layer({ blend = "mask" }, 関数)` のように、レイヤーにします。

**エフェクト**（`effects`）：画像・文字・図形の描き方の表に、`{ "名前", 値 = … }` を並べて書きます（16 個まで）。描いたものに書いた順にかけてから、重ねます（`alpha`・`blend` は、エフェクトをかけた後の全体に効きます）。省いた値は既定です。

| 名前 | 値（既定） | 効き方 |
|---|---|---|
| `"blur"` | `radius`（4） | ぼかし（半径 px） |
| `"glow"` | `strength`（1）・`radius`（8）・`threshold`（0）・`color`・`only` | 発光。`threshold`（明るさ 0〜1）より明るい所を `radius` でぼかし、`strength` 倍にして加算します。`color` を書くと光をその色に（明るさは元のまま）、`only = true` なら光だけにします |
| `"shadow"` | `x`（4）・`y`（4）・`radius`（4）・`color`（黒）・`alpha`（128） | 影（形をずらして、ぼかして、下に置く） |
| `"outline"` | `size`（2）・`radius`（0）・`color`（黒）・`alpha`（255） | 縁取り（形の周りを `size` px の太さで塗り、下に置く。`radius` でぼかす） |
| `"color"` | `brightness`（1）・`contrast`（1）・`saturation`（1）・`hue`（0） | 色調補正（明るさ・コントラスト・彩度は 1 で元のまま、2 で 2 倍、0 で黒・灰色・白黒。`hue` は色相を回す角度（度））。この順にかけます |
| `"mono"` | `color`（白）・`strength`（1） | 単色化（明るさに色を掛けた単色にする。`strength`（0〜1）は効かせる割合） |
| `"shader"` | `shader`・`params`・`padding`（0） | カスタムシェーダー（次の節） |

**レイヤー**：いくつかのものにまとめてエフェクトをかけるときは、レイヤーに描きます。

| 関数 | 意味 |
|---|---|
| `gfx.layer([{ effects, blend, alpha },] 関数)` | 関数の中で描いたものを 1 枚にまとめて、エフェクトをかけてから重ねる |
| `gfx.begin_layer([{ effects, blend, alpha }])` … `gfx.end_layer()` | 上と同じ（間に描いたもの）。入れ子にできます（32 まで） |

- レイヤー・エフェクトの画像の大きさは、描いたものの範囲と、エフェクトが広がる分（ぼかしの半径・影のずれなど）だけです。画面の外に描いたものも、エフェクトが届く分は使います（画面の端の影など）。
- 描く範囲（`gfx.clip`）は、レイヤーの中に描くものにも、重ねるときにも効きます（エフェクトも範囲で切れます）。
- `blend` を省くと、`gfx.blend` で決めた重ね方で重ねます。レイヤーの中では、`gfx.blend`・`gfx.bright` などの設定はそのまま続きます（描き方の表に `effects` を書いた画像・文字・図形 1 つは、普通に描いてから、その `blend`・`alpha` で重ねます）。
- `end_layer` を忘れても、要素の `draw` の後に閉じます（途中でエラーになったときも）。
- エフェクトは GPU で処理します。かけるたびに、その範囲を何回か描き直すので、画面全体のような大きな範囲に何十もかけると重くなります（小さな画像なら、200 個にそれぞれ発光と影をかけても、120fps のまま動きました）。

### キャンバス

描いた絵をためておく画像です。画面の代わりにキャンバスに描いて、それを画像と同じように画面に描きます。絵は次のフレームにも残るので、残像のように、前に描いたものに描き足すこともできます。

```lua
M.load = {
	trail   = { canvas = "trail" },                                -- 大きさを書かなければ、画面と同じ大きさ
	gauge   = { canvas = "gauge", width = 300, height = 40 },
	note    = "Image/note.png",
	pattern = "Image/pattern.png",
	shape   = "Image/gauge_shape.png",
}

function M.draw(res)
	-- 残像：前の絵を薄めてから、今の音符を描き足す
	gfx.canvas(res.trail, { fade = 0.05 }, function()
		for type, x, y in notes() do res.note:draw(x, y) end
	end)
	res.trail:draw(640, 360, { alpha = 160 })
	-- 切り抜き：流れる模様を、ゲージの形の中だけに出す
	gfx.canvas(res.gauge, function()
		res.pattern:draw(150 + game.now * 50 % 40, 20)
		res.shape:draw(150, 20, { blend = "mask" })
	end)
	res.gauge:draw(640, 100)
end
```

| 関数 | 意味 |
|---|---|
| `gfx.canvas(キャンバス, [{ keep, fade },] 関数)` | 関数の中で描いたものを、画面の代わりにキャンバスに描く |
| `gfx.begin_canvas(キャンバス [, { keep, fade }])` … `gfx.end_canvas()` | 上と同じ（間に描いたもの） |
| `gfx.copy_screen(キャンバス)` | 今までに画面に描いたものを、キャンバスに写す（大きさが違えば、伸び縮みさせる）。開いているレイヤーの中身は入りません |

| 値 | 意味 |
|---|---|
| （書かない） | 前の絵を消してから描く |
| `keep = true` | 前の絵を残したまま、描き足す |
| `fade = 秒` | 前の絵を、その秒数ごとに半分の濃さになるように薄めてから、描き足す |

- 作るのは `load` で、`{ canvas = "名前", width = 幅, height = 高さ }` と書きます（縦・横とも 4096px まで）。初めは透明です。名前が同じなら、ほかの要素・ほかの画面で書いても、同じ 1 枚です（大きさも同じにしてください）。
- 描くとき・`width`・`height`、`gfx.mesh` の `image`、シェーダーの `images` では、画像と同じに使えます。
- 中では、キャンバスの左上が (0, 0) です。描く設定（`gfx.blend`・`gfx.bright`・`gfx.clip` など）は初めの状態から始まり、終わると元に戻ります。
- 中でも、レイヤー・エフェクト・3D の場面・ほかのキャンバスを使えます。描いている途中のキャンバスを、その中で描くと、描き始める前の絵が出ます（前の絵を少しずらす・広げると、流れる絵になります）。
- `fade` の時間は `game.now` で測るので、FPS が変わっても、録画の書き出しでも、同じ濃さになります。`game.now` が止まっている間（一時停止など）は、実際の時間で薄めます。
- 光の残像は、キャンバスの中では `blend = "lighten"`、キャンバスを画面に描くときは `blend = "add"` にします。中でも `"add"` にすると、同じ所に毎フレーム足されて明るくなりすぎ、FPS によっても変わります。
- その画面だけで使うキャンバスは、画面に入ったときに消えます。ほかの画面でも使うキャンバスは消えないので、前の画面で描いた絵を使えます。録画の書き出しでは、どちらも消えた状態から始まります。
- `end_canvas` を忘れても、要素の `draw` の後に閉じます（途中でエラーになったときも）。
- 描く要素と画面に出す要素を分けると、遊ぶ人が「隠すスキンの要素」で描くほうだけを隠したときに、前の絵が出たままになります。1 つの要素にまとめておくと安心です。
- 画面と同じ大きさ（1280 × 720）のキャンバス 1 枚で、GPU のメモリを約 7MB 使います。

### カスタムシェーダー

エフェクトを HLSL（ピクセルシェーダー）で書けます。見本は `Skins\Default\Shaders\wave.hlsl`（横に波打たせる）です。

1. `tmg_effect.hlsli`（同じフォルダ）を `#include` して、`float4 effect(float2 uv)` を書きます。`uv` はレイヤーの画像の中の位置（左上 (0, 0)・右下 (1, 1)）で、その位置の色を返します。
2. `.hlsl` のまま読めます。ゲームが読むときに、ゲームと一緒に配っている DXC（ゲームのフォルダの `tools\dxc`。DirectX Shader Compiler）で、GPU のドライバに合わせて Vulkan 用（SPIR-V）か Direct3D 12 用（DXIL）に変換します。変換したものは `Cache\Shaders` に残し、`.hlsl`（と、同じフォルダの `.hlsl`・`.hlsli`・`.h`）を書き換えるまで使い回します。変換できないときは、DXC の出したエラー（何行目か）を知らせます。スキンを配るときも `.hlsl` だけでかまいません。
   前もって変換した `<名前>.spv`（Vulkan 用）・`<名前>.dxil`（Direct3D 12 用）を入れておくこともできます（`.hlsl` より新しければ、変換せずにそれを読みます。変換できなかったときにも使います）。変換は `build.ps1`（Linux・macOS は `build.sh`）で、DXC（<https://github.com/microsoft/DirectXShaderCompiler/releases>。展開したフォルダの `bin\x64\dxc.exe`）を使います：
   ```
   pwsh Skins/Default/Shaders/build.ps1 -Dxc C:\dxc\bin\x64\dxc.exe
   ```
3. `load` に `{ shader = "Shaders/wave" }`（拡張子は省く）と書いて読み、`effects` に `{ "shader", shader = res.wave, params = { … }, padding = … }` と書きます。ほかの画像・キャンバスも読むシェーダーには、`images = { res.a, … }`（3 枚まで）で渡します。

```lua
M.load = { wave = { shader = "Shaders/wave" } }

function M.draw(res)
	res.bg:draw(640, 360, { effects = { { "shader", shader = res.wave, params = { 8, 60, 1 }, padding = 8 } } })
end
```

シェーダーの中で使えるもの（`tmg_effect.hlsli`）：

| 名前 | 意味 |
|---|---|
| `Source(uv)` | 元の画像の色（画像の外は透明） |
| `Size`・`TexelSize` | 画像の大きさ（px）と、1 px が uv でいくつか |
| `Origin`・`ScreenPosition(uv)` | 画像の左上の、画面での位置（px）・`uv` の画面での位置（キャンバスの中では、キャンバスの中の位置） |
| `Time` | 時刻（秒。`game.now` と同じなので、録画の書き出しでも同じ絵になります） |
| `Image1(uv)`・`Image2(uv)`・`Image3(uv)` | `images` に書いた 1〜3 枚目の画像・キャンバスの色（画像の外・書いていないものは透明。コマに分けた画像は、初めのコマ） |
| `ImageSize(1)`〜`ImageSize(3)` | その大きさ（px。書いていなければ 0） |
| `Param(0)`〜`Param(63)` | `params` に書いた値（64 個まで。1 番目が `Param(0)`。書いていないものは 0。WebAssembly の要素からは 16 個まで） |

- 色は、透明度を掛けた形（premultiplied。半透明の赤なら (0.5, 0, 0, 0.5)）で受け取り、同じ形で返します。
- 画像の大きさは、描いたものの範囲だけです（使い回すために、右と下に 31px までの透明な余りが付くことがあります）。絵が外へ広がるシェーダー（ずらす・ぼかすなど）は、広がる幅を `padding`（px）に書きます。
- `images` を書くと、余りは付かず、`uv` の 0〜1 が描いたものの範囲ちょうどになります。同じ大きさの 2 枚を切り替えるときなどは、`lerp(Source(uv), Image1(uv), Param(0))` のように、同じ `uv` で読めます。
- 読めない（ファイルが無い・壊れている）ときは、読み込んだときに知らせて、エフェクトをかけずに描きます。`res.wave.valid` で読めたかどうかが分かります。
- 読めるのは、エフェクトをかける画像と、`images` に書いたものだけです。後ろの画面を読むときは、`gfx.copy_screen` で画面をキャンバスに写して、それを渡します。画面と同じ大きさのキャンバスなら、`Image1(ScreenPosition(uv) / ImageSize(1))` が、画面の同じ位置の色です。

後ろの画面を、円の中だけ揺らす例：

```hlsl
// Shaders/ripple.hlsl：images の 1 枚目（画面を写したキャンバス）を、横に揺らして読む。params：1 揺れ幅（px）
#include "tmg_effect.hlsli"

float4 effect(float2 uv) {
	const float2 p = ScreenPosition(uv);
	const float shift = sin(p.y / 12.0 + Time * 6.0) * Param(0);
	return Image1((p + float2(shift, 0.0)) / ImageSize(1)) * Source(uv).a; // （描いたものの形の中だけに出す）
}
```

```lua
M.load = { screen = { canvas = "screen" }, ripple = { shader = "Shaders/ripple" } }

function M.draw(res)
	gfx.copy_screen(res.screen)
	gfx.circle(640, 360, 200, 0xFFFFFF, { effects = { { "shader", shader = res.ripple, images = { res.screen }, params = { 8 } } } })
end
```

### 3D（メッシュ・3D の場面・モデル）

三角形を並べた形（メッシュ）と、3D のモデル（glTF・FBX）を描けます。3D の場面の中で描くと、カメラから見た絵になり、奥行きで前後が決まります。

```lua
M.load = {
	robot = { model = "Models/robot.glb" },               -- 3D のモデル
}

local CUBE = { … }          -- 立方体の頂点（xyz）
local CUBE_INDICES = { … }  -- 三角形ごとの頂点の番号

function M.draw(res)
	-- 三角形（頂点ごとの色。3D の場面の外なら、x・y がそのまま画面の位置）
	gfx.mesh{ xy = { 100, 100, 400, 130, 220, 380 }, colors = { 0xFF0000, 0x00FF00, 0x0000FF } }
	-- 3D の場面：光を当てて、回る立方体と歩くモデルを描く
	gfx.scene_3d({ light = true }, function()
		gfx.mesh{ xyz = CUBE, indices = CUBE_INDICES, color = 0x4080FF, cull = "back",
			x = 640, y = 360, scale = 100, rx = game.now * 30, ry = game.now * 45 }
		res.robot:draw(1000, 600, { scale = 200, animation = "Walk", time = game.now })
	end)
end
```

**座標**：画面と同じく x が右・y が下（px）で、z が奥（画面の向こうが正）です。角度は度で、`rz` の正が画面の時計回り、`rx` の正が上を手前へ、`ry` の正が右を手前へ倒す向きです。動かすときは、大きさ → 回転（x の軸 → y → z）→ 位置 の順です。

**メッシュ**（`gfx.mesh{ … }`）：

| 値 | 意味 |
|---|---|
| `xy`・`xyz` | 頂点の位置（`{ x1, y1, x2, y2, … }` か `{ x1, y1, z1, … }`。どちらか 1 つ） |
| `indices` | 三角形ごとに頂点の番号を 3 つ（1 から）。省くと、頂点を 3 つずつ三角形にする |
| `uv` | 頂点ごとの、`image` の中の位置（`{ u1, v1, … }`。左上 0, 0・右下 1, 1） |
| `colors`・`alphas`・`color` | 頂点ごとの色（0xRRGGBB）・濃さ（0〜255）。`colors` が無ければ、全部 `color`（白） |
| `normals` | 頂点ごとの法線（面の表の向き。`{ x1, y1, z1, … }`）。光の当たり方に使う。省くと、`xyz` のメッシュは面の向きから作る |
| `image`・`frame`・`repeat` | 貼る画像・コマ。`repeat = true` なら、uv が 0〜1 の外では画像を繰り返す |
| `x`・`y`・`z`・`rx`・`ry`・`rz`・`scale`（`scale_x`・`scale_y`・`scale_z`） | 全体の位置・回転・大きさ |
| `cull` | `"none"`（既定。両面を描く）・`"back"`（裏を描かない）・`"front"`（表を描かない）。表は、画面で頂点が反時計回りに並ぶ面 |
| `depth`・`depth_write` | 奥行きで前後を決めるか・奥行きを残すか（後に描くものを隠すか）。既定はどちらも `true` |
| `lit` | 場面の光を当てるか（既定 `true`） |
| `shader`・`params` | 頂点シェーダー（次の節）と、渡す値 |
| `alpha`・`blend`・`effects` | 画像などと同じ |

**3D の場面**（`gfx.scene_3d([{ … },] 関数)`、または `gfx.begin_3d([{ … }])` … `gfx.end_3d()`）：中で描いたメッシュ・モデルを、カメラから見た絵にします。縁は滑らかにします（MSAA）。場面は 1 枚のレイヤーなので、`effects`・`blend`・`alpha` も書けます。

| 値 | 意味（既定） |
|---|---|
| `x`・`y`・`z` | カメラの位置（画面の真ん中の手前。z = 0 の面が、画面と同じ大きさに見える距離） |
| `look_x`・`look_y`・`look_z` | 見る点（画面の真ん中の z = 0） |
| `fov` | 縦の画角（45 度） |
| `near`・`far` | 描く奥行きの範囲（カメラから 10〜100000） |
| `roll` | カメラを傾ける角度（0 度） |
| `ortho` | `true` なら遠近感なし（z = 0 の面が画面と同じ大きさ） |
| `light` | `true` か `{ x, y, z, color, ambient }` で光を当てる（書かなければ当てない）。`x`・`y`・`z` は光の進む向き（1, 1, 2：右下の奥へ）、`color` は光の色（白）、`ambient` は光の当たらない面の明るさ（0.5） |
| `effects`・`blend`・`alpha` | レイヤーと同じ |

- 光は、面の向きと光の向きから明るさを決めるだけです（影は落ちません）。
- 場面の中でレイヤー（`gfx.layer` など）を開くと、それも同じカメラの 3D の場面になります（場面の一部だけにエフェクトをかけられます）。レイヤーの中と外では奥行きを比べず、描いた順に重なります。
- 画像・文字・図形は、場面の中でもカメラを使わず、画面の位置にそのまま、描いた順に重なります。
- 場面の外で描いたメッシュ・モデルは、それぞれが遠近感の無い場面 1 つになります（そのものの中では奥行きで前後を決め、縁を滑らかにします。光は当たりません）。

**3D のモデル**：`load` に `{ model = "Models/robot.glb" }` と書いて読み、`res.robot:draw(x, y, { … })` で描きます。

- 読めるのは glTF 2.0（`.glb`・`.gltf`。glTF でできている `.vrm` も）と FBX（`.fbx`。バイナリ・テキストのどちらも）です。メッシュ・材質（色・画像・透明・両面・光を受けない）・ボーンとウェイト（スキン）・アニメーション（位置・回転・大きさ）を読みます。モーフ（シェイプキー）・カメラ・ライトは読みません。
- モデルの長さ 1 が 1 px です（glTF はふつう 1 が 1m なので、人なら `scale = 200` くらい）。モデルの上（glTF の y）が画面の上、正面（glTF の z）が手前です。`(x, y)` にはモデルの原点（人ならふつう足もと）が来ます。
- FBX は、読むときに glTF と同じ向き・長さ（上が y・1 が 1m）に直します。ファイルの単位が cm でも、glTF と同じ `scale` で同じ大きさになります。FBX には決まりが無いところは、次のように読みます：
  - 材質は両面を描きます。色に画像がつないであれば、色の値は使わず画像を使います（色の係数は掛けます）。頂点の色は使いません。
  - 不透明度が 1 より小さければ半透明です。画像に透明なところがあれば、濃さが 0 と 255 だけなら切り抜き、間の濃さがあれば半透明にします。
  - 画像は、FBX に埋め込まれたものか、FBX のファイルからの相対の場所（無ければ、FBX と同じフォルダの同じ名前）のファイルを読みます。
  - アニメーション（FBX の「テイク」）は、1 秒に 30 回の姿勢に直して、その間をなめらかにつなぎます。
- 不透明な材質を先に、半透明の材質を後に描きます。

| 描き方の値 | 意味 |
|---|---|
| `z`・`rx`・`ry`・`rz`・`scale`（`scale_x`・…） | メッシュと同じ |
| `animation`・`time`・`loop` | アニメーション（名前か番号（1 から））の、`time` 秒の姿勢にする。`loop = false` なら、長さを超えたら終わりで止める（既定は初めに戻る） |
| `pose` | ボーン（ノード）の向き・位置を変える（`{ Head = { rx = 10 }, LeftArm = { rz = -30 } }`。値は `rx`・`ry`・`rz`（度）・`x`・`y`・`z`（モデルの長さ）・`scale`）。アニメーションの後に、そのボーンの向きで掛けます |
| `shader`・`params` | 頂点シェーダー（次の節） |
| `lit`・`alpha`・`blend`・`effects` | メッシュと同じ |

- `res.robot.animations`・`res.robot.bones` はアニメーション・ボーンの名前の並び、`res.robot:length("Walk")` はアニメーションの長さ（秒。省くと 1 つ目）、`res.robot.valid` は読めたかどうかです。
- 読めないときは、読み込んだときに知らせて、描いても何も出ません。
- ボーンで動かす計算（スキニング）は、描くたびに CPU でします。頂点が何万もあるモデルをいくつも描くと重くなります。

### 頂点シェーダー

メッシュ・モデルの頂点の位置や色を、HLSL（頂点シェーダー）で動かせます（旗のように波打たせる・ねじるなど）。見本は `Skins\Default\Shaders\mesh_wave.hlsl`（奥へ波打たせる）です。

1. `tmg_mesh.hlsli`（`Shaders` フォルダ）を `#include` して、`TmgOutput vertex(TmgVertex v)` を書きます。`TmgDefault(v)` が組み込みのものと同じ変換（頂点を画面に写して、光を当てる）なので、`v` を変えてから `TmgDefault(v)` を返すのがいちばん簡単です。
2. 読み方・変換は、カスタムシェーダーと同じです（`.hlsl` のまま読めます。`build.ps1`・`build.sh` は、`tmg_mesh.hlsli` を `#include` したものを頂点シェーダーとして変換します）。
3. `load` に `{ vertex_shader = "Shaders/mesh_wave" }` と書いて読み、`gfx.mesh`・`モデル:draw` の `shader` に渡します。`params` の値は `Param(0)` から読めます。

```hlsl
#include "tmg_mesh.hlsli"

// 奥へ波打たせる。Param(0): 振れ幅 (px)、Param(1): 波の長さ (px)
TmgOutput vertex(TmgVertex v) {
	float3 p = TmgToScreen(v.position); // (画面の空間 (px) で動かす)
	p.z += sin(p.x / Param(1) * 6.2831853 - Time * 4.0) * Param(0);
	TmgOutput o;
	o.position = TmgProject(p);
	o.uv = v.uv;
	o.color = TmgShade(v.color, TmgNormal(v.normal));
	return o;
}
```

シェーダーの中で使えるもの（`tmg_mesh.hlsli`）：

| 名前 | 意味 |
|---|---|
| `v.position`・`v.uv`・`v.color`・`v.normal` | 頂点の位置（メッシュの座標。モデルならモデルの長さ）・画像の中の位置・色と濃さ（0〜1）・法線 |
| `TmgToScreen(位置)` | 頂点の位置 → 画面の空間（px。`x`・`rz`・`scale` などを掛ける） |
| `TmgProject(画面の位置)` | 画面の空間 → 返す `position`（カメラで写す） |
| `TmgNormal(法線)` | 法線を画面の空間へ（長さ 1） |
| `TmgShade(色, 画面の空間の法線)` | 色に明るさ（`gfx.bright`）・濃さ（`alpha`）・光を掛ける |
| `TmgDefault(v)` | 組み込みのものと同じ変換 |
| `Model`・`View`・`Projection`・`ModelViewProjection`・`NormalMatrix` | 変換の行列（`mul(行列, float4(位置, 1.0))`） |
| `Time`・`Param(0)`〜`Param(63)` | 時刻（秒。`game.now` と同じ）・`params` の値 |
| `TargetSize`・`Ortho` | 描く先の大きさ（px）・遠近感の無いカメラなら 1 |

- 頂点シェーダーで動かした先は本体には分からないので、頂点シェーダーを使うメッシュ・モデルは、描く先（画面かレイヤー）の全体に描くものとして扱います（エフェクトをかけると、画面全体の大きさの画像になります）。
- 色は、組み込みのピクセルシェーダーが画像の色に掛け、`gfx.add_color` の色を足します。
- 読めない（ファイルが無い・変換できない）ときは、読み込んだときに知らせて、組み込みのもので描きます。`res.wave.valid` で読めたかどうかが分かります。

### 音

`load` に `{ sound = "Sound/cheer.ogg", voices = 2 }` と書いて読み、`res.cheer:play()` で鳴らします。どの画面でも、`start`・`hit`・`update`・`draw` のどこからでも鳴らせます。

```lua
M.load = {
	cheer = { sound = "Sound/cheer.ogg", voices = 2 },  -- 同時に 2 つまで重ねて鳴らせる
	hum   = { sound = "Sound/hum.ogg" },
}
function M.start(res) res.hum:play{ volume = 0.3, loop = true } end  -- くり返して鳴らし続ける
function M.hit(res, hit)
	if game.combo % 100 == 0 then res.cheer:play() end
end
```

| 書き方 | 意味 |
|---|---|
| `音:play{ volume = 0.5, speed = 1.5, loop = true }` | 初めから鳴らします。表は省けます。`volume` は 0〜1（既定 1）、`speed` は速さの倍率（音の高さも変わる。既定 1）、`loop` は終わったら初めに戻ってくり返す（既定 false） |
| `音:stop()` | その音で鳴っているものを全部止めます |
| `音.playing` | 鳴っているか |
| `音.length` | 長さ（秒。`speed` が 1 のとき） |
| `音.valid` | 読めたか |

- 読める形式は `.wav`・`.ogg`・`.mp3`・`.flac` です。
- 音量は、設定の効果音の音量（SEVolume）に `volume` を掛けたものです。`.tmg` の `#CHANGESEVOL` は打音だけのもので、この音には効きません。
- 再生速度（SongPlaySpeed）には合わせません。合わせたいときは `speed = game.play_speed` のように渡します。
- `voices` は同時に鳴らせる数です（既定 1・32 まで）。鳴っている数が `voices` に届いているときに `play` すると、いちばん古いものを止めて鳴らします。`voices` が 1 なら、鳴らすたびに初めからになります。
- 画面が変わっても止まりません（くり返す音は、`stop` を呼ぶまで鳴り続けます）。同じ音（同じパス・同じ `voices`）は、ほかの画面の要素で読んでも同じものなので、次の画面の要素の `start` などで止められます。スキンを読み直す（F6・設定を変える）と、すべて止まります。
- 録画を書き出すときは、動画の音声に入ります（`playing` も、動画の時間で決まります）。

### 音符（演奏画面）

```lua
gfx.notes(res.note, { barline = 0xFFFFFF, branch_barline = 0xFFFF00 })
```

このフレームに描く音符と小節線を、全部描きます（数が多いので、本体がまとめて描きます）。並べ方・大きさ・向き・色は譜面が決めます。
音符の大きさは skinconfig.json の `Note`、小節線の太さと長さは `Barline` です。
`gfx.clip`・`gfx.bright`・`gfx.blend` などの描く設定は、`gfx.notes` には効きません（初めの状態に戻して描きます）。音符を範囲で切る・エフェクトを掛けるときは、レイヤーの中で描いてください。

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

`Skins\Default\Elements\senotes.lua` が、名前をレーンの下に出す見本です（画像 `senote.png` のコマが、この番号の順。9 は連打の線。C++ 版は `Skins\Default\Wasm\senotes.cpp`）。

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

### キーボードとマウス

| 関数 | 意味 |
|---|---|
| `key_down("名前")` | そのキーを押している間 true |
| `key_pressed("名前")` | 押したフレームだけ true（押したままでも 1 回だけ） |
| `key_released("名前")` | 離したフレームだけ true |
| `mouse_down("left")`・`mouse_pressed(…)`・`mouse_released(…)` | マウスのボタンについて、同じもの。`"left"`・`"right"`・`"middle"`（位置は `game.mouse_x`・`mouse_y`） |
| `set_mouse(x, y)` | マウスを画面の (x, y) へ動かします（座標は `game.mouse_x`・`mouse_y` と同じ。画面の外は端に）。動かしたら true。ゲームのウィンドウが前に無い（ほかのアプリ・譜面エディターを使っている）・しまってある・録画を書き出しているときは、動かさずに false。毎フレーム呼ぶと、遊ぶ人がマウスを動かせなくなります |
| `hide_cursor()` | そのフレームの間、マウスのカーソルを隠します。`draw` の中で毎フレーム呼びます |

キーの名前は、設定画面のキーの表示や `/Shortcut` と同じです（大文字・小文字は区別しません）。無い名前を書くとエラーになります。

| キー | 名前 |
|---|---|
| 文字・数字・ファンクション | `A`〜`Z`・`0`〜`9`・`F1`〜`F12` |
| よく使うもの | `Space`・`Enter`・`Tab`・`BackSpace`・`Esc`・`Up`・`Down`・`Left`・`Right`・`Insert`・`Delete`・`Home`・`End`・`PageUp`・`PageDown` |
| 一緒に押すもの（左・右は別） | `LShift`・`RShift`・`LCtrl`・`RCtrl`・`LAlt`・`RAlt`・`LWin`・`RWin`・`Apps` |
| 記号 | `Minus`・`Caret`・`Yen`・`At`・`LBracket`・`RBracket`・`Semicolon`・`Colon`・`Comma`・`Period`・`Slash`・`Backslash` |
| テンキー | `Num0`〜`Num9`・`NumAdd`・`NumSubtract`・`NumMultiply`・`NumDivide`・`NumDecimal`・`NumEnter`・`NumLock` |
| そのほか | `Convert`・`NoConvert`・`Kana`・`Kanji`・`CapsLock`・`PrintScreen`・`ScrollLock`・`Pause` |

（この表に無いキーは、設定画面でキーを割り当てると `#13` のような番号で出ます。その番号を `key_down("#13")` のように書きます。）

- 分かるのは、押したかどうかだけです。スキンが使っても、ゲームはそのキーでいつもどおり動きます（`F` を使うと、音符も叩きます）。
- 太鼓を叩いた動きには、キーではなく `game.since_don_left` などや `hit` を使ってください。叩くキーは遊ぶ人が変えられます。オート演奏では、キーは押したことになりません。
- 「押した」「離した」は、`update` と `draw` のどちらで見ても同じです。画面に入る前から押していたキーは、押したことにはなりません（押している間 `key_down` は true です）。
- ゲームが受け取らなかった分は入りません：コマンド（`/`）の文字を打っている間のキー、画面の下の知らせのクリック、読み込み画面に入った直後（0.15 秒）に押した分など。
- 演奏中に押したキーとマウスのボタンは、演奏データにも残します。録画の書き出しでは、演奏したときと同じ時刻に押したことになります（書き出し中に本物のキーを押しても、動画には入りません。オート演奏・`/Record ignore` の録画と、前の版の演奏データでは、何も押していないことになります）。
- 次のときは、`hide_cursor` を呼んでもカーソルを出したままにします：ゲームのウィンドウが前に無い・譜面エディターの上にある・譜面制作モードで止めている・録画を書き出している。一時停止しているときは、`Pause` の要素が呼んだときだけ隠します。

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
| `fps`・`screen_width`・`screen_height`・`mouse_x`・`mouse_y` | FPS・画面の大きさ・マウスの位置（演奏画面では、演奏データにも残します。録画の書き出しでは、演奏したときのその時刻の位置になります） |
| `skin_name`・`language`・`autoplay` | スキンの名前・言語（`"ja"` など）・オート演奏か |
| `lane_x`・`lane_y`・`lane_width`・`lane_height`・`note_width`・`note_height` | skinconfig.json の `Lane`・`Note` |

### 演奏画面・結果画面

| 名前 | 意味 |
|---|---|
| `title`・`subtitle`・`title_visible`・`subtitle_visible` | 曲名・サブタイトルと、表示する設定か |
| `course`・`course_name`・`level` | コース（0〜4）・名前（`"easy"`・`"normal"`・`"hard"`・`"oni"`・`"edit"`）・★の数（選曲画面から始めたときだけ） |
| `chart_type`・`environment`・`scroll_type` | `"tja"`・`"tmg"` / 演奏環境（`"default"`・`"taikojiro"`・`"taikodaijiro"`・`"tjaplayer"`・`"opentaiko"`） / `"normal"`・`"bmscroll"`・`"hbscroll"` |
| `play_speed`・`note_total` | 再生速度・音符の数（魂ゲージの計算に使う数） |
| `time` | 曲の中の時刻（秒。曲の前の空白を除く） |
| `bpm`・`hispeed` | 今の BPM・HISPEED |
| `bar`・`bar_count`・`bar_progress` | 今の小節・小節の数・小節の中の割合（0〜1） |
| `gogo`・`lyric`・`paused` | ゴーゴー中か・今の歌詞・譜面制作モードで止めているか |
| `branch`・`branch_from`・`branch_to`・`branch_progress` | 今の分岐（`"none"`・`"normal"`・`"expert"`・`"master"`）・切り替えの動きの元と先・進み具合（0〜1。動いていなければ 3 つとも nil）。太鼓さん大次郎の環境では、0.2 秒以内に往復して戻った段が隠れている間も `branch` は `"none"`（`branch_from` があれば、その段はまだ抜けていく途中） |
| `level_hold` | LEVELHOLD 中か |
| `judge_x`・`judge_y` | 判定枠の位置 |
| `score`・`good`・`ok`・`bad`・`roll`・`combo`・`max_combo`・`rate` | 成績 |
| `soul`・`soul_max`・`soul_rate` | 魂ゲージ（`soul_rate` は 0〜1。0.8 を越えるとクリア） |
| `roll_count`・`roll_kind`・`rolling`・`balloon_remaining` | 叩いている（最後に叩いた）連打・風船：そのノーツを叩いた数・種類（`"roll"`・`"big_roll"`・`"balloon"`・`"kusudama"`。まだ叩いていなければ nil）・まだ続いているか・風船とくす玉の残りの打数（連打なら nil） |
| `branch_good`・`branch_ok`・`branch_bad`・`branch_roll`・`branch_score`・`branch_rate` | 分岐の判定に使う成績（太鼓さん大次郎の環境の `branch_score` は、画面に出ている総得点） |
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

### 一時停止の画面で、後ろの演奏画面をぼかす

`Pause` の `elems` の最初に並べます。一時停止したときの画面を 1 回だけキャンバスに写して、ぼかして出します。

```lua
local M = {}

M.load = { back = { canvas = "pause_back" } }

local copied = false

function M.start() copied = false end

function M.draw(res)
	if not copied then
		gfx.copy_screen(res.back)
		copied = true
	end
	res.back:draw(640, 360, { effects = { { "blur", radius = 10 } } })
end

return M
```

### マウスのカーソルを自分で描く

ほかの絵の上に出るように、その画面の `elems` の最後に並べます（どの画面でも出すなら、それぞれの画面に）。

```lua
local M = {}

function M.draw()
	hide_cursor()
	local x, y = game.mouse_x, game.mouse_y
	local radius = mouse_down("left") and 9 or 13
	gfx.circle(x, y, radius, 0xFFD040)
	gfx.circle(x, y, radius, 0x303030, { fill = false, thickness = 3 })
end

return M
```

### 押しているキーを出す（Tab で出す・しまう）

録画の書き出しでも、演奏したときに押したとおりに光ります。

```lua
local M = {}
local keys = { "D", "F", "J", "K" }
local visible = true

function M.update()
	if key_pressed("Tab") then visible = not visible end
end

function M.draw()
	if not visible then return end
	for i, name in ipairs(keys) do
		local x = 20 + (i - 1) * 50
		gfx.rect(x, 660, x + 44, 704, key_down(name) and 0xFF5050 or 0x404040)
		gfx.text(name, x + 18, 674)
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

---

## 8. WebAssembly（C++ など）で書く

要素は、Lua のほかに WebAssembly（`….wasm`）でも書けます。`elems` に `"Elements/flying_notes.wasm"` のように並べます（Lua の要素と混ぜてよい）。

- **好きな言語で書ける**：C++・C・Rust・Zig など、WebAssembly にできる言語なら書けます。Default スキンに C++ 用のヘッダー `Skins\Default\Wasm\tmg_skin.h` と、C++ で書いた要素（`senotes.cpp`・`hit_back.cpp`・`hit_front.cpp`・`flying_notes.cpp`・`soul_explosion.cpp`）を入れてあり、`elems` ではビルドしたもの（`Elements/senotes.wasm` など）を使っています。同じ動きの Lua 版（`Elements/senotes.lua` など）も残してあるので、C++ をビルドせずに書き換えたいときは、`elems` の `Elements/senotes.wasm` を `Elements/senotes.lua` に戻して、Lua のほうを書き換えてください。
- **速い**：読むときに機械語にして動かすので、計算は Lua よりずっと速くなります（Windows で、100 万回のくり返しが 0.8ms（Lua は 15ms）、`sin`・`cos` 10 万回ずつが 1.7ms（Lua は 5.5ms））。本体の関数を呼ぶ手間は Lua と同じくらい（1 回 約 30ns）で、描く処理そのもの（画像を描く・音符を描く）は本体なので、絵を描くのが主な要素では差は小さくなります（このスキンの C++ の 5 つの要素は、Lua 版の 0.4〜0.8 倍の時間。それでも、音符がとても多い譜面で、スキン全体が 1 フレーム 0.59ms → 0.50ms ほど）。計算の多い要素に向いています。
- **安全**：人からもらったスキンでも、`.wasm` から使えるのは本体の関数だけです（ファイル・ネットワーク・OS のものは使えません）。メモリは要素ごとに 128MB まで、1 回の呼び出しは 0.2 秒まで（読み込みは 2 秒）で、終わらないループは自動で止めてエラーにします。範囲の外を読む・0 で割るなどの間違いも、その関数だけを止めます。

### C++ で書いてビルドする

WASI SDK（<https://github.com/WebAssembly/wasi-sdk/releases>。clang++ と C++ の標準ライブラリが入っています）を展開して、`Skins\Default\Wasm\build.ps1`（Linux・macOS は `build.sh`）を動かすと、`Elements\<名前>.wasm` ができます：

```
pwsh Skins/Default/Wasm/build.ps1 -WasiSdk C:\wasi-sdk
```

WASI SDK の入れ方・ビルドのしかた・うまくいかないときは、`Skins\Default\Wasm\README.md` に書いてあります。

自分で clang++ を呼ぶときは、次のようにします（`-mexec-model=reactor` は要ります。読むときに本体が `_initialize` を呼び、C++ のグローバル変数を初期化します）：

```
clang++ --target=wasm32-wasip1 -mexec-model=reactor -std=c++20 -O2 -fno-exceptions -fno-rtti -Wl,--strip-all -o judge_count.wasm judge_count.cpp
```

1 章の `judge_count.lua` と同じものを C++ で書くと、次のようになります：

```cpp
#include "tmg_skin.h"

namespace {
tmg::Image number;
}

// 何を読むか (Lua の load。画像・フォントはここで読む)
TMG_EXPORT_LOAD() { number = tmg::load_image("Image/Playing/number.png", 10); }

// どう描くか
TMG_EXPORT_DRAW() {
	static const tmg::Value good("good"), ok("ok"), bad("bad"); // (名前は 1 回だけ探す)
	number.number(good.number(), 300, 420);
	number.number(ok.number(), 300, 460);
	number.number(bad.number(), 300, 500);
}
```

### 本体が呼ぶ関数

Lua の表の関数の代わりに、次のマクロで書きます（どれも省けます）。

| マクロ | Lua | いつ呼ばれるか |
|---|---|---|
| `TMG_EXPORT_LOAD()` | `load` | スキンを読むとき。画像・フォントはここで読む |
| `TMG_EXPORT_START()` | `start` | その画面に入ったとき |
| `TMG_EXPORT_HIT(judge, type, score, time)` | `hit` | 音符を叩いたとき。`judge` は `tmg::Good`・`Ok`・`Bad`・`Roll`、`type` は音符の種類の文字（`'1'` など） |
| `TMG_EXPORT_UPDATE(delta)` | `update` | 毎フレーム、描く前に |
| `TMG_EXPORT_DRAW()` | `draw` | 毎フレーム、その要素を描くとき |

### 使える関数（`tmg_skin.h`）

| C++ | Lua |
|---|---|
| `tmg::load_image(パス, dx, dy, 幅, 高さ)` → `tmg::Image` | `load` の `{ image = …, dx = …, … }` |
| `tmg::load_font(ファイル, 名前, 大きさ, thick, edge, space)` → `tmg::Font` | `load` の `{ font = …, name = …, … }` |
| `tmg::load_shader(パス)` → `tmg::Shader` | `load` の `{ shader = … }` |
| `tmg::load_canvas(名前, 幅, 高さ)` → `tmg::Canvas`（`tmg::Image` と同じに使える） | `load` の `{ canvas = …, width = …, height = … }` |
| `image.draw(x, y, コマ)`・`image.draw(x, y, tmg::DrawParams{…})` | `画像:draw(x, y, コマか描き方の表)` |
| `image.number(値, x, y, tmg::NumberParams{…})` | `画像:number(…)` |
| `image.draw_notes(小節線の色, 分岐の小節線の色)` | `gfx.notes(画像, { barline = … })` |
| `image.width()`・`height()`・`frames()`・`valid()`（読めたか。`tmg::Shader`・`tmg::VertexShader` にもある） | `画像.width`・`height`・`frames` |
| `font.draw(文, x, y, 色, 縁の色, そろえ, 濃さ)`・`font.width(文)`・`font.size()` | `フォント:draw(…)`・`width`・`size` |
| `tmg::text`・`rect`・`line`・`circle`・`bright`・`add_color`・`clip`・`clip_reset` | `gfx.text` など |
| `tmg::blend(tmg::BlendAdd)` | `gfx.blend("add")` |
| `{ tmg::Layer layer({ tmg::glow(1.5, 12), tmg::shadow() }, tmg::BlendAdd, 200); … }` | `gfx.layer({ effects = …, blend = "add", alpha = 200 }, 関数)` |
| `{ tmg::DrawTo to(canvas, 残すか, 薄める秒数); … }`・`tmg::copy_screen(canvas)` | `gfx.canvas(キャンバス, { keep = …, fade = … }, 関数)`・`gfx.copy_screen(キャンバス)` |
| `tmg::blur(半径)`・`glow(強さ, 半径, しきい値, 色, only)`・`shadow(x, y, 半径, 色, 濃さ)`・`outline(太さ, 半径, 色, 濃さ)`・`color_adjust(明るさ, コントラスト, 彩度, 色相)`・`mono(色, 強さ)`・`shader_effect(シェーダー, { 値… }, padding, { 画像… })` | `effects` の `{ "blur", … }` など |
| `tmg::load_vertex_shader(パス)` → `tmg::VertexShader`・`tmg::load_model(パス)` → `tmg::Model` | `load` の `{ vertex_shader = … }`・`{ model = … }` |
| `tmg::load_sound(パス, 同時に鳴らせる数)` → `tmg::Sound` | `load` の `{ sound = …, voices = … }` |
| `sound.play(音量, 速さ, くり返すか)`・`stop()`・`playing()`・`length()`・`valid()` | `音:play{ volume = …, speed = …, loop = … }`・`stop`・`playing`・`length`・`valid` |
| `tmg::mesh(mesh)`（`tmg::Mesh mesh; mesh.positions = xy; mesh.vertex_count = 3; …`） | `gfx.mesh{ … }` |
| `{ tmg::Camera camera; camera.light = 1; tmg::Scene3D scene(camera, { エフェクト… }, 重ね方, 濃さ); … }` | `gfx.scene_3d({ light = true, … }, 関数)` |
| `model.draw(x, y, tmg::ModelParams{…})`・`model.animation("Walk")`・`model.node("Head")`・`model.length(番号)`・`animation_count()`・`animation_name(i)`・`bone_count()`・`bone_name(i)`・`valid()` | `モデル:draw(x, y, { … })`・`animations`・`bones`・`length`・`valid` |
| `for (const tmg::Note& note : tmg::notes(x1, y1, x2, y2))` | `for type, x, y, … in notes(…)` |
| `tmg::box(番号, info)`・`tmg::box_text(番号, 0 題名・1 副題・2 説明)` | `for box in boxes() do` |
| `tmg::clickable(x1, y1, x2, y2, tmg::ClickBox, 値)` | `clickable(…)` |
| `tmg::Value("combo").number()`・`.boolean()`・`.string()`・`.field("oni")`・`.item(0)` | `game.combo` など |
| `tmg::Setting("color").string()`・`.is("2p")` | `settings.color`・`settings.color == "2p"` |
| `tmg::now()`・`tmg::ease(割合, tmg::Out, tmg::Quad)`・`tmg::random()`・`tmg::print(文)` | `game.now`・`ease`・`math.random`・`print` |
| `tmg::key_down("F")`・`key_pressed("F")`・`key_released("F")` | `key_down("F")` など |
| `tmg::mouse_down(tmg::MouseLeft)`・`mouse_pressed(…)`・`mouse_released(…)`（`tmg::MouseRight`・`MouseMiddle`） | `mouse_down("left")` など |
| `tmg::set_mouse(x, y)`・`tmg::hide_cursor()` | `set_mouse(x, y)`・`hide_cursor()` |

- 本体の値の名前は Lua の `game.…` と同じです（5 章）。読めない画面では `kind()` が `tmg::Value::Nil`、`number()` は既定値（0）です。
- 色は `tmg::rgb(r, g, b)`、省くときは -1（白・黒など、その関数の既定の色）です。
- 描き方の表の `blend`・`effects`（1 つの画像・文字・図形だけにかけるもの）は、C++ では、その描画を `tmg::blend` で挟むか、`tmg::Layer` で囲みます（`{ tmg::Layer layer({ tmg::glow() }); image.draw(x, y); }`。`tmg::Layer` は壊れるときに閉じます）。エフェクトの値の `tmg::kNone`・-1 は既定です。
- 3D（`tmg::Mesh`・`tmg::ModelParams`・`tmg::Camera`）の値は Lua と同じ意味です。番号（`indices`・アニメーション・ノード）は 0 から数えます（Lua は 1 から）。`Mesh` の並び（`positions`・`uv`・`normals`・`colors`・`alphas`・`indices`）は `tmg::mesh` を呼んでいる間だけ読みます（nullptr は無し）。`repeat`・`depth = false`・`depth_write = false`・`lit = false`・`loop = false` は、`flags` に `tmg::FlagRepeat`・`FlagNoDepth`・`FlagNoDepthWrite`・`FlagUnlit`・`FlagNoLoop` を `|` でつないで書きます。`pose` は `tmg::Pose`（`node` に `model.node("名前")`）の並びを `poses`・`pose_count` に。モデル・メッシュに 1 つだけエフェクトをかけるときは `tmg::Layer` で囲みます。
- `.wasm` の要素どうしは、変数を共有できません（Lua の `require` の代わりはありません）。共通の処理は、ヘッダー（見本の `hits.h`・`layout.h`）にして、それぞれに入れます。
- WASI（C・C++・Rust などの標準ライブラリが使う OS の関数）は、害の無いものだけを本体が用意します：`printf`・`std::cout` など標準出力に書いたものは `Skin.log` へ、時計（`time()` など）は本体の時計（`tmg::now()` と同じ。録画でも同じ絵になる）、乱数は `tmg::random()` と同じ並び。ファイルは開けません（`fopen` などを使うと読めず、`Skin.log` に「本体に無いもの」と出ます）。
- 間違い（範囲の外を読む・0 で割る・終わらないループなど）は、Lua と同じく、その要素のその関数だけを止めて `Skin.log` と画面に出します。
- 読むとき（起動・F6）に機械語にする時間は、`.wasm` の大きさで決まります（このスキンの要素は 2〜12KB で、1 つ 2〜6ms）。C++ の標準ライブラリの `std::vector`・`std::string` などを使うと、`malloc`・`printf` までつながって 30KB ほどになり、1 つ 15ms ほどかかります。見本の `hits.h` は、決まった大きさの置き場を使ってメモリを確保しない作りです（`tmg::Setting` の `.is()` も、文字列を作らずに比べます）。
