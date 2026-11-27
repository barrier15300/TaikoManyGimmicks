-- 曲名・サブタイトル・歌詞
local font = require("Elements/font")
local M = {}

M.load = {
	title = font(40, 10, 3),
	subtitle = font(20, 6, 2),
}

function M.draw(res)
	gfx.text(game.lyric, 330, 333, 0x000000)
	if game.title_visible then res.title:draw(game.title, 1260, 28, { align = "right" }) end
	if game.subtitle_visible then res.subtitle:draw(game.subtitle, 1260, 68, { align = "right" }) end
end

return M
