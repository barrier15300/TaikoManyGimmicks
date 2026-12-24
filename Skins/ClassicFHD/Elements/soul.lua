-- 魂ゲージ
local layout = require("Elements/layout")
local M = {}

local CELLS = 50
local CELL = 19.5 -- マスの間隔
local FRAME = 0.0166666666666667 -- 魂の 1 コマの秒

M.load = {
	bar = { image = layout.color("soulprogressbar.png"), dx = CELLS, dy = 2 },
	soul = { image = "Image/Playing/soul.png", dy = 61 },
}

function M.draw(res)
	-- コマ 0〜49 が空のマス、50〜99 が溜まったマス
	local per_cell = game.soul_max // (CELLS + 1)
	if per_cell > 0 then
		local filled = game.soul // per_cell
		local bar = res.bar
		local x, y = 828 + bar.width / 2, 245 + bar.height / 2
		for i = 0, CELLS - 1 do
			bar:draw(x + math.floor(CELL * i + 0.5), y, filled > i and i + CELLS or i)
		end
	end

	-- 満タンなら 1 コマ目から後を繰り返す
	local frame = 0
	if game.soul >= game.soul_max then
		frame = math.floor(math.abs(game.now) / FRAME) % (res.soul.frames - 1) + 1
	end
	res.soul:draw(layout.soul.x, layout.soul.y, frame)
end

return M
