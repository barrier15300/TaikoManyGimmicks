-- 結果画面 (背景は、魂ゲージがクリアの線を越えたかで変わる。不可が無ければ王冠。右上に曲名・サブタイトル)
local layout = require("Elements/layout")
local font = require("Elements/font")
local M = {}

M.load = {
	clear = layout.color("resultbg_clear.png"),
	failure = layout.color("resultbg_failure.png"),
	board = "Image/Result/board.png",
	number = { image = "Image/Result/number.png", dx = 10 },
	crown = "Image/Result/fullcombo.png",
	title = font(40, 10, 3),
	subtitle = font(20, 6, 2),
}

function M.draw(res)
	local cleared = game.soul > game.soul_max * 0.8
	local background = cleared and res.clear or res.failure
	background:draw(640, 360)
	res.board:draw(640, 360)
	if game.bad == 0 and game.good + game.ok > 0 then res.crown:draw(140, 584) end
	local rows = {
		{ game.score, 390, 200 }, { game.good, 490, 267 }, { game.ok, 490, 319 }, { game.bad, 490, 371 },
		{ game.roll, 490, 423 }, { game.max_combo, 490, 475 },
	}
	for _, row in ipairs(rows) do
		res.number:number(row[1], row[2], row[3], { step = res.number.width * 0.8 })
	end
	-- 曲名・サブタイトル (演奏画面と同じ位置。譜面で出さないようにしてあれば出さない)
	if game.title_visible then res.title:draw(game.title, 1260, 28, { align = "right" }) end
	if game.subtitle_visible then res.subtitle:draw(game.subtitle, 1260, 68, { align = "right" }) end
end

return M
