-- コンボ (増えたときに一瞬跳ね、10・100・1000 で絵が変わる)
local M = {}

M.load = {
	number1 = { image = "Image/Playing/combonumber1.png", dx = 10 },
	number2 = { image = "Image/Playing/combonumber2.png", dx = 10 },
	number3 = { image = "Image/Playing/combonumber3.png", dx = 10 },
	string1 = "Image/Playing/combostring1.png",
	string2 = "Image/Playing/combostring2.png",
	string3 = "Image/Playing/combostring3.png",
}

function M.draw(res)
	local combo = game.combo
	if combo < 10 then return end
	local kind = combo >= 1000 and 3 or combo >= 100 and 2 or 1
	local number, label = res["number" .. kind], res["string" .. kind]

	local since = game.since_combo
	local bounce = 0
	if since and since < 0.2 then bounce = 0.25 * math.sin(math.pi * (since / 0.2)) end
	number:number(combo, 382.5, 374, { align = "center", step = number.width * 0.8, stretch = bounce })
	label:draw(383, 435)
end

return M
