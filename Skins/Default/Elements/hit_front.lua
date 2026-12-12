-- 叩いたとき、音符の手前に出るもの (手前の爆発と、判定文字)
-- (既定の skinconfig.json は、同じ動きの C++ 版 (Skins/Default/Wasm/hit_front.cpp をビルドした hit_front.wasm) を並べている。こちらを書き換えて使うときは、elems の hit_front.wasm を hit_front.lua に戻す)
local M = {}

local hits = require("Elements/hits")(0.3)
local FRAME = 0.00833333333333333 -- 爆発の 1 コマの秒
local FRAMES = 30
local WORDS = { good = 0, ok = 1, bad = 2 }

M.load = {
	explosion = { image = "Image/Playing/explosion_up.png", dx = FRAMES, dy = 4 },
	words = { image = "Image/Playing/judgestring.png", dy = 3 },
}

function M.start() hits.clear() end

function M.hit(res, hit)
	local word = WORDS[hit.judge]
	if word then hits.add({ row = hits.explosion_row(hit), word = word }) end
end

function M.draw(res)
	local x, y = game.judge_x, game.judge_y
	for item, t in hits.each() do
		local frame = math.floor(t / FRAME)
		if item.row and frame < FRAMES then res.explosion:draw(x, y, frame + FRAMES * item.row) end

		-- 判定文字: 少し上から下りてくる → 止まる → 消える
		if t <= 0.28 then
			local up = t < 0.08 and (1 - t / 0.08) * 17.5 or 0
			local alpha = t <= 0.18 and 255 or 255 * (1 - (t - 0.18) / 0.1)
			res.words:draw(x, y - 38 - up, { frame = item.word, alpha = alpha })
		end
	end
end

return M
