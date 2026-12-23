-- A dungeon's map on its page: the floor's picture, which opens the world map on it, over a bar with
-- the floor's name (a list of them all) and arrows to the next.

local J = Journal

local WIDE, HIGH = 1002, 668 -- what the 12 tiles show of their 1024 by 768
local TILE = 256
local BAR = 26

-- onFloor(floor) runs when the player picks another floor.
function J.CreateMapView(parent, onFloor)
	local view = CreateFrame("Frame", nil, parent)

	local map = CreateFrame("Button", nil, view)
	map:SetPoint("TOPLEFT", view, "TOPLEFT", 0, 0)
	local tiles = {}
	for i = 1, 12 do
		tiles[i] = map:CreateTexture(nil, "ARTWORK")
		tiles[i]:SetTexCoord(0, i % 4 == 0 and (WIDE - 3 * TILE) / TILE or 1, 0, i > 8 and (HIGH - 2 * TILE) / TILE or 1)
	end
	local edge = CreateFrame("Frame", nil, map)
	edge:SetPoint("TOPLEFT", map, "TOPLEFT", -2, 2)
	edge:SetPoint("BOTTOMRIGHT", map, "BOTTOMRIGHT", 2, -2)
	edge:SetBackdrop({ edgeFile = "Interface\\Tooltips\\UI-Tooltip-Border", edgeSize = 12 })
	edge:SetBackdropBorderColor(0.7, 0.6, 0.35, 1)
	edge:EnableMouse(false)

	local bar = CreateFrame("Frame", nil, view)
	bar:SetPoint("TOPLEFT", map, "BOTTOMLEFT", 0, -3)
	bar:SetPoint("TOPRIGHT", map, "BOTTOMRIGHT", 0, -3)
	bar:SetHeight(BAR)
	local ground = bar:CreateTexture(nil, "BACKGROUND")
	ground:SetAllPoints(bar)
	ground:SetTexture(0, 0, 0, 0.6)

	local function pick(floor)
		view:SetFloor(floor)
		onFloor(floor)
	end

	local function arrow(step)
		local b = J.CreateButton(bar, "", 24, 20)
		local glyph = b:CreateTexture(nil, "OVERLAY")
		glyph:SetTexture("Interface\\ChatFrame\\ChatFrameExpandArrow")
		glyph:SetSize(10, 12)
		glyph:SetPoint("CENTER", b, "CENTER", 0, 0)
		if step < 0 then glyph:SetTexCoord(1, 0, 0, 1) end
		b:SetScript("OnClick", function ()
			local floors = J.MapFloors(view.id)
			pick((view.floor - 1 + step) % floors + 1)
		end)
		return b
	end
	local back, forward = arrow(-1), arrow(1)
	back:SetPoint("LEFT", bar, "LEFT", 4, 0)
	forward:SetPoint("RIGHT", bar, "RIGHT", -4, 0)

	local name = CreateFrame("Button", nil, bar)
	name:SetHeight(BAR)
	name:SetPoint("CENTER", bar, "CENTER", 0, 0)
	name.text = name:CreateFontString(nil, "OVERLAY", "GameFontNormal")
	name.text:SetPoint("LEFT", name, "LEFT", 0, 0)
	name.arrow = name:CreateTexture(nil, "OVERLAY")
	name.arrow:SetTexture("Interface\\ChatFrame\\ChatFrameExpandArrow")
	name.arrow:SetTexCoord(0, 1, 1, 1, 0, 0, 1, 0) -- turned to point down
	name.arrow:SetSize(12, 10)
	name.arrow:SetPoint("LEFT", name.text, "RIGHT", 5, 0)
	name:SetScript("OnEnter", function (self) if J.MapFloors(view.id) > 1 then self.text:SetTextColor(1, 1, 1) end end)
	name:SetScript("OnLeave", function (self) self.text:SetTextColor(1, 0.82, 0) end)
	name:SetScript("OnClick", function (self)
		if J.MapFloors(view.id) < 2 then return end
		J.ToggleMenu(self, function ()
			local items = {}
			for floor = 1, J.MapFloors(view.id) do
				table.insert(items, { text = J.MapFloorName(view.id, floor), checked = floor == view.floor,
					func = function () pick(floor) end })
			end
			return items
		end)
	end)

	map:SetScript("OnEnter", function (self)
		edge:SetBackdropBorderColor(1, 0.82, 0, 1)
		GameTooltip:SetOwner(self, "ANCHOR_RIGHT")
		GameTooltip:SetText(J.MapFloorName(view.id, view.floor) or view.title, 1, 1, 1)
		GameTooltip:AddLine("Click to open the map", 0.1, 1, 0.1)
		GameTooltip:Show()
	end)
	map:SetScript("OnLeave", function ()
		edge:SetBackdropBorderColor(0.7, 0.6, 0.35, 1)
		GameTooltip:Hide()
	end)
	map:SetScript("OnClick", function ()
		-- The client may turn out to lack the map: then the page goes without it.
		if not J.ShowDungeonMap(view.id, view.floor) and not J.HasDungeonMap(view.id) then J.Fire("STATUS") end
	end)

	function view:SetFloor(floor)
		self.floor = floor
		for i = 1, 12 do tiles[i]:SetTexture(J.MapTile(self.id, floor, i)) end
		local floors = J.MapFloors(self.id)
		name.text:SetText((J.MapFloorName(self.id, floor) or self.title)
			.. (floors > 1 and ("  |cffa0a0a0" .. floor .. " of " .. floors .. "|r") or ""))
		name:SetWidth((name.text:GetStringWidth() or 0) + (floors > 1 and 17 or 0))
	end

	-- Shows a map as wide as given; returns how high the view is with it.
	function view:SetMap(id, title, floor, width)
		self.id, self.title = id, title
		local scale = width / WIDE
		local height = math.floor(HIGH * scale + 0.5)
		self:SetSize(width, height + 3 + BAR)
		map:SetSize(width, height)
		-- Whole pixels, so no seam shows between the tiles.
		local function at(tile, whole) return math.floor(math.min(tile * TILE, whole) * scale + 0.5) end
		for i = 1, 12 do
			local column, row = (i - 1) % 4, math.floor((i - 1) / 4)
			local x, y = at(column, WIDE), at(row, HIGH)
			tiles[i]:ClearAllPoints()
			tiles[i]:SetPoint("TOPLEFT", map, "TOPLEFT", x, -y)
			tiles[i]:SetSize(at(column + 1, WIDE) - x, at(row + 1, HIGH) - y)
		end
		J.SetShown(back, J.MapFloors(id) > 1)
		J.SetShown(forward, J.MapFloors(id) > 1)
		J.SetShown(name.arrow, J.MapFloors(id) > 1)
		self:SetFloor(floor)
		return self:GetHeight()
	end
	return view
end
