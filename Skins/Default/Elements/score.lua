-- スコア (加点したときに一瞬跳ねる)
local layout = require("Elements/layout")
local M = {}

M.load = {
	number = { image = "Image/Playing/number_score.png", dx = 10 },
}

function M.draw(res)
	local since = game.since_score
	local bounce = 0
	if since and since < 0.1 then bounce = 0.15 * math.sin(math.pi * (since / 0.1)) end
	res.number:number(game.score, layout.score.x, layout.score.y, { step = res.number.width * 0.8, stretch = bounce })
end

return M
