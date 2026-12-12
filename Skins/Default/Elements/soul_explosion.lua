-- 叩いた音符が魂に着いたときにはじける (flying_notes.lua の後に並べる)
-- 飛んでいるものは flying_notes.lua と同じ入れ物 (同じ上限 (スキンの設定 hit_note_limit) で、いっぱいなら一番古いものを上書き) で持ち、
-- 上書きされずに飛び終えた (魂に着いた) ものだけをはじけさせる
-- (既定の skinconfig.json は、同じ動きの C++ 版 (Skins/Default/Wasm/soul_explosion.cpp をビルドした soul_explosion.wasm) を並べている。こちらを書き換えて使うときは、elems の soul_explosion.wasm を soul_explosion.lua に戻す)
local layout = require("Elements/layout")
local M = {}

local FRAME = 0.02 -- 1 コマの秒
local bursts = require("Elements/hits")(FRAME * 10) -- はじけているもの (着いた時刻から)
local flights = require("Elements/hits")(layout.flight, function(item)
	item.start = item.start + layout.flight
	bursts.add(item)
end)

M.load = {
	explosion = { image = "Image/Playing/explosion_soul.png", dx = 10, dy = 2 },
}

function M.start()
	flights.clear()
	bursts.clear()
end

function M.hit(res, hit)
	if hit.judge == "bad" then return end
	-- 段 0 が小さい音符、1 が大きい音符 (大音符・大連打・割れた風船)
	local big = hit.type == "3" or hit.type == "4" or hit.type == "6"
	flights.add({ row = big and 1 or 0 }, settings.hit_note_limit)
end

function M.draw(res)
	flights.expire() -- (着いたものを bursts へ移す)
	local columns = res.explosion.frames // 2
	for item, t in bursts.each() do
		local frame = math.floor(t / FRAME)
		if frame < columns then res.explosion:draw(layout.soul.x, layout.soul.y, item.row * columns + frame) end
	end
end

return M
