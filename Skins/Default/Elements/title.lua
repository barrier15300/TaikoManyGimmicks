-- タイトル画面
local font = require("Elements/font")
local M = {}

M.load = {
	name = font(50, 10, 3),
	caption = font(30, 10, 3),
}

local CAPTION = {
	ja = "面をたたいてスタート！",
	en = "Hit the drum to start!",
}

function M.draw(res)
	res.name:draw("TaikoManyGimmicks", 640, 220, { align = "center" })
	res.caption:draw(CAPTION[game.language] or CAPTION.ja, 640, 360, { align = "center" })
end

return M
