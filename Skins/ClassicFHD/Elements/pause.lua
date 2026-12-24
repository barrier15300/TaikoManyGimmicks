-- 一時停止の画面 (演奏中に Esc。演奏画面の上に重ねて描く。skinconfig.json の "Pause")
local M = {}

local ROW, BOX, GAP = 84, 540, 12 -- 項目の行の高さ・箱の幅・箱の間

M.load = {
	font = { name = "", size = 45, thick = 12 },
	hint = { name = "", size = 24, thick = 12, edge = 1.5 },
}

function M.draw(res)
	local w, h = game.screen_width, game.screen_height
	gfx.rect(0, 0, w, h, 0x000000, { alpha = 170 })
	local top = h / 2 - ROW * 2
	res.font:draw(game.pause_title, w / 2, top - ROW / 2, { align = "center" })
	for i, item in ipairs(game.pause_items) do
		local y = top + ROW * i
		local x1, x2 = (w - BOX) / 2, (w + BOX) / 2
		gfx.rect(x1, y, x2, y + ROW - GAP, i == game.pause_cursor and 0x3D6EC9 or 0x34363C)
		res.font:draw(item, w / 2, y + (ROW - GAP - res.font.size) / 2, { color = 0xF0F0F4, align = "center" })
		clickable(x1, y, x2, y + ROW - GAP, "pause", i)
	end
	res.hint:draw(game.pause_hint, w / 2, top + ROW * 4 + ROW / 2, { color = 0xDCDCE2, edge = 0x000000, align = "center" })
end

return M
