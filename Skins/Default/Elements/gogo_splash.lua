-- ゴーゴータイムが始まったときに、画面の下から火花が噴き上がる (太鼓さん次郎の gogosplash と同じ動き)
--   横に並べたコマを 1 コマずつ見せ、同じものを画面の左端から右端まで等間隔に並べる (下端は画面の下)
--   画像は tools/MakeGogoSplash.py で作る。太鼓さん次郎の gogosplash.png も使える
--   (FRAMES・INTERVAL を次郎の imgdet.ini の GoGoSplashFrames・GoGoSplashInterval に、SCALE を 720 / 384 = 1.875 にする)
local M = {}

local FRAMES = 13      -- コマの数 (画像の横に並べた数)
local INTERVAL = 0.05  -- 1 コマを見せる秒
local COUNT = 6        -- 横に並べる数
local SCALE = 1        -- 拡大

M.load = {
	splash = { image = "Image/Playing/gogosplash.png", dx = FRAMES },
}

function M.draw(res)
	local since = game.since_gogo
	if not since then return end
	local frame = math.floor(since / INTERVAL)
	if frame >= FRAMES then return end
	local width = res.splash.width * SCALE
	local step = COUNT > 1 and (game.screen_width - width) / (COUNT - 1) or 0
	for i = 0, COUNT - 1 do
		res.splash:draw(width / 2 + step * i, game.screen_height, { frame = frame, anchor_y = 1, scale = SCALE })
	end
end

return M
