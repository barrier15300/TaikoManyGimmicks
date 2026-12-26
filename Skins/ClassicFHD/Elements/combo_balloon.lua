-- コンボの吹き出し (10・50 と、100 コンボごとに出る。連打の吹き出しを出している間は出さない)
local layout = require("Elements/layout")
local M = {}

local EVERY = 100  -- 何コンボごとに出すか (ほかに、下の except1・except2 のコンボでも出す)
local LIFE = 2    -- 出ている秒
local POP = 0.15  -- 出てくる動きの秒
local FADE = 0.15  -- 消えていく秒

M.load = {
	balloon = layout.color("comboballoon.png"),
	number = { image = "Image/Playing/number_roll.png", dx = 10 },
}

local shown = nil -- 出しているコンボ (区切りの数)
local start = nil -- 出した時刻
local last = 0    -- 前のフレームのコンボ

function M.start() shown, start, last = nil, nil, 0 end

function M.update()
	local except1 = 10
	local except2 = 50
	local combo = game.combo
	if combo >= EVERY and combo // EVERY > last // EVERY then
		shown, start = combo // EVERY * EVERY, game.now
	elseif combo >= except2 and last < except2 then -- (1 フレームに 2 打以上入って、ちょうどの数を飛び越えることもある)
		shown, start = except2, game.now
	elseif combo >= except1 and last < except1 then
		shown, start = except1, game.now
	end
	last = combo
end

function M.draw(res)
	if not shown or game.rolling then return end
	local t = game.now - start
	if t < 0 or t >= LIFE then return end
	local alpha = t > LIFE - FADE and 255 * (LIFE - t) / FADE or 255
	local scale = t < POP and ease(t / POP, "out", "back") or 1
	local x, y = layout.balloon.x, layout.balloon.y
	res.balloon:draw(x, y, { alpha = alpha, scale = scale })
	res.number:number(shown, x - 51 * scale, y, { align = "center", step = res.number.width * 0.8, alpha = alpha, scale = scale })
end

return M
