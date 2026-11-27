-- 叩いた音符が魂に着いたときにはじける (設定 HitNoteDisplay。flying_notes.lua の後に並べる)
local layout = require("Elements/layout")
local M = {}

local FRAME = 0.02 -- 1 コマの秒
local hits = require("Elements/hits")(layout.flight + FRAME * 10)

M.load = {
	explosion = { image = "Image/Playing/explosion_soul.png", dx = 10, dy = 2 },
}

function M.start() hits.clear() end

function M.hit(res, hit)
	if hit.judge == "bad" then return end
	-- 段 0 が小さい音符、1 が大きい音符 (大音符・大連打・割れた風船)
	local big = hit.type == "3" or hit.type == "4" or hit.type == "6"
	hits.add({ row = big and 1 or 0 })
end

function M.draw(res)
	if not game.hit_note_display then return end
	local columns = res.explosion.frames // 2
	for item, t in hits.each() do
		if t >= layout.flight then
			local frame = math.floor((t - layout.flight) / FRAME)
			if frame < columns then res.explosion:draw(layout.soul.x, layout.soul.y, item.row * columns + frame) end
		end
	end
end

return M
