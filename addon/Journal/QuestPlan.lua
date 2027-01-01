-- An instance's quests by when they're done: what to pick up before going in, what to do inside,
-- what to hand in after, which quest lines take another run, and the trade-ins. This file works
-- that out; QuestSteps.lua shows it.
--
-- The server sends an instance's quests once a session (QS: who gives and takes each, what it asks
-- for and where) and how far you are with them (QP, one short answer). The counts in between (7 of
-- 15 killed, 3 of 10 collected) come from the client's own quest log and bags. Nothing is asked
-- unless a page that shows it is open.

local J = Journal
local Q = J.QUEST
local Unescape = J.Unescape

J.TRADE_IN = 128 -- quest flag

-----------------------------------------
-- the server's part

local function str(v) return Unescape(tostring(v or "-")) end

-- QS rows (see src/JournalQuestSteps.cpp) into { quests = { [id] = q }, order = { id }, lines = { { id } }, stamp }.
local function parseSteps(result)
	local plan = { quests = {}, order = {}, lines = {}, stamp = tonumber(result.meta[2]) }
	for _, r in ipairs(result.rows) do
		local kind, q = r[1], plan.quests[r[2]]
		if kind == "N" then
			plan.quests[r[2]] = { id = r[2], kind = r[3], level = r[4], minLevel = r[5], flags = r[6], startIn = r[7] == "i",
				endIn = r[8] == "i", prev = r[9], next = r[10], skill = J.NonEmpty(str(r[11])), name = str(r[12]), goals = {} }
			table.insert(plan.order, r[2])
		elseif kind == "V" then
			local line = {}
			for id in tostring(r[2]):gmatch("%d+") do table.insert(line, tonumber(id)) end
			table.insert(plan.lines, line)
		elseif q and kind == "G" then
			q.giver = { kind = tostring(r[3]), entry = r[4], name = str(r[5]), where = str(r[6]) }
			q.ender = q.ender or q.giver
		elseif q and kind == "E" then
			q.ender = { kind = tostring(r[3]), entry = r[4], name = str(r[5]), where = str(r[6]) }
		elseif q and kind == "O" then
			table.insert(q.goals, { kind = r[3], entry = r[4], count = r[5], inside = r[6] == "i", instance = r[7],
				boss = r[8] >= 0 and r[8] or nil, name = str(r[9]), source = J.NonEmpty(str(r[10])),
				elsewhere = (tonumber(r[11]) or 0) > 0 and r[11] or nil })
		elseif q and kind == "B" then
			local g = q.goals[#q.goals]
			if g then
				g.more = g.more or {}
				table.insert(g.more, { instance = r[3], boss = r[4] })
			end
		elseif q and kind == "D" then
			q.drops = q.drops or {}
			table.insert(q.drops, { how = tostring(r[3]), instance = r[4], boss = r[5] >= 0 and r[5] or nil, name = J.NonEmpty(str(r[6])) })
		elseif q and kind == "W" then
			q.reward = { item = r[3], name = str(r[4]) }
		elseif q and kind == "T" then
			q.note = str(r[3])
		end
	end
	return plan
end

local steps = {}       -- instance id -> parsed QS, this session
local progress = {}    -- instance id -> { states = { [id] = state }, leads = { [id] = lead }, log = the quest log it was asked with }
local detail = {}      -- quest id -> its Q/R/S rows, for a quest that's opened

local function loadSteps(inst, done)
	if steps[inst.id] then done(steps[inst.id]) return end
	J.Fetch("QS" .. inst.id, "QS", { tostring(inst.id) }, parseSteps, function (value)
		if value then steps[inst.id] = value end
		done(value)
	end)
end

local HIDDEN_AGE = 5 -- seconds an answer serves while a collapsed heading hides quests

-- Which quests are in the log and which of them are done: the server is only asked again when this
-- changes. Second, whether collapsed headings hide any: what happens to those doesn't show.
local function logKey()
	local entries, quests = GetNumQuestLogEntries()
	local parts = { UnitLevel("player") or 0, "n" .. (quests or 0) }
	local hidden = false
	for i = 1, entries do
		local _, _, _, _, header, collapsed, complete, _, id = GetQuestLogTitle(i)
		if header then
			hidden = hidden or collapsed and true or false
		elseif id then
			table.insert(parts, id .. (complete and complete > 0 and "+" or ""))
		end
	end
	return table.concat(parts, ","), hidden
end

local function parseProgress(result)
	local out = { states = {}, leads = {}, stamp = tonumber(result.meta[2]) }
	for _, r in ipairs(result.rows) do
		if r[1] == "L" then
			local through = {}
			for id in tostring(r[7] or "-"):gmatch("%d+") do table.insert(through, tonumber(id)) end
			out.leads[r[2]] = { id = r[3], steps = r[4], visit = r[5] == 1, state = r[6], through = through, name = r[8] and str(r[8]),
				giver = r[8] and { kind = tostring(r[9]), name = str(r[10]), where = str(r[11]) } or nil }
		else
			out.states[r[1]] = r[2]
		end
	end
	return out
end

local function loadProgress(inst, done)
	local key, hidden = logKey()
	local have = progress[inst.id]
	if have and have.log == key and (not hidden or GetTime() - have.at < HIDDEN_AGE) then done(have) return end
	J.Fetch("QP" .. inst.id, "QP", { tostring(inst.id) }, parseProgress, function (value)
		if value then
			value.log, value.at = key, GetTime()
			detail = {} -- a chain's steps may have been done
			progress[inst.id] = value
		end
		done(value or have)
	end)
end

-- Repeatable and daily quests, reputation and professions change without the log showing it.
function J.ForgetQuestProgress() progress, detail = {}, {} end
J.On("CACHE_RESET", function () steps, progress, detail = {}, {}, {} end)

-- One quest's pay, rewards and chain (q as J.LoadQuests' quests), asked when it's opened. q.chain:
-- every quest of its chain in order, { id, state, name, giver }, or nil; q.splits: how many quests
-- the chain goes on as after the last of them.
local function parseInfo(result)
	local q = J.ParseQuests(result.rows)[1]
	if not q then return end
	for _, r in ipairs(result.rows) do
		if r[1] == "H" and r[3] == 0 then
			q.splits = r[4]
		elseif r[1] == "H" then
			q.chain = q.chain or {}
			table.insert(q.chain, { id = r[3], state = r[4], name = str(r[5]),
				giver = { kind = tostring(r[6]), name = str(r[7]), where = str(r[8]) } })
		end
	end
	return q
end

function J.LoadQuestInfo(id, done)
	if detail[id] then done(detail[id]) return end
	J.Fetch("QI" .. id, "QI", { tostring(id) }, parseInfo, function (q)
		if q then detail[id] = q end
		done(q)
	end)
end

-----------------------------------------
-- the client's part: counts from the quest log and the bags

-- quest id -> { complete, boards = the "x/y" of its creatures and objects, in the log's order }
local function readLog()
	local log = {}
	for i = 1, (GetNumQuestLogEntries()) do
		local _, _, _, _, header, _, complete, _, id = GetQuestLogTitle(i)
		if not header and id then
			local boards = {}
			for b = 1, (GetNumQuestLeaderBoards(i) or 0) do
				local text, kind, finished = GetQuestLogLeaderBoard(b, i)
				if kind == "monster" or kind == "object" then
					local have, need = tostring(text or ""):match("(%d+)%s*/%s*(%d+)%s*$")
					table.insert(boards, { have = tonumber(have) or (finished and 1 or 0), need = tonumber(need) or 1, done = finished and true or false })
				end
			end
			log[id] = { complete = complete and complete > 0, boards = boards }
		end
	end
	return log
end

-- Fills in goal.have and goal.done for a quest in a state.
local function countGoals(q, state, log)
	local entry = log[q.id]
	local board = 0
	for _, g in ipairs(q.goals) do
		g.have, g.done = nil, state == Q.COMPLETE or state == Q.DONE
		if g.kind == "I" then
			g.have = math.min(GetItemCount(g.entry) or 0, g.count)
			if g.have >= g.count then g.done = true end
		elseif g.kind == "K" or g.kind == "U" then
			board = board + 1
			local b = entry and entry.boards[board]
			if b then
				g.have = b.have
				if b.done then g.done = true end
			end
		end
	end
end

-----------------------------------------
-- the plan

local function mine(state) return state == Q.ACTIVE or state == Q.COMPLETE end

-- What a goal is, in words: "15 Anvilrage Guardsman", "Lord Incendius", the quest's name for an event.
function J.GoalText(q, g)
	if g.kind == "E" or g.name == "" then return q.name end
	return g.count > 1 and (g.count .. " " .. g.name) or g.name
end

-- The parts of a quest still to do, in order: { inside, kind "start"|"goal"|"end" }.
local function remaining(q, state)
	local out = {}
	if state == Q.DONE then return out end
	if not mine(state) then table.insert(out, { inside = q.startIn, kind = "start" }) end
	if state ~= Q.COMPLETE then
		local outside, inside
		for _, g in ipairs(q.goals) do
			if not (mine(state) and g.done) then
				if g.inside then inside = true else outside = true end
			end
		end
		if outside then table.insert(out, { inside = false, kind = "goal" }) end
		if inside then table.insert(out, { inside = true, kind = "goal" }) end
	end
	table.insert(out, { inside = q.endIn, kind = "end" })
	return out
end

-- A line's parts gathered into stretches inside and outside: { inside, done, parts = { { q, kind } } }.
local function stretches(line, plan, states)
	local out = {}
	local function add(q, kind, inside, done)
		local last = out[#out]
		if not last or last.inside ~= inside or last.done ~= done then
			last = { inside = inside, done = done, parts = {} }
			table.insert(out, last)
		end
		table.insert(last.parts, { q = q, kind = kind })
	end
	for _, id in ipairs(line) do
		local q = plan.quests[id]
		local state = states[id]
		if q then
			local left = remaining(q, state)
			-- What's behind you, so runs are counted from the first one.
			for _, part in ipairs(remaining(q, nil)) do
				local still = false
				for _, l in ipairs(left) do
					if l.kind == part.kind and l.inside == part.inside then still = true end
				end
				if not still then add(q, part.kind, part.inside, true) end
			end
			for _, part in ipairs(left) do add(q, part.kind, part.inside, false) end
		end
	end
	return out
end

-- Whether one instance comes before another: it opens at an earlier progression stage or in an
-- earlier expansion, or is for a clearly lower level. Neither of the two can.
local function comesBefore(a, b)
	local function opens(inst)
		local stage, expansion
		for _, v in ipairs(inst.variants or {}) do
			if not stage or v.reqState < stage then stage = v.reqState end
			if not expansion or v.expansion < expansion then expansion = v.expansion end
		end
		return stage or 0, expansion or inst.expansion or 0
	end
	local stageA, expansionA = opens(a)
	local stageB, expansionB = opens(b)
	if stageA ~= stageB then return stageA < stageB end
	if expansionA ~= expansionB then return expansionA < expansionB end
	return (a.targetLevel or 0) + 3 <= (b.targetLevel or 0)
end

-- Works out the plan. bosses: the instance's boss list (for the order); requirements: what lets
-- you in, still missing (rows of J.LoadStatus). inTier(q): whether a quest is this tab's (Onyxia
-- and Naxxramas are in two expansions).
local function build(plan, prog, bosses, requirements, inTier, inst, players)
	local states, leads = prog.states, prog.leads
	local inThisTab = inTier
	-- A raid's quests for its other size (the page's difficulty tab), and what follows them.
	local function otherSize(q)
		return bit.band(q.flags, 256) ~= 0 and players and players > 10 or bit.band(q.flags, 512) ~= 0 and players and players <= 10
	end
	inTier = function (q)
		if not inThisTab(q) then return false end
		local cur = q
		for _ = 1, 10 do
			if not cur then break end
			if otherSize(cur) and not (states[q.id] == Q.ACTIVE or states[q.id] == Q.COMPLETE) then return false end
			cur = plan.quests[cur.prev]
		end
		return true
	end
	local log = readLog()
	local order = {}
	for i, b in ipairs(bosses or {}) do order[b.key] = i end

	local names = {}
	for id, q in pairs(plan.quests) do names[id] = q.name end
	local out = {
		names = names,            -- quest id -> name
		before = { places = {}, dungeons = {}, bring = {}, ready = {}, entry = {}, toDo = 0 },
		inside = { people = {}, bosses = {}, rest = {}, later = {}, left = 0, done = 0 },
		handIn = { places = {}, count = 0, elsewhere = {}, elsewhereCount = 0 },
		again = { lines = {} },
		trade = { groups = {}, count = 0, ready = 0 },
		later = {}, locked = {}, done = {},
		total = 0,
	}

	-- Where someone stands, as a heading; an item found out there has no place of its own.
	local function placeOf(who)
		return who and (J.NonEmpty(who.where) or who.kind == "I" and "Starts from an item") or "Elsewhere"
	end
	local function place(into, name)
		for _, p in ipairs(into) do if p.name == name then return p end end
		local p = { name = name, rows = {} }
		table.insert(into, p)
		return p
	end

	for _, id in ipairs(plan.order) do countGoals(plan.quests[id], states[id], log) end

	-- A quest whose earlier one is in the plan and still to do comes up with that one.
	local function follows(q)
		return plan.quests[q.prev] and states[q.prev] ~= Q.DONE
	end

	-- What lets you in: the quests and items still missing.
	for _, r in ipairs(requirements or {}) do
		if not r.have and not r.optional and r.kind ~= "L" then
			local entry = { req = r }
			if r.kind == "Q" and plan.quests[r.id] then
				entry.quest, entry.state, entry.lead = plan.quests[r.id], states[r.id], leads[r.id]
			end
			table.insert(out.before.entry, entry)
		end
	end
	local entryQuest = {}
	for _, e in ipairs(out.before.entry) do if e.quest then entryQuest[e.quest.id] = true end end

	-- Whether a quest is part of what can be done on the coming visit: 1 in the log, 2 to pick up.
	local coming = {}
	for _, id in ipairs(plan.order) do
		local q, state = plan.quests[id], states[id]
		if q.kind == 1 and inTier(q) and bit.band(q.flags, J.TRADE_IN) == 0 then
			if mine(state) then coming[id] = 1
			elseif state == Q.AVAILABLE then coming[id] = 2
			elseif state == Q.PREREQ and leads[id] and not leads[id].visit
				and (leads[id].state == Q.AVAILABLE or mine(leads[id].state)) then coming[id] = 2 end
		end
	end
	-- One whose line goes through another instance first isn't for the coming visit.
	local far = {}
	for id in pairs(coming) do
		if coming[id] == 2 and leads[id] and #leads[id].through > 0 then far[id] = true end
	end
	-- The next one of a line that's offered inside, by someone the one before ends with in there.
	local after = {}
	local grew = true
	while grew do
		grew = false
		for _, id in ipairs(plan.order) do
			local n = plan.quests[id]
			local q = plan.quests[n.prev]
			if q and coming[q.id] and q.endIn and not coming[id] and states[id] == Q.PREREQ and n.startIn and n.kind == 1
				and inTier(n) and bit.band(n.flags, J.TRADE_IN) == 0 then
				coming[id], after[id], far[id] = 3, q, far[q.id]
				grew = true
			end
		end
	end

	-- What a quest wants from other instances: before going in here when that one comes first,
	-- else before it can be handed in.
	local function fromElsewhere(q)
		for _, g in ipairs(q.goals) do
			local there = g.elsewhere and not g.done and J.Instance(g.elsewhere)
			if there then
				local first = comesBefore(there, inst)
				local p = place(first and out.before.dungeons or out.handIn.elsewhere, there.name)
				p.instance = there
				table.insert(p.rows, { quest = q, goal = g })
				if first then out.before.toDo = out.before.toDo + 1 else out.handIn.elsewhereCount = out.handIn.elsewhereCount + 1 end
			end
		end
	end

	local lowInside = {} -- quests that start in there, for a higher level
	-- A boss to kill: goals, what quests need of it; drops, the quests an item of it starts.
	local bossRows = {}
	local function bossRow(key)
		bossRows[key] = bossRows[key] or { boss = key, goals = {}, drops = {}, done = true }
		return bossRows[key]
	end
	for _, id in ipairs(plan.order) do
		local q, state, lead = plan.quests[id], states[id], leads[id]
		local own = q.kind == 1 and inTier(q)
		if own and bit.band(q.flags, J.TRADE_IN) ~= 0 then
			-- Trade-ins: with what you have towards each. Only the rank you're at of a ranked one.
			if state == Q.DONE and bit.band(q.flags, 4) == 0 then
				table.insert(out.done, q)
			elseif state == Q.AVAILABLE or state == Q.REPUTATION or mine(state) then
				local giver = mine(state) and q.ender or q.giver
				local title = giver.name .. (giver.where ~= "" and (", " .. giver.where) or "")
				local ready = state ~= Q.REPUTATION
				for _, g in ipairs(q.goals) do ready = ready and g.done end
				table.insert(place(out.trade.groups, title).rows, { quest = q, state = state, ready = ready })
				out.trade.count = out.trade.count + 1
				if ready then out.trade.ready = out.trade.ready + 1 end
			end
		elseif own then
			out.total = out.total + 1
			if state == Q.DONE then
				table.insert(out.done, q)
			elseif state == Q.ERA then
				table.insert(out.later, q)
			elseif state == Q.LOCKED or state == Q.REPUTATION or state == Q.SKILL then
				table.insert(out.locked, { quest = q, state = state })
			elseif not entryQuest[id] and not (state == Q.LOW_LEVEL and follows(q)) then
				-- Before: to pick up out there, or to finish there.
				if (state == Q.AVAILABLE or state == Q.LOW_LEVEL) and not q.startIn then
					local low = state == Q.LOW_LEVEL
					table.insert(place(out.before.places, placeOf(q.giver)).rows, { quest = q, low = low, giver = q.giver })
					if not low then out.before.toDo = out.before.toDo + 1 end
				elseif state == Q.LOW_LEVEL then
					table.insert(lowInside, { quest = q, low = true, who = q.giver, starts = true })
				elseif state == Q.PREREQ and lead and not lead.visit then
					local first = plan.quests[lead.id]
					local giver = lead.giver or (first and first.giver)
					local low = lead.state == Q.LOW_LEVEL
					if lead.state == Q.ERA then
						table.insert(out.later, q)
					elseif lead.state == Q.LOCKED or lead.state == Q.PREREQ or lead.state == Q.DONE then
						table.insert(out.locked, { quest = q, state = state, lead = lead })
					else
						-- One already in the log is carried on where it's handed in.
						if first and mine(lead.state) then giver = first.ender end
						local row = { quest = q, low = low, lead = lead, leadName = lead.name or (first and first.name), giver = giver }
						table.insert(place(out.before.places, placeOf(giver)).rows, row)
						if not low then out.before.toDo = out.before.toDo + 1 end
					end
				elseif state == Q.ACTIVE then
					local outside
					for _, g in ipairs(q.goals) do if not g.inside and not g.elsewhere and not g.done then outside = true end end
					if outside and not q.startIn then
						table.insert(place(out.before.places, "Finish before you go in").rows, { quest = q, finish = true, giver = q.giver })
						out.before.toDo = out.before.toDo + 1
					elseif not q.startIn or #q.goals > 0 then
						table.insert(out.before.ready, q)
					end
				end

				-- What a quest that starts inside wants brought along.
				if q.startIn and (state == Q.AVAILABLE or state == Q.ACTIVE) then
					for _, g in ipairs(q.goals) do
						if g.kind == "I" and not g.inside and not g.elsewhere then table.insert(out.before.bring, { quest = q, goal = g }) end
					end
				end

				-- After: finished, and handed in out there.
				if state == Q.COMPLETE and not q.endIn then
					table.insert(place(out.handIn.places, placeOf(q.ender)).rows, { quest = q, next = q.next ~= 0 and plan.quests[q.next] or nil })
					out.handIn.count = out.handIn.count + 1
				end
			end
		end

		-- Inside.
		if far[id] then
			table.insert(out.inside.later, { quest = q, after = after[id], lead = lead,
				leadName = lead and (lead.name or plan.quests[lead.id] and plan.quests[lead.id].name) })
		elseif coming[id] then
			if not entryQuest[id] then fromElsewhere(q) end
			local waiting = coming[id] ~= 1
			local counted = false
			local function add(list, row)
				row.quest = row.quest or q
				table.insert(list, row)
				if row.done then out.inside.done = out.inside.done + 1 else out.inside.left = out.inside.left + 1 end
				counted = true
			end
			local goalsInside = 0
			for _, g in ipairs(q.goals) do if g.inside then goalsInside = goalsInside + 1 end end
			local canStart = state == Q.AVAILABLE or coming[id] == 3
			if q.startIn and canStart then
				add(out.inside.people, { who = q.giver, starts = true, after = after[id] })
				-- The bosses that drop the item that starts it.
				for _, d in ipairs(q.drops or {}) do
					if d.boss and d.instance == inst.id and order[d.boss] then table.insert(bossRow(d.boss).drops, q) end
				end
			end
			for _, g in ipairs(q.goals) do
				if g.inside then
					local keys = {}
					if g.boss and order[g.boss] then table.insert(keys, g.boss) end
					for _, m in ipairs(g.more or {}) do
						if m.instance == inst.id and order[m.boss] then table.insert(keys, m.boss) end
					end
					if #keys > 0 then
						for _, key in ipairs(keys) do
							local row = bossRow(key)
							table.insert(row.goals, { quest = q, goal = g, waiting = waiting and not (q.startIn and canStart) })
							if not g.done then row.done = false end
						end
						counted = true
					elseif not (q.startIn and canStart) then
						-- A quest's creatures and things of one kind are one thing to do.
						local last = out.inside.rest[#out.inside.rest]
						if last and last.quest == q then
							table.insert(last.goals, g)
							if not g.done and last.done then
								last.done = false
								out.inside.done, out.inside.left = out.inside.done - 1, out.inside.left + 1
							end
						else
							add(out.inside.rest, { goals = { g }, done = g.done, waiting = waiting })
						end
					end
				end
			end
			-- Handed in inside: someone to find, unless they gave it too and are listed already.
			if q.endIn and not (q.startIn and canStart and (q.ender == q.giver or goalsInside == 0)) then
				add(out.inside.people, { who = q.ender, starts = false, waiting = waiting and not q.startIn, after = after[id],
					ready = state == Q.COMPLETE })
			end
		end
	end

	-- Quests that only lead to another one of the instance, with nothing to do in there themselves,
	-- are shown with the one they lead to (its "steps first"), not in rows of their own.
	local furthest = {}
	for _, p in ipairs(out.before.places) do
		for _, row in ipairs(p.rows) do
			if row.lead then
				local n = furthest[row.lead.id]
				if not n or row.lead.steps > n then furthest[row.lead.id] = row.lead.steps end
			end
		end
	end
	for i = #out.before.places, 1, -1 do
		local p = out.before.places[i]
		for r = #p.rows, 1, -1 do
			local row = p.rows[r]
			local q = row.quest
			local inThere = q.startIn or q.endIn
			for _, g in ipairs(q.goals) do inThere = inThere or g.inside end
			local further = furthest[row.lead and row.lead.id or q.id]
			if not inThere and not row.finish and further and further > (row.lead and row.lead.steps or 0) then
				table.remove(p.rows, r)
				if not row.low then out.before.toDo = out.before.toDo - 1 end
			end
		end
		if #p.rows == 0 then table.remove(out.before.places, i) end
	end

	-- The place with the most to pick up first; those you're too low for after the others.
	for i, p in ipairs(out.before.places) do
		p.open, p.at = 0, i
		for r, row in ipairs(p.rows) do
			row.at = r
			if not row.low then p.open = p.open + 1 end
		end
		table.sort(p.rows, function (a, b)
			if (a.low or false) ~= (b.low or false) then return b.low end
			return a.at < b.at
		end)
	end
	table.sort(out.before.places, function (a, b)
		if a.open ~= b.open then return a.open > b.open end
		return a.at < b.at
	end)

	-- Those you're too low for after the others, and not counted.
	for _, row in ipairs(lowInside) do table.insert(out.inside.people, row) end

	-- Bosses in the order of the boss list.
	for _, row in pairs(bossRows) do
		table.insert(out.inside.bosses, row)
		-- One that only drops a quest is counted as that quest, to pick up.
		if #row.goals == 0 then
			row.done = false
		elseif row.done then
			out.inside.done = out.inside.done + 1
		else
			out.inside.left = out.inside.left + 1
		end
		if #row.drops > 0 then row.done = false end
	end
	table.sort(out.inside.bosses, function (a, b) return order[a.boss] < order[b.boss] end)

	-- Lines that need another visit after the coming one.
	for _, line in ipairs(plan.lines) do
		local alive = true
		for _, id in ipairs(line) do
			local s = states[id]
			if s == Q.ERA or s == Q.LOCKED or s == nil then alive = false end
		end
		if alive then
			local parts = stretches(line, plan, states)
			local left = 0
			for _, p in ipairs(parts) do
				if p.inside and not p.done then left = left + 1 end
			end
			-- The coming visit covers the first one left, unless something has to be handed in first.
			local current
			for _, id in ipairs(line) do
				if states[id] ~= Q.DONE then current = id break end
			end
			local handFirst = current and states[current] == Q.COMPLETE and not plan.quests[current].endIn
			-- Not yet: one the character is too low for.
			local now = current and states[current]
			local ready = now == Q.AVAILABLE or now == Q.PREREQ and leads[current]
				and (leads[current].state == Q.AVAILABLE or mine(leads[current].state)) or mine(now)
			local more = left - ((handFirst or left == 0) and 0 or 1)
			local last
			for _, id in ipairs(line) do if plan.quests[id] then last = plan.quests[id] end end
			if ready and more > 0 and inTier(last) then
				table.insert(out.again.lines, { quest = last, parts = parts, more = more, handFirst = handFirst })
			end
		end
	end
	table.sort(out.again.lines, function (a, b)
		if a.more ~= b.more then return a.more < b.more end
		return a.quest.id < b.quest.id
	end)
	return out
end

-----------------------------------------
-- for the pages

-- The plan of an instance on a tier's tab, for a group of this many players: done(plan), nil when the server doesn't have it.
function J.LoadQuestPlan(inst, tier, bosses, requirements, done, players)
	if not J.Has(J.HELLO_QUEST_STEPS) then done(nil) return end
	local function try(again)
		loadSteps(inst, function (plan)
			if not plan then done(nil) return end
			loadProgress(inst, function (prog)
				if not prog then done(nil) return end
				-- The quests changed since (a profession learned): once more from the start.
				if prog.stamp ~= plan.stamp then
					steps[inst.id], progress[inst.id] = nil, nil
					if again then try(false) else done(nil) end
					return
				end
				done(build(plan, prog, bosses, requirements, function (q) return J.InTier(inst, tier, q.level) end, inst, players))
			end)
		end)
	end
	try(true)
end

-- The step to open on: inside while you're in there; else hand in, then pick up, then the rest.
function J.QuestPlanStep(plan, inThere)
	if inThere and plan.inside.left > 0 then return "inside" end
	if plan.handIn.count > 0 then return "handIn" end
	if plan.before.toDo > 0 or #plan.before.entry > 0 then return "before" end
	if plan.inside.left > 0 then return "inside" end
	if #plan.again.lines > 0 then return "again" end
	return "before"
end

-- The step that lists any of some quests (a set of ids): inside when there's something to do for
-- them in there by now, else where they're picked up; nil when they're on neither.
function J.QuestPlanStepFor(plan, ids)
	local waiting = false
	local function toDo(quest, done, wait)
		if not ids[quest.id] then return false end
		waiting = true
		return not done and not wait
	end
	for _, b in ipairs(plan.inside.bosses) do
		for _, g in ipairs(b.goals) do
			if toDo(g.quest, g.goal.done, g.waiting) then return "inside" end
		end
	end
	for _, list in ipairs({ plan.inside.rest, plan.inside.people }) do
		for _, r in ipairs(list) do
			if toDo(r.quest, r.done, r.waiting) then return "inside" end
		end
	end
	for _, p in ipairs(plan.before.places) do
		for _, r in ipairs(p.rows) do
			if ids[r.quest.id] then return "before" end
		end
	end
	return waiting and "inside" or nil
end
