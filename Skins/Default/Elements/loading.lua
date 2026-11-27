-- 読み込み画面
local M = {}

local SPEED = 180 / 0.2 -- 連打の回る速さ (度/秒)

M.load = {
	note = require("Elements/note"),
}

-- 長さ 500 の連打を、真ん中を軸に半分の大きさで回す
local function roll(note, angle)
	local function part(frame, left, right)
		local width = right - left
		note:draw(125, 595, {
			frame = frame, angle = angle, scale_x = 0.5 * width / note.width, scale_y = 0.5, anchor_x = (250 - left) / width,
		})
	end
	part(7, 372, 500) -- 尻尾
	part(6, 62, 438)  -- 胴体
	part(5, 0, 128)   -- 頭
end

function M.draw(res)
	gfx.text(game.loading_title, 0, 0)
	gfx.text(game.tip, 0, 16)
	gfx.text(game.loading_status, 0, 32)
	if game.loading_rate then
		gfx.rect(0, 52, 400, 60, 0x606060)
		gfx.rect(0, 52, 400 * game.loading_rate, 60, 0xFFFFFF)
	end

	local angle = SPEED * game.now
	roll(res.note, angle)
	roll(res.note, angle + 90)
end

return M
