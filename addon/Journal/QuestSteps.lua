-- The Quests tab of a dungeon or raid, step by step: what to do before going in, inside, what to
-- hand in, which quest lines take another run, and the trade-ins, each under a box with its count
-- (the plan itself is worked out in QuestPlan.lua). Clicking a quest opens its objectives, pay and
-- rewards; nothing about those is asked before that. Also the short row of the same steps on the
-- Overview.

local J = Journal
local Q = J.QUEST
local setShown = J.SetShown

local GOLD = { 1, 0.82, 0 }
local GREY = { 0.69, 0.69, 0.69 }
local WHITE = { 1, 1, 1 }
local RED = { 1, 0.42, 0.42 }
local GREEN = { 0.37, 0.88, 0.37 }
local BLUE = { 0.5, 0.75, 1 }

local SKULL = "Interface\\AddOns\\Journal\\Skull"
local TICK = "Interface\\RaidFrame\\ReadyCheck-Ready"
local BOX = "Interface\\Buttons\\UI-CheckBox-Up"
local TAKE = "Interface\\GossipFrame\\AvailableQuestIcon"
local HAND = "Interface\\GossipFrame\\ActiveQuestIcon"

local STEPS = { "before", "inside", "handIn", "again", "trade" }
local TITLES = { before = "Before", inside = "Inside", handIn = "Hand in", again = "Another run", trade = "Trade-ins" }

local function hex(c) return string.format("|cff%02x%02x%02x", math.floor(c[1] * 255), math.floor(c[2] * 255), math.floor(c[3] * 255)) end
local function plural(n, one, many) return n .. " " .. (n == 1 and one or many) end

-- What a quest needs besides a group, after its name.
local function tags(q)
	local parts = {}
	if bit.band(q.flags, 1) ~= 0 then table.insert(parts, "Daily") end
	if bit.band(q.flags, 2) ~= 0 then table.insert(parts, "Weekly") end
	if bit.band(q.flags, 16) ~= 0 then table.insert(parts, "Heroic") end
	if bit.band(q.flags, 256) ~= 0 then table.insert(parts, "10 player") end
	if bit.band(q.flags, 512) ~= 0 then table.insert(parts, "25 player") end
	if bit.band(q.flags, 64) ~= 0 then table.insert(parts, "Class quest") end
	return #parts > 0 and (" |cff9d9d9d(" .. table.concat(parts, ", ") .. ")|r") or ""
end

local function whoText(who)
	if who.name == "" then return end
	return "|cffffd200" .. who.name .. "|r" .. (who.where ~= "" and (", " .. who.where) or "")
end

-- Works out the plan of the page's instance.
function J.QuestPlanFor(ctx, done)
	local st = ctx.status and ctx.status.inst == ctx.inst.id and ctx.status.value or nil
	local reqs = st and st.requirements[ctx.variant.id]
	J.LoadQuestPlan(ctx.inst, J.view.tier, ctx.bosses, reqs, function (plan)
		if plan then plan.lockedStage = J.IsLocked(ctx.variant) and ctx.variant.reqState or nil end
		done(plan)
	end, ctx.variant.players)
end

-- The steps worth a box: the first three always, the others when there's anything in them.
local function stepsOf(plan)
	local out = {}
	for _, key in ipairs(STEPS) do
		if key == "again" and #plan.again.lines == 0 or key == "trade" and plan.trade.count == 0 then
			-- left out
		else
			table.insert(out, key)
		end
	end
	return out
end

-- What a step's box says under its title.
local function summary(plan, key)
	if key == "before" then
		if plan.lockedStage or #plan.before.entry > 0 then return hex(RED) .. "You can't enter yet|r" end
		local ready = #plan.before.ready
		if plan.before.toDo > 0 then
			return plan.before.toDo .. " to do" .. (ready > 0 and (", " .. ready .. " ready") or "")
		end
		if ready > 0 then return hex(GREEN) .. "All picked up|r" end
		return hex(GREY) .. "Nothing to do|r"
	elseif key == "inside" then
		local left, done = plan.inside.left, plan.inside.done
		if left == 0 then return done > 0 and (hex(GREEN) .. "All done|r") or (hex(GREY) .. "Nothing to do|r") end
		if done > 0 then return left .. " left, " .. done .. " done" end
		return plural(left, "thing", "things") .. " to do"
	elseif key == "handIn" then
		if plan.handIn.count == 0 then
			if plan.handIn.elsewhereCount > 0 then return plural(#plan.handIn.elsewhere, "dungeon", "dungeons") .. " left first" end
			return hex(GREY) .. "Nothing yet|r"
		end
		return hex(GREEN) .. plan.handIn.count .. " to hand in|r"
	elseif key == "again" then
		return plural(#plan.again.lines, "quest line", "quest lines")
	end
	if plan.trade.ready > 0 then return hex(GREEN) .. plan.trade.ready .. " ready|r of " .. plan.trade.count end
	return plan.trade.count .. " in all"
end

local function countOf(plan, key)
	if key == "before" then return plan.before.toDo + #plan.before.entry end
	if key == "inside" then return plan.inside.left end
	if key == "handIn" then return plan.handIn.count end
	if key == "again" then return #plan.again.lines end
	return plan.trade.count
end

-- What to do next, in a few words, for the Overview.
function J.QuestNextWords(plan)
	if plan.lockedStage then return hex(RED) .. "unlock progression stage " .. plan.lockedStage .. "|r" end
	local e = plan.before.entry[1]
	if e then
		local name = e.quest and e.quest.name or e.req.kind == "I" and GetItemInfo(e.req.id) or e.req.name
		return hex(RED) .. "you need " .. name .. " to get in|r"
	end
	if plan.handIn.count > 0 then
		local p = plan.handIn.places[1]
		return "hand in " .. plural(#p.rows, "quest", "quests") .. " in " .. p.name
	end
	if plan.before.toDo > 0 then
		for _, p in ipairs(plan.before.places) do
			local n = 0
			for _, row in ipairs(p.rows) do if not row.low and not row.finish then n = n + 1 end end
			if n > 0 and p.name ~= "Elsewhere" and p.name ~= "Starts from an item" then
				return "pick up " .. plural(n, "quest", "quests") .. " in " .. p.name
			end
		end
		return plural(plan.before.toDo, "thing", "things") .. " to do outside"
	end
	if plan.inside.left > 0 then return plural(plan.inside.left, "thing", "things") .. " to do inside" end
end

-----------------------------------------
-- boxes (both pages')

local function makeBox(parent, height)
	local b = CreateFrame("Button", nil, parent)
	b:SetHeight(height)
	b:SetBackdrop({ bgFile = "Interface\\Buttons\\WHITE8X8", edgeFile = "Interface\\Buttons\\WHITE8X8", edgeSize = 1 })
	function b:Mark(selected)
		self.selected = selected
		if selected then
			self:SetBackdropColor(0.29, 0.21, 0.05, 0.95)
			self:SetBackdropBorderColor(1, 0.82, 0, 1)
		else
			self:SetBackdropColor(0.08, 0.07, 0.04, 0.9)
			self:SetBackdropBorderColor(0.42, 0.35, 0.14, 1)
		end
	end
	b:SetScript("OnEnter", function (self) self:SetBackdropBorderColor(1, 0.82, 0, 1) end)
	b:SetScript("OnLeave", function (self) self:Mark(self.selected) end)
	b.title = b:CreateFontString(nil, "OVERLAY", "GameFontNormal")
	b.title:SetJustifyH("LEFT")
	b.line = b:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
	b.line:SetJustifyH("LEFT")
	return b
end

-- The Overview's row: one slim box per step with its count. Returns { frame, Set(plan) }; its
-- height is known before the plan is there.
local CHIP_TITLES = { before = "Before", inside = "Inside", handIn = "Hand in", again = "Again", trade = "Trade-ins" }
J.QUEST_CHIPS_HEIGHT = 24
function J.CreateQuestChips(parent)
	local row = { frame = CreateFrame("Frame", nil, parent) }
	row.frame:SetHeight(J.QUEST_CHIPS_HEIGHT)
	local pool = J.CreatePool(function ()
		local b = makeBox(row.frame, J.QUEST_CHIPS_HEIGHT)
		b.title:SetPoint("LEFT", b, "LEFT", 7, 0)
		b.line:SetPoint("RIGHT", b, "RIGHT", -7, 0)
		b.title:SetPoint("RIGHT", b.line, "LEFT", -4, 0)
		b.title:SetHeight(14)
		return b
	end)
	function row:Set(plan, width)
		pool:Reset()
		self.frame:SetWidth(width)
		if not plan then return end
		local keys = stepsOf(plan)
		local each = math.floor((width - 6 * (#keys - 1)) / #keys)
		for i, key in ipairs(keys) do
			local b = pool:Get()
			b:ClearAllPoints()
			b:SetPoint("TOPLEFT", self.frame, "TOPLEFT", (i - 1) * (each + 6), 0)
			b:SetWidth(each)
			b:Mark(false)
			b.title:SetText(CHIP_TITLES[key])
			local n = countOf(plan, key)
			b.line:SetText(n)
			local color = key == "before" and (plan.lockedStage or #plan.before.entry > 0) and RED or n == 0 and GREY or WHITE
			b.line:SetTextColor(color[1], color[2], color[3])
			b:SetScript("OnClick", function ()
				J.questStep = key
				J.Show({ tab = "quests" })
			end)
		end
	end
	return row
end

-----------------------------------------
-- the Quests tab

-- Where the player is: true when they're in the instance (either half of Blackrock Spire counts).
local inThere = {}
J.On("ZONE", function () inThere = {} end)
local function whetherInside(inst, done)
	if not IsInInstance() then done(false) return end
	if inThere.id then done(inThere.map == inst.map) return end
	-- One question, however many wait for it.
	local waiting = inThere.waiting
	if waiting then table.insert(waiting, { inst, done }) return end
	waiting = { { inst, done } }
	local asked = { waiting = waiting }
	inThere = asked
	J.Here(function (id)
		local here = id and J.Instance(id)
		if inThere == asked then inThere = { id = id or 0, map = here and here.map } end
		for _, w in ipairs(waiting) do w[2](here and here.map == w[1].map or false) end
	end)
end

local BAND, ROW, SUB = 21, 22, 14
local BOX_HEIGHT = 46
local CHAIN_LONG, CHAIN_SHOWN = 10, 8 -- a chain with more quests than this is folded, to about this many

-- Fills a pane with the steps: view.frame to show or hide, view:Refresh(ctx).
function J.CreateQuestSteps(pane)
	local view = { frame = CreateFrame("Frame", nil, pane), opened = {} }
	view.frame:SetAllPoints(pane)
	local frame = view.frame

	local boxes = J.CreatePool(function ()
		local b = makeBox(frame, BOX_HEIGHT)
		b.title:SetPoint("TOPLEFT", b, "TOPLEFT", 8, -8)
		b.title:SetPoint("RIGHT", b, "RIGHT", -4, 0)
		b.title:SetHeight(13)
		b.line:SetPoint("TOPLEFT", b.title, "BOTTOMLEFT", 0, -4)
		b.line:SetPoint("RIGHT", b, "RIGHT", -4, 0)
		b.line:SetHeight(12)
		return b
	end)

	local scroll = J.CreateScrollArea(frame)
	scroll:SetPoint("TOPLEFT", frame, "TOPLEFT", 0, -(BOX_HEIGHT + 8))
	scroll:SetPoint("BOTTOMRIGHT", frame, "BOTTOMRIGHT", -22, 0)
	scroll:SetScript("OnMouseWheel", function (self, delta)
		local max = math.max(0, self.content:GetHeight() - self:GetHeight())
		self:SetVerticalScroll(math.max(0, math.min(max, self:GetVerticalScroll() - delta * 60)))
	end)
	local c = scroll.content

	local empty = frame:CreateFontString(nil, "OVERLAY", "GameFontDisable")
	empty:SetPoint("TOP", frame, "TOP", 0, -80)
	empty:SetWidth(380)

	local bands = J.CreatePool(function ()
		local b = CreateFrame("Button", nil, c)
		b:SetHeight(BAND)
		if J.dragon then
			b.back = b:CreateTexture(nil, "BACKGROUND")
			b.back:SetAllPoints(b)
			b.back:SetTexture(0.2, 0.14, 0.04, 0.9)
			b.rule = b:CreateTexture(nil, "BORDER")
			b.rule:SetHeight(1)
			b.rule:SetPoint("BOTTOMLEFT", b, "BOTTOMLEFT")
			b.rule:SetPoint("BOTTOMRIGHT", b, "BOTTOMRIGHT")
			b.rule:SetTexture(1, 0.82, 0, 0.55)
		else
			J.CreateHeaderBand(b)
		end
		b.extra = b:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
		b.extra:SetPoint("RIGHT", b, "RIGHT", -6, 0)
		b.extra:SetTextColor(GREY[1], GREY[2], GREY[3])
		b.text = b:CreateFontString(nil, "OVERLAY", "GameFontNormal")
		b.text:SetPoint("LEFT", b, "LEFT", 6, 0)
		b.text:SetPoint("RIGHT", b.extra, "LEFT", -6, 0)
		b.text:SetHeight(13)
		b.text:SetJustifyH("LEFT")
		return b
	end)

	local rows = J.CreatePool(function ()
		local r = CreateFrame("Button", nil, c)
		r.icon = r:CreateTexture(nil, "ARTWORK")
		r.level = r:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
		r.level:SetPoint("TOPLEFT", r, "TOPLEFT", 22, -6)
		r.level:SetWidth(26)
		r.level:SetJustifyH("RIGHT")
		r.name = r:CreateFontString(nil, "OVERLAY", "GameFontHighlight")
		r.name:SetJustifyH("LEFT")
		r.name:SetHeight(13)
		r.sub = r:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
		r.sub:SetPoint("TOPLEFT", r.name, "BOTTOMLEFT", 0, -2)
		r.sub:SetJustifyH("LEFT")
		r.sub:SetHeight(12)
		r.right = r:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
		r.right:SetJustifyH("RIGHT")
		r.button = J.CreateButton(r, "", 44, 18)
		local hl = r:CreateTexture(nil, "HIGHLIGHT")
		hl:SetTexture("Interface\\QuestFrame\\UI-QuestTitleHighlight")
		hl:SetBlendMode("ADD")
		hl:SetVertexColor(1, 1, 1, 0.15)
		hl:SetAllPoints(r)
		r:SetScript("OnClick", function (self)
			if self.onClick then self.onClick() return end
			local q = self.quest
			if not q then return end
			if IsModifiedClick("CHATLINK") then
				local link = string.format("|cffffff00|Hquest:%d:%d|h[%s]|h|r", q.id, q.level or 0, q.name)
				if not ChatEdit_InsertLink(link) then ChatFrame_OpenChat(link) end
				return
			end
			local key = self.key
			view.open = view.open ~= key and key or nil
			view:Render()
		end)
		-- The whole line where it was cut short.
		r:SetScript("OnEnter", function (self)
			if not self.tip then return end
			GameTooltip:SetOwner(self, "ANCHOR_TOPLEFT")
			GameTooltip:SetText(self.tip[1], 1, 0.82, 0, 1, true)
			for i = 2, #self.tip do GameTooltip:AddLine(self.tip[i], 1, 1, 1, true) end
			GameTooltip:Show()
		end)
		r:SetScript("OnLeave", function () GameTooltip:Hide() end)
		return r
	end)

	local texts = J.CreatePool(function ()
		local fs = c:CreateFontString(nil, "OVERLAY", "GameFontHighlight")
		fs:SetJustifyH("LEFT")
		fs:SetJustifyV("TOP")
		return fs
	end)

	local items = J.CreatePool(function ()
		local b = J.CreateItemButton(c, 24)
		b:SetScript("OnEnter", function (self)
			if not self.entry then return end
			J.ShowItemTooltip(self, self.entry)
			if self.choice then GameTooltip:AddLine("One of these rewards, your choice.", 0.8, 0.8, 0.8) end
			GameTooltip:Show()
		end)
		b:SetScript("OnLeave", function () GameTooltip:Hide() end)
		b:SetScript("OnClick", function (self)
			if self.entry then J.HandleItemClick(self.entry, GetItemInfo(self.entry), select(3, GetItemInfo(self.entry))) end
		end)
		return b
	end)

	-- The parts of a quest line, side by side.
	local stops = J.CreatePool(function ()
		local s = makeBox(c, 60)
		s:EnableMouse(false)
		s.title:SetPoint("TOPLEFT", s, "TOPLEFT", 7, -6)
		s.title:SetPoint("RIGHT", s, "RIGHT", -4, 0)
		s.title:SetHeight(13)
		s.line:SetPoint("TOPLEFT", s.title, "BOTTOMLEFT", 0, -3)
		s.line:SetJustifyV("TOP")
		return s
	end)

	local y, width

	local function band(text, extra, toggle)
		if y > 0 then y = y + 6 end
		local b = bands:Get()
		b:ClearAllPoints()
		b:SetPoint("TOPLEFT", c, "TOPLEFT", 0, -y)
		b:SetWidth(width)
		b.extra:SetText(extra or "")
		b.text:SetText(text)
		b:SetScript("OnClick", toggle)
		b:EnableMouse(toggle and true or false)
		y = y + BAND + 1
		return b
	end

	-- A band that opens and closes what's under it; true when open.
	local function fold(key, text)
		local open = view.opened[key]
		band(text, open and "Hide" or "Show", function ()
			view.opened[key] = not open or nil
			view:Render()
		end)
		return open
	end

	local chainOf

	-- What's under an opened quest: objectives, pay, rewards, its chain.
	local function openQuest(q)
		local mine = view.serial
		local waiting = true
		local again = false
		local detail, info
		local function arrived() if not waiting and mine == view.serial and frame:IsVisible() and not again then again = true ; view:Render() end end
		J.LoadQuestDetail(q.id, function (d) detail = d or false ; arrived() end)
		J.LoadQuestInfo(q.id, function (i) info = i or false ; arrived() end)
		waiting = false

		local lines = {}
		if detail == nil or info == nil then
			table.insert(lines, "Loading...")
		else
			if detail and detail.objectives ~= "" then table.insert(lines, detail.objectives) end
			for _, g in ipairs(q.goals) do
				if g.kind ~= "E" and g.name ~= "" then
					table.insert(lines, "|cffffd200-|r " .. g.name .. (g.done and ("  " .. hex(GREEN) .. "done|r")
						or (g.count > 1 or g.have) and ("  " .. hex(GOLD) .. (g.have or 0) .. "/" .. g.count .. "|r") or ""))
				end
			end
			local from, to = whoText(q.giver), whoText(q.ender)
			if from then table.insert(lines, hex(GREY) .. (q.giver.kind == "I" and "Starts from" or "From") .. "|r " .. from) end
			if to and q.ender ~= q.giver then table.insert(lines, hex(GREY) .. "Hand in to|r " .. to) end
			if info then
				local pay = {}
				if info.xp and info.xp > 0 then table.insert(pay, J.Number(info.xp) .. " XP") end
				if info.money and info.money > 0 then table.insert(pay, J.Money(info.money)) end
				if #pay > 0 then table.insert(lines, "|cffffd200Pays|r " .. table.concat(pay, "  ")) end
			end
			if #lines == 0 then table.insert(lines, "Nothing more is known about it.") end
		end
		local fs = texts:Get()
		fs:ClearAllPoints()
		fs:SetPoint("TOPLEFT", c, "TOPLEFT", 52, -y)
		fs:SetWidth(width - 62)
		fs:SetText(table.concat(lines, "\n"))
		y = y + fs:GetStringHeight() + 6
		if info then
			local list = {}
			for _, it in ipairs(info.rewards) do table.insert(list, { id = it.id, n = it.n }) end
			for _, it in ipairs(info.choices) do table.insert(list, { id = it.id, n = it.n, choice = true }) end
			local x = 52
			for i, it in ipairs(list) do
				local _, _, quality = GetItemInfo(it.id)
				if not quality then J.QueryItem(it.id) end
				local b = items:Get()
				b.entry, b.choice = it.id, it.choice
				b:SetItem(J.ItemIcon(it.id), quality, it.n)
				b:ClearAllPoints()
				b:SetPoint("TOPLEFT", c, "TOPLEFT", x, -y)
				x = x + 28
				if x > width - 28 and list[i + 1] then x, y = 52, y + 28 end
			end
			if #list > 0 then y = y + 30 end
		end
		if info and info.chain then chainOf(q, info) end
	end

	-- One line. o: indent, icon, iconSize, quest, key, level, name, color, sub, right, rightColor, button, onButton, onClick, red, tip;
	-- below: put right under the name when the two don't fit.
	local function row(o)
		local r = rows:Get()
		r.quest, r.key, r.tip, r.onClick = o.quest, o.key or o.quest and o.quest.id, o.tip, o.onClick
		r:ClearAllPoints()
		r:SetPoint("TOPLEFT", c, "TOPLEFT", 0, -y)
		r:SetWidth(width)
		-- What doesn't fit after the name goes below it.
		if o.below and o.right then
			r.name:SetWidth(0)
			r.name:SetText(o.name .. (o.quest and o.name == o.quest.name and tags(o.quest) or ""))
			r.right:SetWidth(0)
			r.right:SetText(o.right)
			if 53 + r.name:GetStringWidth() + 14 + r.right:GetStringWidth() > width then
				o.sub, o.right = o.right .. (o.sub and (". " .. o.sub) or ""), nil
			end
		end
		local height = ROW + (o.sub and SUB or 0)
		r:SetHeight(height)
		local size = o.iconSize or 16
		r.icon:SetSize(size, size)
		r.icon:ClearAllPoints()
		r.icon:SetPoint("CENTER", r, "TOPLEFT", (o.indent or 0) + 12, -ROW / 2)
		if o.icon then r.icon:SetTexture(o.icon) r.icon:Show() else r.icon:Hide() end
		r.icon:SetVertexColor(1, 1, 1)
		if o.red then r.icon:SetVertexColor(1, 0.4, 0.4) end

		local x = (o.indent or 0) + 26
		if o.level and o.level > 0 then
			local color = o.red and { r = RED[1], g = RED[2], b = RED[3] } or GetQuestDifficultyColor and GetQuestDifficultyColor(o.level)
				or { r = 1, g = 0.82, b = 0 }
			r.level:SetText("[" .. o.level .. "]")
			r.level:SetTextColor(color.r, color.g, color.b)
			r.level:Show()
			x = 53
		else
			r.level:Hide()
		end

		local edge = -6
		if o.button then
			r.button:SetText(o.button)
			local w = math.max(40, r.button:GetFontString():GetStringWidth() + 18)
			r.button:SetWidth(w)
			r.button:ClearAllPoints()
			r.button:SetPoint("TOPRIGHT", r, "TOPRIGHT", -4, -2)
			r.button:SetScript("OnClick", o.onButton)
			r.button:Show()
			edge = -(w + 12)
		else
			r.button:Hide()
		end
		r.right:ClearAllPoints()
		r.right:SetPoint("TOPRIGHT", r, "TOPRIGHT", edge, -6)
		-- Rows are used again: a width set before would cut the new text short before it's measured.
		r.right:SetWidth(0)
		r.right:SetText(o.right or "")
		local rc = o.rightColor or o.red and RED or GREY
		r.right:SetTextColor(rc[1], rc[2], rc[3])

		-- The name first; who it's from gets what's left, down to a third.
		local room = width - x + edge - 8
		local rightWidth = math.min(r.right:GetStringWidth(), room)
		r.name:SetWidth(0)
		r.name:SetText(o.quest and o.name == o.quest.name and (o.name .. tags(o.quest)) or o.name)
		local nameWidth = r.name:GetStringWidth()
		if nameWidth + rightWidth > room then rightWidth = math.max(room - nameWidth, math.min(rightWidth, math.floor(room / 3))) end
		r.right:SetWidth(rightWidth + 1)
		r.right:SetHeight(12)
		r.name:SetWidth(room - rightWidth)
		r.name:ClearAllPoints()
		r.name:SetPoint("TOPLEFT", r, "TOPLEFT", x, -5)
		local nc = o.red and RED or o.color or WHITE
		r.name:SetTextColor(nc[1], nc[2], nc[3])
		if o.sub then
			r.sub:SetText(o.sub)
			r.sub:SetWidth(width - x + edge - 4)
			r.sub:SetTextColor(GREY[1], GREY[2], GREY[3])
			r.sub:Show()
		else
			r.sub:Hide()
		end
		y = y + height
		if o.quest and view.open == r.key then
			y = y + 2
			openQuest(o.quest)
		end
	end

	local function mapButton(o, kind, id, contact)
		if contact and contact.kind ~= "I" and contact.kind ~= "-" and contact.where ~= "" and J.Has(J.HELLO_MAP_PINS) then
			o.button, o.onButton = "Map", function () J.ShowOnMap(kind, id) end
		end
		return o
	end

	-- The part of a long chain to show: early on the later quests are folded away, further along the
	-- earlier ones.
	local function chainPart(n, current)
		if n <= CHAIN_LONG then return 1, n end
		current = current or n
		if current <= n / 2 then return 1, math.max(CHAIN_SHOWN, current + 2) end
		return math.min(n - CHAIN_SHOWN + 1, current - 2), n
	end

	-- A quest's whole chain: what's done, the one to do now with its way there, and the rest.
	function chainOf(q, info)
		local current
		for i, part in ipairs(info.chain) do
			if not current and part.state ~= Q.DONE then current = i end
		end
		local fs = texts:Get()
		fs:ClearAllPoints()
		fs:SetPoint("TOPLEFT", c, "TOPLEFT", 52, -(y + 4))
		fs:SetWidth(width - 62)
		fs:SetText("|cffffd200The whole chain|r  " .. hex(GREY) .. plural(#info.chain, "quest", "quests") .. "|r")
		y = y + fs:GetStringHeight() + 8
		local n = #info.chain
		local first, last = chainPart(n, current)
		local fold = "chain" .. q.id
		local open = view.opened[fold]
		local function more()
			local count = n - (last - first + 1)
			row({ indent = 44, icon = open and "Interface\\Buttons\\UI-MinusButton-Up" or "Interface\\Buttons\\UI-PlusButton-Up", color = BLUE,
				name = open and "Show fewer quests" or ("Show " .. count .. " more " .. (count == 1 and "quest" or "quests")),
				onClick = function ()
					view.opened[fold] = not open or nil
					view:Render()
				end })
		end
		if first > 1 then more() end
		for i = open and 1 or first, open and n or last do
			local part = info.chain[i]
			local done = part.state == Q.DONE
			local o = { indent = 44, icon = done and TICK or BOX, iconSize = done and 14 or 18, color = GREY,
				name = i .. ". " .. part.name .. (part.id == q.id and "  (this quest)" or "") }
			if i == current then
				o.icon, o.iconSize, o.color = part.state == Q.COMPLETE and HAND or TAKE, nil, GOLD
				if part.state == Q.COMPLETE then
					o.right = "Ready to hand in"
				elseif part.state == Q.ACTIVE then
					o.right = "In your quest log"
				else
					o.right = part.giver.name .. (part.giver.where ~= "" and (", " .. part.giver.where) or "")
				end
				o.rightColor = WHITE
				if part.state == Q.COMPLETE or part.state == Q.ACTIVE then
					if J.Has(J.HELLO_MAP_PINS) then o.button, o.onButton = "Map", function () J.ShowOnMap("T", part.id) end end
				else
					mapButton(o, "Q", part.id, part.giver)
				end
			end
			row(o)
		end
		if last < n then more() end
		if info.splits and (open or last == n) then row({ indent = 44, name = "Then it goes on as " .. info.splits .. " separate quests.", color = GREY }) end
		y = y + 6
	end

	-- "Collect 10 Fractured Elemental Shards": the first quest of the ones to do before this one.
	local function leadText(lead, name)
		local names = {}
		for _, id in ipairs(lead.through or {}) do
			local there = J.Instance(id)
			if there then table.insert(names, there.name) end
		end
		local way = ""
		if #names > 0 then
			local last = table.remove(names)
			way = ". Goes through " .. (#names > 0 and (table.concat(names, ", ") .. " and ") or "") .. last
		end
		local more = way == "" and lead.steps > 1 and (", then " .. (lead.steps - 1) .. " more") or ""
		return "First: " .. (name or "an earlier quest") .. more .. way
	end

	-- What quests want from other instances, one band each, with a way there.
	local function elsewhere(list, title)
		for _, p in ipairs(list) do
			band(title .. p.name)
			-- The same thing for several quests in one line.
			local seen, order = {}, {}
			for _, r in ipairs(p.rows) do
				local k = r.goal.entry > 0 and (r.goal.entry .. ":" .. r.goal.count) or ("q" .. r.quest.id)
				if not seen[k] then
					seen[k] = { row = r, names = {}, ids = {} }
					table.insert(order, seen[k])
				end
				table.insert(seen[k].names, r.quest.name)
				seen[k].ids[r.quest.id] = true
			end
			for _, m in ipairs(order) do
				local r, g = m.row, m.row.goal
				local boss = g.boss and g.instance == p.instance.id and g.boss or nil
				local what, sub = J.GoalText(r.quest, g), "For " .. table.concat(m.names, ", ")
				row({ icon = boss and SKULL or BOX, iconSize = boss and 22 or 18, quest = r.quest, key = r.quest.id .. "e" .. g.entry,
					name = what, sub = sub, tip = { what, sub }, button = boss and "Show boss" or "Show",
					onButton = function ()
						if not boss then J.questWanted = { instance = p.instance.id, ids = m.ids } end
						J.OpenInstance(p.instance.id, { boss = boss, tab = boss and "loot" or "quests" })
					end })
			end
		end
	end

	local render = {}

	function render.before(plan)
		-- What lets you in.
		if plan.lockedStage or #plan.before.entry > 0 then
			band("To enter")
			if plan.lockedStage then
				row({ icon = "Interface\\LFGFrame\\UI-LFG-ICON-LOCK", name = "Progression stage " .. plan.lockedStage,
					right = "You are at stage " .. (J.state or 0), red = true })
			end
			for _, e in ipairs(plan.before.entry) do
				local q, req = e.quest, e.req
				if q then
					local lead = e.state == Q.PREREQ and e.lead or nil
					local first = lead and lead.steps > 0
					local giver = q.giver
					if first and lead.giver then giver = lead.giver end
					local sub = first and leadText(lead, lead.name or plan.names[lead.id]) or nil
					if q.note then sub = sub and (sub .. ". " .. q.note) or q.note end
					local o = { icon = e.state == Q.COMPLETE and HAND or TAKE, quest = q, level = q.level, name = q.name, sub = sub,
						right = giver.name .. (giver.where ~= "" and (", " .. giver.where) or "") }
					if e.state == Q.ACTIVE then o.right = "In your quest log" end
					if e.state == Q.COMPLETE then o.right = "Ready to hand in" end
					if e.state == Q.LOW_LEVEL then o.right, o.red = "Needs level " .. q.minLevel, true end
					mapButton(o, "Q", first and lead.id or q.id, giver)
					row(o)
					for _, g in ipairs(q.goals) do
						local g_ = { icon = g.done and TICK or g.boss and SKULL or BOX, iconSize = g.done and 14 or g.boss and 20 or 18,
							name = J.GoalText(q, g), color = g.done and GREY or nil,
							right = g.have and g.count > 1 and (g.have .. "/" .. g.count) or nil }
						if g.boss and g.instance > 0 and not g.done then
							local there = J.Instance(g.instance)
							g_.right = there and there.name or nil
							g_.button, g_.onButton = "Show boss", function ()
								J.OpenInstance(g.instance, { boss = g.boss, tab = "loot" })
							end
						end
						row(g_)
					end
				else
					row({ icon = BOX, iconSize = 18, name = (req.kind == "A" and "Achievement: " or req.kind == "Q" and "Complete the quest " or "Carry ")
						.. (req.kind == "I" and GetItemInfo(req.id) or req.name), right = "How to get it: Overview", button = "Overview",
						onButton = function () J.Show({ tab = "overview" }) end })
				end
			end
		end

		elsewhere(plan.before.dungeons, "First, in ")

		for _, p in ipairs(plan.before.places) do
			local n = 0
			for _, r in ipairs(p.rows) do if not r.low then n = n + 1 end end
			band(p.name, n > 0 and (n .. (p.rows[1].finish and " to finish" or " to pick up")) or nil)
			for _, r in ipairs(p.rows) do
				local q = r.quest
				local o = { icon = r.finish and BOX or TAKE, iconSize = r.finish and 18 or nil, quest = q, level = q.level, name = q.name,
					right = r.giver and r.giver.name or "", sub = q.note }
				if r.lead then
					o.name = q.name .. tags(q) .. "  " .. hex(BLUE) .. plural(r.lead.steps, "step", "steps") .. " first|r"
					o.sub = leadText(r.lead, r.leadName) .. (q.note and (". " .. q.note) or "")
				end
				if r.finish then
					local parts = {}
					for _, g in ipairs(q.goals) do
						if not g.inside and not g.elsewhere then table.insert(parts, J.GoalText(q, g) .. (g.have and (" " .. g.have .. "/" .. g.count) or "")) end
					end
					o.sub = table.concat(parts, ", ")
				end
				if r.low then
					o.red, o.sub = true, nil
					o.right = "Needs level " .. q.minLevel
				else
					mapButton(o, "Q", r.lead and r.lead.id or q.id, r.giver)
				end
				o.tip = { q.name, r.giver and r.giver.name ~= "" and ((r.giver.kind == "I" and "Starts from " or "From ") .. r.giver.name) or nil }
				if r.lead then table.insert(o.tip, o.sub) end
				row(o)
			end
		end

		if #plan.before.bring > 0 then
			band("Bring with you")
			for _, b in ipairs(plan.before.bring) do
				local g = b.goal
				row({ icon = g.done and TICK or BOX, iconSize = g.done and 14 or 18, name = g.name .. "  " .. hex(g.done and GREEN or GOLD)
					.. (g.have or 0) .. "/" .. g.count .. "|r", sub = "For " .. b.quest.name })
			end
		end

		if #plan.before.ready > 0 and fold("ready", "Ready: " .. #plan.before.ready .. " in your quest log") then
			for _, q in ipairs(plan.before.ready) do row({ icon = TICK, iconSize = 14, quest = q, level = q.level, name = q.name, color = GREY }) end
		end
		if #plan.locked > 0 and fold("locked", "Not available to you now: " .. #plan.locked) then
			for _, l in ipairs(plan.locked) do
				local q = l.quest
				local why = "Not available to you now"
				if l.state == Q.REPUTATION then why = "Needs more reputation"
				elseif l.state == Q.SKILL then why = "Needs " .. (q.skill or "a higher skill")
				elseif l.lead then
					local name = l.lead.id ~= q.id and (l.lead.name or plan.names[l.lead.id])
					why = name and ("Needs " .. name) or "Needs an earlier quest"
				end
				row({ icon = "Interface\\LFGFrame\\UI-LFG-ICON-LOCK", quest = q, level = q.level, name = q.name, color = GREY, right = why })
			end
		end
		if #plan.later > 0 and fold("later", "Later progression stage: " .. #plan.later) then
			for _, q in ipairs(plan.later) do
				row({ icon = "Interface\\LFGFrame\\UI-LFG-ICON-LOCK", quest = q, level = q.level, name = q.name, color = GREY, right = q.giver.where })
			end
		end
		if #plan.done > 0 and fold("done", "Done: " .. #plan.done) then
			for _, q in ipairs(plan.done) do row({ icon = TICK, iconSize = 14, quest = q, level = q.level, name = q.name, color = GREY }) end
		end
	end

	-- Where the item that starts a quest comes from.
	local function dropText(q, bossName)
		local names = {}
		for _, d in ipairs(q.drops or {}) do
			if d.how == "M" then return "Drops from many creatures in here" end
			if d.how == "G" then return "In here: " .. d.name end
			local there = d.boss and d.instance ~= J.view.instance and J.Instance(d.instance)
			if there then return "Drops in " .. there.name end
			local name = d.boss and bossName[d.boss] or d.name
			if name then table.insert(names, name) end
		end
		return #names > 0 and ("Drops from " .. table.concat(names, " or ")) or "Drops or lies in here"
	end

	function render.inside(plan)
		local bossName = {}
		for _, b in ipairs(view.bosses or {}) do bossName[b.key] = b.name end
		if #plan.inside.people > 0 then
			band("Pick up or finish in here")
			for _, p in ipairs(plan.inside.people) do
				local q = p.quest
				local found = p.who.kind == "I"
				local o = { quest = q, key = q.id .. (p.starts and "s" or "e"), level = q.level, name = q.name, right = p.who.name,
					icon = p.starts and TAKE or HAND, sub = q.note }
				if found then o.right, o.below = dropText(q, bossName), true end
				if not p.starts then
					if not p.ready then o.icon, o.iconSize = BOX, 18 end
					o.name = "Find " .. p.who.name
					o.right, o.sub = nil, "For " .. q.name
				end
				if p.after then o.sub = "After " .. p.after.name end
				if p.waiting then o.right, o.color = "Not picked up yet", GREY end
				if p.low then
					o.red, o.sub, o.below = true, nil, nil
					o.right = "Needs level " .. q.minLevel
				end
				row(o)
			end
		end
		if #plan.inside.bosses > 0 then
			band("Bosses you need", "in boss order")
			for _, b in ipairs(plan.inside.bosses) do
				local quests, seen, what, waiting = {}, {}, {}, true
				for _, g in ipairs(b.goals) do
					if not seen[g.quest.id] then
						seen[g.quest.id] = true
						table.insert(quests, g.quest.name)
					end
					if not g.waiting then waiting = false end
					if g.goal.kind == "I" then
						table.insert(what, g.goal.name .. (g.goal.count > 1 and (" " .. (g.goal.have or 0) .. "/" .. g.goal.count) or ""))
					end
				end
				local parts, starts = {}, {}
				if #quests > 0 then
					table.insert(parts, "For " .. table.concat(quests, ", ") .. (#what > 0 and (": " .. table.concat(what, ", ")) or ""))
				end
				for _, q in ipairs(b.drops) do table.insert(starts, q.name) end
				if #starts > 0 then
					table.insert(parts, "Drops the start of " .. table.concat(starts, ", "))
					waiting = false
				end
				local sub = table.concat(parts, ". ")
				row({ icon = b.done and TICK or SKULL, iconSize = b.done and 14 or 22, quest = b.goals[1] and b.goals[1].quest or b.drops[1], key = "b" .. b.boss,
					name = bossName[b.boss] or "", color = (b.done or waiting) and GREY or nil, sub = sub,
					right = waiting and not b.done and "Not picked up yet" or nil, tip = { bossName[b.boss] or "", sub } })
			end
		end
		if #plan.inside.rest > 0 then
			band("Finish this inside")
			for _, w in ipairs(plan.inside.rest) do
				local q, parts, from = w.quest, {}, {}
				for _, g in ipairs(w.goals) do
					local text = (g.kind == "E" or g.name == "") and q.name or g.name
					if g.count > 1 or g.have and g.have > 0 and not g.done then
						text = text .. " " .. hex(g.done and GREEN or GOLD) .. (g.have or (g.done and g.count or 0)) .. "/" .. g.count .. "|r"
					end
					table.insert(parts, text)
					if g.source then table.insert(from, g.source) end
				end
				local name = table.concat(parts, ", ")
				local plain = 0
				for _, g in ipairs(w.goals) do plain = plain + #g.name + 6 end
				if #parts > 1 and plain > 56 then
					-- Too much for one line: the quest, then each thing under it.
					row({ icon = w.done and TICK or BOX, iconSize = w.done and 14 or 18, quest = q, key = q.id .. "r", name = q.name,
						color = (w.done or w.waiting) and GREY or nil, right = w.waiting and not w.done and "Not picked up yet" or nil })
					for i, g in ipairs(w.goals) do
						row({ name = "- " .. parts[i], color = (g.done or w.waiting) and GREY or nil, right = g.source and ("From " .. g.source) or nil })
					end
				else
					local sub = #from > 0 and ("From " .. table.concat(from, ", ")) or nil
					if name ~= q.name then sub = "For " .. q.name .. (sub and (". " .. sub) or "") end
					row({ icon = w.done and TICK or BOX, iconSize = w.done and 14 or 18, quest = q, key = q.id .. "r", name = name,
						color = (w.done or w.waiting) and GREY or nil, sub = sub, tip = { name, sub },
						right = w.waiting and not w.done and "Not picked up yet" or nil })
				end
			end
		end
		if #plan.inside.later > 0 and fold("laterInside", "Later in a quest line: " .. #plan.inside.later) then
			for _, l in ipairs(plan.inside.later) do
				local q = l.quest
				row({ icon = BOX, iconSize = 18, quest = q, key = q.id .. "l", level = q.level, name = q.name, color = GREY,
					sub = l.after and ("After " .. l.after.name) or leadText(l.lead, l.leadName) })
			end
		end
		if y == 0 then view:Note("Nothing to do in here for you right now.") end
	end

	function render.handIn(plan)
		if plan.handIn.count == 0 then view:Note("Nothing to hand in yet. Finished quests show up here, by where they're handed in.") end
		for _, p in ipairs(plan.handIn.places) do
			band(p.name, #p.rows .. " to hand in")
			for _, r in ipairs(p.rows) do
				local q = r.quest
				row(mapButton({ icon = HAND, quest = q, level = q.level, name = q.name, right = q.ender.name,
					sub = r.next and (hex(BLUE) .. "Opens the next part: " .. r.next.name .. "|r") or nil }, "T", q.id, q.ender))
			end
		end
		elsewhere(plan.handIn.elsewhere, "Before you can hand in: ")
	end

	-- What a stretch of a quest line comes down to: a title and up to three things.
	local function stopText(s, run)
		local title
		if s.inside then
			title = "Run " .. run
		else
			for _, p in ipairs(s.parts) do
				local who = p.kind == "end" and p.q.ender or p.kind == "start" and p.q.giver
				if who and who.where ~= "" then title = who.where break end
			end
			title = title or "Outside"
		end
		local lines, seen = {}, {}
		local function say(text)
			if text and text ~= "" and not seen[text] then
				seen[text] = true
				table.insert(lines, text)
			end
		end
		for _, p in ipairs(s.parts) do
			if p.kind == "goal" then
				for _, g in ipairs(p.q.goals) do if g.inside == s.inside then say(J.GoalText(p.q, g)) end end
			elseif p.kind == "end" then
				say((s.inside and "Find " or "Hand in to ") .. p.q.ender.name)
			end
		end
		if #lines == 0 then
			for _, p in ipairs(s.parts) do
				if p.kind == "start" then say((s.inside and p.q.giver.kind == "I" and "Find " or "Take ") .. p.q.name) end
			end
		end
		if #lines > 3 then
			local more = #lines - 2
			lines = { lines[1], lines[2], "and " .. more .. " more" }
		end
		return title, table.concat(lines, "\n")
	end

	function render.again(plan)
		for _, line in ipairs(plan.again.lines) do
			band(line.quest.name, plural(line.more, "more run", "more runs"))
			y = y + 4
			-- Finished stretches in one, the rest one box each, up to four in a row.
			local list, run, wasInside, past = {}, 0, false, 0
			for _, s in ipairs(line.parts) do
				if s.inside and not wasInside then run = run + 1 end
				wasInside = s.inside
				if s.done then
					past = run
				else
					local title, text = stopText(s, run)
					table.insert(list, { title = title, text = text })
				end
			end
			if past > 0 then table.insert(list, 1, { title = past == 1 and "Run 1" or ("Runs 1-" .. past), text = hex(GREEN) .. "Done|r", past = true }) end
			local perRow = #list <= 4 and #list or (#list <= 6 and 3 or 4)
			local each = math.floor((width - 6 * (perRow - 1)) / perRow)
			local current = list[1] and list[1].past and 2 or 1
			for from = 1, #list, perRow do
				local tallest, boxesHere = 0, {}
				for i = from, math.min(from + perRow - 1, #list) do
					local b = stops:Get()
					b:ClearAllPoints()
					b:SetPoint("TOPLEFT", c, "TOPLEFT", (i - from) * (each + 6), -y)
					b:SetWidth(each)
					b:Mark(i == current)
					b.title:SetText(list[i].title)
					b.line:SetWidth(each - 12)
					b.line:SetText(list[i].text)
					tallest = math.max(tallest, b.line:GetStringHeight())
					table.insert(boxesHere, b)
				end
				for _, b in ipairs(boxesHere) do b:SetHeight(tallest + 30) end
				y = y + tallest + 36
			end
		end

		-- What the next visit after this one takes, all lines together.
		local shown = false
		for _, line in ipairs(plan.again.lines) do
			local skip = not line.handFirst
			local before
			for _, s in ipairs(line.parts) do
				if s.inside and not s.done then
					if skip then
						skip = false
					else
						before = s
						break
					end
				end
			end
			for _, p in ipairs(before and before.parts or {}) do
				if p.kind == "goal" then
					for _, g in ipairs(p.q.goals) do
						if g.inside then
							if not shown then
								shown = true
								band("On that next run", #plan.again.lines > 1 and "all quest lines together" or nil)
							end
							row({ icon = g.boss and SKULL or BOX, iconSize = g.boss and 22 or 18, quest = p.q, key = "n" .. p.q.id .. g.name,
								name = J.GoalText(p.q, g), sub = J.GoalText(p.q, g) ~= p.q.name and ("For " .. p.q.name) or nil })
						end
					end
				end
			end
		end
	end

	function render.trade(plan)
		for _, group in ipairs(plan.trade.groups) do
			band(group.name)
			for _, t in ipairs(group.rows) do
				local q, parts = t.quest, {}
				for _, g in ipairs(q.goals) do
					table.insert(parts, hex(g.done and GREEN or GREY) .. g.name .. " " .. (g.have or 0) .. "/" .. g.count .. "|r")
				end
				local need = table.concat(parts, ", ")
				local long = #q.goals > 1
				row({ icon = t.ready and HAND or BOX, iconSize = not t.ready and 18 or nil, quest = q, name = q.reward and q.reward.name or q.name,
					sub = long and need or nil, right = t.state == Q.REPUTATION and "Needs more reputation" or not long and need or "",
					rightColor = GREY, tip = { q.name } })
			end
		end
	end

	-- A line of grey text where there's nothing to list.
	function view:Note(text)
		local fs = texts:Get()
		fs:ClearAllPoints()
		fs:SetPoint("TOPLEFT", c, "TOPLEFT", 8, -(y + 12))
		fs:SetWidth(width - 16)
		fs:SetText(hex(GREY) .. text .. "|r")
		y = y + fs:GetStringHeight() + 20
	end

	function view:Render()
		local plan = self.plan
		self.serial = (self.serial or 0) + 1
		boxes:Reset() bands:Reset() rows:Reset() texts:Reset() items:Reset() stops:Reset()
		y, width = 0, math.max(200, scroll:GetWidth() - 8)
		if not plan then return end
		local keys = stepsOf(plan)
		local known = false
		for _, key in ipairs(keys) do if key == self.step then known = true end end
		if not known then self.step = "before" end

		local nothing = plan.total == 0 and plan.trade.count == 0 and #plan.before.entry == 0 and not plan.lockedStage
		setShown(empty, nothing)
		if nothing then
			empty:SetText("No quests for you here.")
			scroll:SetContentHeight(1)
			return
		end
		local full = frame:GetWidth()
		local each = math.floor((full - 6 * (#keys - 1)) / #keys)
		for i, key in ipairs(keys) do
			local b = boxes:Get()
			b:ClearAllPoints()
			b:SetPoint("TOPLEFT", frame, "TOPLEFT", (i - 1) * (each + 6), 0)
			b:SetWidth(each)
			b:Mark(key == self.step)
			b.title:SetText((key ~= "trade" and (i .. ". ") or "") .. TITLES[key])
			b.line:SetText(summary(plan, key))
			b:SetScript("OnClick", function ()
				PlaySound("igCharacterInfoTab")
				view.step, view.open, view.guessed, view.wanted = key, nil, nil, nil
				scroll:ScrollToTop()
				view:Render()
			end)
		end
		render[self.step](plan)
		if y == 0 then self:Note(self.step == "before" and "Nothing to do before you go in." or "Nothing here.") end
		scroll:SetContentHeight(y)
	end

	-- Shows the page's instance; done(false) when the server doesn't have the steps.
	function view:Refresh(ctx, done)
		local key = ctx.inst.id .. ":" .. tostring(J.view.tier)
		self.asked = (self.asked or 0) + 1
		local mine = self.asked
		if self.key ~= key then
			self.key, self.step, self.open, self.plan, self.wanted = key, nil, nil, nil, nil
			self.opened = {}
			scroll:ScrollToTop()
		end
		if J.questStep then self.step, self.open, self.guessed, J.questStep = J.questStep, nil, nil, nil end
		-- Sent here for a quest of another dungeon's page: on the step that lists it.
		if J.questWanted then
			if J.questWanted.instance == ctx.inst.id then self.step, self.open, self.wanted = nil, nil, J.questWanted.ids end
			J.questWanted = nil
		end
		self.bosses = ctx.bosses
		J.QuestPlanFor(ctx, function (plan)
			if mine ~= self.asked then return end
			if not plan then
				if done then done(self.plan and true or false) end
				return
			end
			whetherInside(ctx.inst, function (inside)
				if mine ~= self.asked then return end
				self.plan = plan
				-- What lets you in comes a moment later than the rest, and can change where to start.
				local status = ctx.status and ctx.status.inst == ctx.inst.id or false
				if self.wanted then
					self.step, self.guessed, self.wanted = J.QuestPlanStepFor(plan, self.wanted), nil, nil
				end
				if not self.step or self.guessed and status then
					self.step, self.guessed = J.QuestPlanStep(plan, inside), not status
				end
				if done then done(true) end
				self:Render()
			end)
		end)
	end

	-- Opened again later, or somewhere else: on the step that fits then.
	function view:Forget() self.key = nil end
	J.On("ZONE", function () view:Forget() end)
	-- The journal closed (not the whole interface hidden, as by the full-screen map): it opens where
	-- it was left, and if that's here, on the step that fits by then. What's open to you is asked
	-- afresh too: reputation and professions change that without the quest log showing it.
	JournalFrame:HookScript("OnHide", function (self)
		if self:IsShown() then return end
		J.ForgetQuestProgress()
		view:Forget()
	end)
	return view
end
