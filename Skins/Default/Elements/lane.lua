-- レーン (分岐の背景と、その切り替えの動きも)
local M = {}

local ORDER = { normal = 1, expert = 2, master = 3 }

M.load = {
	bg = "Image/Playing/scrollfield_bg.png",
	normal = "Image/Playing/scrollfield_bg_normal.png",
	expert = "Image/Playing/scrollfield_bg_expert.png",
	master = "Image/Playing/scrollfield_bg_master.png",
}

function M.draw(res)
	-- (レーンの位置と大きさは、ゲームの処理も使うので skinconfig.json の Lane に書く)
	local x, y, width, height = game.lane_x, game.lane_y, game.lane_width, game.lane_height
	res.bg:draw(x, y)
	if game.branch == "none" then return end

	gfx.clip(x - width / 2, y - height / 2, x + width / 2, y + height / 2)
	res[game.branch]:draw(x, y)
	-- 分岐の切り替え: 難しいほうへは上から、易しいほうへは下から入ってくる
	local from, to = game.branch_from, game.branch_to
	if from and to then
		local moved = height * ease(game.branch_progress, "out", "sine")
		local up = ORDER[to] > ORDER[from]
		res[from]:draw(x, y + (up and moved or -moved))
		res[to]:draw(x, y + (up and moved - height or height - moved))
	end
end

return M
