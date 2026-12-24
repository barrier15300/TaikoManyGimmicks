-- 叩いたときのレーンの光りと、ゴーゴーのレーン
local M = {}

local X, Y = 1204, 382.5 -- 光の画像の中心 (lane.lua と同じ)
local TIME = 0.125 -- 光っている秒

M.load = {
	don = "Image/Playing/scrollfield_don.png",
	ka = "Image/Playing/scrollfield_ka.png",
	roll = "Image/Playing/scrollfield_roll.png",
	hit = "Image/Playing/scrollfield_hit.png",
	gogo = "Image/Playing/scrollfield_gogo.png",
}

local function flash(image, since)
	if since and since < TIME then
		image:draw(X, Y, { alpha = 255 - 255 * (since / 0.1) })
	end
end

function M.draw(res)
	flash(res.don, game.since_lane_don)
	flash(res.ka, game.since_lane_ka)
	flash(res.roll, game.since_lane_roll)
	flash(res.hit, game.since_lane_hit)
	if game.gogo then res.gogo:draw(X, Y) end
end

return M
