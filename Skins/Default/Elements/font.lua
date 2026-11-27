-- スキンのフォント (require("Elements/font")(大きさ, 太さ, 縁) で、load に書く表を作る)
-- taikofont.ttf をスキンのフォルダに入れると、そのフォントになる (無ければ既定のフォント)
return function(size, thick, edge)
	return { font = "taikofont.ttf", name = "UD デジタル 教科書体 N", size = size, thick = thick, edge = edge, space = -2 }
end
