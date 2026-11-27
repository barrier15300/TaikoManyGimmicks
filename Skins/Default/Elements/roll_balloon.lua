-- 連打の吹き出し (連打・大連打を叩いている間、そのノーツを叩いた数を出す。終わったら消えていく)
local layout = require("Elements/layout")
local M = {}

local ENDDUR = 0.5  -- 連打終了までの秒 
local FADE = 0.15   -- 連打が終わってから消えるまでの秒
local BOUNCE = 0.1  -- 叩いたときに数が跳ねる秒

M.load = {
	balloon = "Image/Playing/balloon_roll.png",
	number = { image = "Image/Playing/number_roll.png", dx = 10 },
}

function M.draw(res)
	local kind = game.roll_kind
	if (kind ~= "roll" and kind ~= "big_roll") or game.roll_count <= 0 then return end
	local since = game.since_lane_roll or 0
	local alpha = 255
	if not game.rolling then
		if since >= ENDDUR + FADE then return end
		if since >= ENDDUR then alpha = 255 * (1 - (since - ENDDUR) / FADE) end
	end
	local bounce = since < BOUNCE and 0.15 * math.sin(math.pi * since / BOUNCE) or 0
	local x, y = layout.balloon.x, layout.balloon.y
	res.balloon:draw(x, y, { alpha = alpha })
	res.number:number(game.roll_count, x - 34, y, { align = "center", step = res.number.width * 0.8, alpha = alpha, stretch = bounce })
end

return M
