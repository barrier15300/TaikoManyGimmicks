-- 音符の名前 (レーンの下の帯に、音符の真下に「ドン」「ド」「コ」「カッ」…。notes.lua より前に並べる)
-- 名前は本体が決める (notes() の 5 つ目の値)。レーンの高さの中にある音符だけに出す
-- (既定の skinconfig.json は、同じ動きの C++ 版 (Skins/Default/Wasm/senotes.cpp をビルドした senotes.wasm) を並べている。こちらを書き換えて使うときは、elems の senotes.wasm を senotes.lua に戻す)
local M = {}

local NAMES = 12 -- コマの数 (0 ドン・1 ド・2 コ・3 カッ・4 カ・5 ドン(大)・6 カッ(大)・7 連打・8 連打(大)・9 連打の線・10 ふうせん・11 くす玉)
local LINE = 9

M.load = {
	strip = "Image/Playing/senote_bg.png",
	name = { image = "Image/Playing/senote.png", dx = NAMES },
}

function M.draw(res)
	local left, right = game.lane_x - game.lane_width / 2, game.lane_x + game.lane_width / 2
	local top, bottom = game.lane_y - game.lane_height / 2, game.lane_y + game.lane_height / 2
	local height = res.strip.height
	local y = bottom + height / 2
	res.strip:draw(game.lane_x, y)
	gfx.clip(math.floor(left), math.floor(bottom), math.ceil(right), math.ceil(bottom + height))
	-- (レーンの中の音符だけを本体に選ばせる。名前の幅の分だけ左右に広く)
	local margin = res.name.width / 2
	for _, x, _, _, name, end_x in notes(left - margin, top, right + margin, bottom) do
		if name then
			-- 連打は、名前の後ろから終わりまで線を引く
			if end_x then
				local from = x + (name == 8 and 48 or 28)
				if end_x > from then
					res.name:draw(from, y, { frame = LINE, anchor_x = 0, scale_x = (end_x - from) / res.name.width })
				end
			end
			res.name:draw(x, y, name)
		end
	end
	gfx.clip()
end

return M
