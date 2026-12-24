-- 読み込み画面
local M = {}

local SPEED = 180 / 0.2 -- 連打の回る速さ (度/秒)

M.load = {
	text = { name = "", size = 24 },
	note = require("Elements/note"),
}

-- 長さ 500 の連打を、真ん中を軸に半分の大きさで回す
local function roll(note, angle)
	local function part(frame, left, right)
		local width = right - left
		note:draw(187.5, 892.5, {
			frame = frame, angle = angle, scale_x = 0.5 * width / note.width, scale_y = 0.5, anchor_x = (375 - left) / width,
		})
	end
	part(7, 558, 750) -- 尻尾
	part(6, 93, 657)  -- 胴体
	part(5, 0, 192)   -- 頭
end

function M.draw(res)
	res.text:draw(game.loading_title, 0, 0)
	res.text:draw(game.tip, 0, 24)
	res.text:draw(game.loading_status, 0, 48)
	if game.loading_rate then
		gfx.rect(0, 78, 600, 90, 0x606060)
		gfx.rect(0, 78, 600 * game.loading_rate, 90, 0xFFFFFF)
	end

	local angle = SPEED * game.now
	roll(res.note, angle)
	roll(res.note, angle + 90)
end

return M
