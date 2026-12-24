-- タイトル画面
local font = require("Elements/font")
local M = {}

M.load = {
	name = font(75, 10, 4.5),
	caption = font(45, 10, 4.5),
}

local CAPTION = {
	ja = "面をたたいてスタート！",
	en = "Hit the drum to start!",
}

function M.draw(res)
	res.name:draw("TaikoManyGimmicks", 960, 330, { align = "center" })
	res.caption:draw(CAPTION[game.language] or CAPTION.ja, 960, 540, { align = "center" })
end

return M
