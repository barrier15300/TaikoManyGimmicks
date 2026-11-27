-- 背景 (魂ゲージがクリアの線を越えると変わる)
local layout = require("Elements/layout")
local M = {}

M.load = {
	normal = layout.color("bgstage.png"),
	clear = layout.color("bgstage_clear.png"),
}

function M.draw(res)
	local cleared = game.soul > game.soul_max * 0.8
	local image = cleared and res.clear or res.normal
	image:draw(640, 360)
end

return M
