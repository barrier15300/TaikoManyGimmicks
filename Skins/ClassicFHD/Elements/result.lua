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
	title = font(60, 10, 4.5),
	subtitle = font(30, 6, 3),
}

function M.draw(res)
	local cleared = game.soul > game.soul_max * 0.8
	local background = cleared and res.clear or res.failure
	background:draw(960, 540)
	res.board:draw(960, 540)
	if game.bad == 0 and game.good + game.ok > 0 then res.crown:draw(210, 876) end
	local rows = {
		{ game.score, 585, 300 }, { game.good, 735, 400.5 }, { game.ok, 735, 478.5 }, { game.bad, 735, 556.5 },
		{ game.roll, 735, 634.5 }, { game.max_combo, 735, 712.5 },
	}
	for _, row in ipairs(rows) do
		res.number:number(row[1], row[2], row[3], { step = 32.4 })
	end
	-- 曲名・サブタイトル (演奏画面と同じ位置。譜面で出さないようにしてあれば出さない)
	if game.title_visible then res.title:draw(game.title, 1890, 42, { align = "right" }) end
	if game.subtitle_visible then res.subtitle:draw(game.subtitle, 1890, 102, { align = "right" }) end
end

return M
