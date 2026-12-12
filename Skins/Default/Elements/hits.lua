-- 叩いたときの演出の入れ物 (require("Elements/hits")(続く秒[, 終わったとき]) で作る)
-- add した順に、each で古いものから (演出, 経った秒) を返す。続く秒を過ぎたものは捨てる (終わったときの関数があれば、それに渡す)。
-- 持てるのは MAX 個まで。add に数の上限を付けることもでき、輪の置き場 (リングバッファ) と同じに、いっぱいなら一番古いものを捨てて入れる
-- (上書き。捨てたものは終わったことにしない)
local MAX = 1024 -- (C++ 版 (Wasm/hits.h) の kMaxHits と同じ)

return function(life, finished)
	local items = {}
	local first, last = 1, 0 -- (items[first]〜items[last] が古い順。足す・捨てるのは両端だけなので、詰め直さない)
	local hits = {}

	local function pop()
		items[first] = nil
		first = first + 1
	end

	-- 先頭から、続く秒を過ぎたもの (時刻が戻ったときのものも) を捨てる。続く秒を過ぎたものは finished に渡す
	local function prune()
		while first <= last do
			local item = items[first]
			local t = game.now - item.start
			if t >= 0 and t < life then break end
			pop()
			if finished and t >= life then finished(item) end
		end
	end

	function hits.clear()
		items = {}
		first, last = 1, 0
	end

	-- 足す (item.start が無ければ今の時刻から)。limit (省いてよい): 数の上限 (MAX まで)。いっぱいなら一番古いものを捨てる
	function hits.add(item, limit)
		prune()
		item.start = item.start or game.now
		last = last + 1
		items[last] = item
		local max = math.max(math.min(limit or MAX, MAX), 1)
		while last - first + 1 > max do pop() end
	end

	-- 続く秒を過ぎたものを捨てる (終わったときの関数に渡す。each も先にこれをする)
	function hits.expire() prune() end

	function hits.each()
		prune()
		local i = first - 1
		return function()
			i = i + 1
			if i <= last then
				local item = items[i]
				return item, game.now - item.start
			end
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
