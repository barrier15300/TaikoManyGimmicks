-- 叩いたとき、音符の奥に出るもの (奥の爆発と、足した点)
-- (既定の skinconfig.json は、同じ動きの C++ 版 (Skins/Default/Wasm/hit_back.cpp をビルドした hit_back.wasm) を並べている。こちらを書き換えて使うときは、elems の hit_back.wasm を hit_back.lua に戻す)
local layout = require("Elements/layout")
local M = {}

local hits = require("Elements/hits")(0.3)
local FRAME = 0.02  -- 爆発の 1 コマの秒
local RISE = 42.5   -- 足した点を、スコアからどれだけ上に出すか

M.load = {
	explosion = { image = "Image/Playing/explosion_down.png", dx = 10, dy = 4 },
	number = { image = "Image/Playing/number_score.png", dx = 10 },
}

function M.start() hits.clear() end

function M.hit(res, hit)
	if hit.judge ~= "bad" then hits.add({ row = hits.explosion_row(hit), score = hit.score }) end
end

-- 足した点: 右から滑り込む → 止まる → スコアへ下りながら消える
local function score(number, value, t)
	local x, y, alpha = 0, RISE, 255
	if t < 0.1 then
		x = 60 * (1 - ease(t / 0.1, "out", "back"))
		alpha = 255 * ease(t / 0.1, "out", "quad")
	elseif t >= 0.2 then
		y = RISE * (1 - ease((t - 0.2) / 0.1, "in", "back"))
		alpha = 255 * (1 - ease((t - 0.2) / 0.1, "in", "quad"))
	end
	if settings.color == "1p" then
		gfx.add_color(0, 100 - 255, -255) -- (白い数字を、赤 255・緑 100・青 0 に)
	elseif settings.color == "2p" then
		gfx.add_color(-255, 195 - 255, 0) -- (白い数字を、赤 0・緑 100・青 255 に)
	end

	number:number(value, layout.score.x + x, layout.score.y - y, { step = number.width * 0.8, alpha = alpha })
	gfx.add_color(0, 0, 0)
end

function M.draw(res)
	for item, t in hits.each() do
		local frame = math.floor(t / FRAME)
		if item.row and frame < 10 then res.explosion:draw(game.judge_x, game.judge_y, frame + 10 * item.row) end
		score(res.number, item.score, t)
	end
end

return M
