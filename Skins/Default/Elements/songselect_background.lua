-- 選曲画面の背景
local layout = require("Elements/layout")
local M = {}

M.load = {
	background = layout.color("songselectbg.png"),
}

function M.draw(res)
	res.background:draw(640, 360)
end

return M
