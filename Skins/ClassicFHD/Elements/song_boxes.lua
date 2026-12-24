-- 選曲画面の曲・ジャンルの箱
local font = require("Elements/font")
local M = {}

local X, Y = 960, 540         -- 選んでいる箱
local STEP_X, STEP_Y = 48, 120 -- 箱どうしの間隔

M.load = {
	box = "Image/SongSelect/box.png",
	name = font(42, 10, 4.5),
}

function M.draw(res)
	if game.choosing_course then return end
	local box, name = res.box, res.name
	for item in boxes(13) do
		-- position: 選んでいる箱が 0。動いている間は小数になる
		local p = item.position
		local x = X + STEP_X * p
		local y = Y + STEP_Y * (p + math.max(-1, math.min(1, p))) -- (選んでいる箱の前後に 1 段分の隙間)

		gfx.add_color(item.r, item.g, item.b) -- (ジャンルの色)
		box:draw(x, y)
		gfx.add_color(0, 0, 0)
		local text = item.open and "Close" or item.title
		name:draw(text, x, y - name.size / 2, { align = "center" })

		-- クリックすると、その箱へ移る (選んでいる箱なら決定)
		clickable(x - box.width / 2, y - box.height / 2, x + box.width / 2, y + box.height / 2, "box", item.offset)
	end
end

return M
