-- 選曲画面の難易度の一覧
local M = {}

local COURSES = { "easy", "normal", "hard", "oni", "edit" }
local NAMES = { easy = "Easy", normal = "Normal", hard = "Hard", oni = "Oni", edit = "Edit" }
local TOP, ROW, WIDTH = 64, 16, 300

function M.draw()
	if not game.choosing_course then return end
	gfx.text(game.song_title, 0, 32)
	gfx.text(game.song_subtitle, 0, 48)

	local cursor = TOP
	gfx.text("Return To SongSelect", 16, TOP)
	clickable(0, TOP, WIDTH, TOP + ROW, "back")

	local levels = game.song_levels
	for i, course in ipairs(COURSES) do
		local y = TOP + ROW * i
		if game.cursor_course == course then cursor = y end
		if levels[course] then
			gfx.text(NAMES[course], 16, y)
			gfx.text("★×" .. levels[course], 80, y)
			clickable(0, y, WIDTH, y + ROW, "course", course)
		end
	end
	gfx.text("→", 0, cursor)
end

return M
