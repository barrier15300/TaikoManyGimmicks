-- 音符・小節線 (並べ方・大きさ・向きなどは譜面が決める。数が多いので、本体がまとめて描く)
local M = {}

M.load = {
	note = require("Elements/note"),
}

function M.draw(res)
	gfx.notes(res.note, { barline = 0xFFFFFF, branch_barline = 0xFFFF00 })
end

return M
