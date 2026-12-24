-- 曲名・サブタイトル・歌詞
local font = require("Elements/font")
local M = {}

M.load = {
	text = { name = "", size = 24 },
	title = font(60, 10, 4.5),
	subtitle = font(30, 6, 3),
}

function M.draw(res)
	res.text:draw(game.lyric, 495, 499.5, { color = 0x000000 })
	if game.title_visible then res.title:draw(game.title, 1890, 42, { align = "right" }) end
	if game.subtitle_visible then res.subtitle:draw(game.subtitle, 1890, 102, { align = "right" }) end
end

return M
