-- 叩いたときの演出の入れ物 (require("Elements/hits")(続く秒) で作る)
-- add した順に、each で古いものから (演出, 経った秒) を返す。続く秒を過ぎたものは捨てる
return function(life)
	local list = {}
	local hits = {}

	function hits.clear() list = {} end

	function hits.add(item)
		item.start = game.now
		list[#list + 1] = item
	end

	function hits.each()
		-- 終わったもの (時刻が戻ったときのものも) を捨てる
		while list[1] do
			local t = game.now - list[1].start
			if t >= 0 and t < life then break end
			table.remove(list, 1)
		end
		local i = 0
		return function()
			i = i + 1
			local item = list[i]
			if item then return item, game.now - item.start end
		end
	end

	-- 爆発の画像の段 (0 良・1 可・2 大きい良・3 大きい可)。爆発しないもの (不可・連打) は nil
	function hits.explosion_row(hit)
		if hit.judge ~= "good" and hit.judge ~= "ok" then return nil end
		local small = hit.type == "1" or hit.type == "2"
		return (small and 0 or 2) + (hit.judge == "ok" and 1 or 0)
	end

	return hits
end
