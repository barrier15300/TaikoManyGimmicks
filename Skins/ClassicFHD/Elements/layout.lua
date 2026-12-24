-- いくつかの要素が使う位置と、色 (スキンの設定 color。skinconfig.json の Settings) で選ぶ画像
local layout = {
	soul = { x = 1839, y = 261 },    -- 魂 (叩いた音符が飛んでいく先)
	score = { x = 247.5, y = 315 },    -- スコアの 1 の位
	balloon = { x = 600, y = 165 },  -- コンボ・連打の吹き出し
	flight = 0.5,                    -- 叩いた音符が魂まで飛ぶ秒
}

-- 色のフォルダの画像 (スキンの設定 color が 2p なら 2pColor、ほかは 1pColor)
function layout.color(name)
	return (settings.color == "2p" and "2pColor/" or "1pColor/") .. name
end

return layout
