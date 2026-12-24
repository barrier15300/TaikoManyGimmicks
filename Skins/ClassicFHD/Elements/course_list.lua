-- 選曲画面の難易度の一覧
local M = {}

local COURSES = { "easy", "normal", "hard", "oni", "edit" }
local NAMES = { easy = "Easy", normal = "Normal", hard = "Hard", oni = "Oni", edit = "Edit" }
local TOP, ROW, WIDTH = 96, 24, 450

M.load = {
	text = { name = "", size = 24 },
}

function M.draw(res)
	if not game.choosing_course then return end
	res.text:draw(game.song_title, 0, 48)
	res.text:draw(game.song_subtitle, 0, 72)

	local cursor = TOP
	res.text:draw("Return To SongSelect", 24, TOP)
	clickable(0, TOP, WIDTH, TOP + ROW, "back")

	local levels = game.song_levels
	for i, course in ipairs(COURSES) do
		local y = TOP + ROW * i
		if game.cursor_course == course then cursor = y end
		if levels[course] then
			res.text:draw(NAMES[course], 24, y)
			res.text:draw("★×" .. levels[course], 120, y)
			clickable(0, y, WIDTH, y + ROW, "course", course)
		end
	end
	res.text:draw("→", 0, cursor)
end

return M
