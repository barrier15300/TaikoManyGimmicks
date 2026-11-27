-- 判定枠
local M = {}

M.load = {
	note = require("Elements/note"),
}

function M.draw(res)
	res.note:draw(game.judge_x, game.judge_y, 0)
end

return M
