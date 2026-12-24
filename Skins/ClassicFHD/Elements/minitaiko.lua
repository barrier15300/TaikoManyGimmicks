-- ミニ太鼓とコースの印
local layout = require("Elements/layout")
local M = {}

local X, Y = 383, 381 -- (画像の中の太鼓の中心は 382.4: 光も同じ所に合わせてある)
local TIME = 0.125 -- 光っている秒

M.load = {
	taiko = layout.color("minitaiko.png"),
	don = { image = "Image/Playing/minitaiko_don.png", dx = 2 },
	ka = { image = "Image/Playing/minitaiko_ka.png", dx = 2 },
	easy = "Image/Playing/coursesymbol_easy.png",
	normal = "Image/Playing/coursesymbol_normal.png",
	hard = "Image/Playing/coursesymbol_hard.png",
	oni = "Image/Playing/coursesymbol_oni.png",
	edit = "Image/Playing/coursesymbol_edit.png",
}

-- 叩いた面を光らせる (コマ 0 が左半分、1 が右半分)
local function face(image, frame, since)
	if since and since < TIME then
		image:draw(X, Y, { frame = frame, anchor_x = 1 - frame, alpha = 255 - 255 * ease(since / 0.1, "in", "quart") })
	end
end

function M.draw(res)
	res.taiko:draw(382.5, 381)
	res[game.course_name or "edit"]:draw(143, 398)
	face(res.don, 0, game.since_don_left)
	face(res.don, 1, game.since_don_right)
	face(res.ka, 0, game.since_ka_left)
	face(res.ka, 1, game.since_ka_right)
end

return M
