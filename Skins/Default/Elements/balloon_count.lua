-- 風船・くす玉の残りの打数 (叩いている間、判定枠の上に)
local M = {}

local BOUNCE = 0.1 -- 叩いたときに数が跳ねる秒

M.load = {
	number = { image = "Image/Playing/balloonnumber.png", dx = 10 },
}

function M.draw(res)
	local remaining = game.balloon_remaining
	if not remaining or remaining <= 0 or not game.rolling then return end
	local since = game.since_lane_roll or 0
	local bounce = since < BOUNCE and 0.2 * math.sin(math.pi * since / BOUNCE) or 0
	res.number:number(remaining, game.judge_x, game.judge_y - game.note_height * 0.6, { align = "center", step = res.number.width * 0.9, scale = 1.4, stretch = bounce })
end

return M
