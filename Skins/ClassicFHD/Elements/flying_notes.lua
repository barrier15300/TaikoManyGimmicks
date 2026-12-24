-- 叩いた音符が、魂へ弧を描いて飛んでいく (同時に飛ぶのは、スキンの設定 hit_note_limit (飛ばすノーツの数) まで: いっぱいなら一番古いものを上書きする (リングバッファ))
-- (飛ばしたくないときは、設定画面の「隠すスキンの要素」でこの要素を隠す)
-- (Skins/Default には、同じ動きの C++ 版もある (Wasm/flying_notes.cpp)。位置と大きさが 1280 × 720 用なので、このスキンでは使わない)
local layout = require("Elements/layout")
local M = {}

local LIFE = layout.flight -- 飛んでいる秒
local BULGE = 420   -- 弧のふくらみ
local hits = require("Elements/hits")(LIFE)

M.load = {
	note = require("Elements/note"),
}

function M.start() hits.clear() end

function M.hit(res, hit)
	if hit.judge == "bad" then return end
	-- 音符の種類の番号が、そのままコマの番号 (大連打は頭のコマ)
	local frame = hit.type == "6" and 8 or tonumber(hit.type)
	if frame then hits.add({ frame = frame }, settings.hit_note_limit) end
end

function M.draw(res)
	-- 判定枠から魂までの円弧 (中心は、2 点の真ん中から直角に BULGE だけ離れたところ)
	local gx, gy = layout.soul.x - game.judge_x, layout.soul.y - game.judge_y
	local side = math.pi / 2 + math.atan(gy, gx)
	local cx, cy = gx / 2 + BULGE * math.cos(side), gy / 2 + BULGE * math.sin(side)
	local radius = math.sqrt(cx * cx + cy * cy)
	local from = math.atan(cy, cx)
	local sweep = math.atan(cy - gy, cx - gx) - from
	if sweep > math.pi then sweep = sweep - math.pi * 2 end
	if sweep < -math.pi then sweep = sweep + math.pi * 2 end

	for item, t in hits.each() do
		local angle = from + sweep * (t / LIFE)
		res.note:draw(game.judge_x + cx - radius * math.cos(angle), game.judge_y + cy - radius * math.sin(angle), item.frame)
	end
end

return M
