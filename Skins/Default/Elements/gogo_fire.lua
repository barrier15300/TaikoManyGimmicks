-- ゴーゴーの炎
local M = {}

local FRAME = 0.05 -- 1 コマの秒

M.load = {
	fire = { image = "Image/Playing/gogofire.png", dx = 4, dy = 2 },
}

function M.draw(res)
	local since = game.since_gogo
	if since then
		res.fire:draw(game.judge_x, game.judge_y, math.floor(since / FRAME) % res.fire.frames)
	end
end

return M
