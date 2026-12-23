-- Right-clicks on the micro menu: the Dungeon Finder's button opens the Dungeons tab, DragonUI's Pets &
-- Mounts button the Mounts tab (a left-click the Pets) and the character's the Transmog tab, where
-- mod-transmog-plus adds one. Clicking again closes the journal.

local J = Journal

local waiting = CreateFrame("Frame")
waiting:Hide()

-- window: the name of the client's own window for the button, if it has one. leftHint: what a left-click
-- opens, where the button's own tooltip doesn't tell.
local function rightClick(button, section, hint, window, leftHint)
	if not button then return end
	-- Hooks, never SetScript: the button's own click stays its own. How things are is noted on the way
	-- down, as the client may act on the way up, before a hook there (the character's button does).
	button:HookScript("OnMouseDown", function (_, which)
		if which ~= "RightButton" then return end
		waiting.shown = J.frame:IsShown() and J.view.section == section
		waiting.window = window and _G[window]
		waiting.open = waiting.window and waiting.window:IsShown()
	end)
	button:HookScript("OnMouseUp", function (self, which)
		if which ~= "RightButton" or not MouseIsOver(self) or not J.HasSection(section) then return end
		waiting.section = section
		waiting:Show()
	end)
	button:HookScript("OnEnter", function ()
		if not J.HasSection(section) or not GameTooltip:IsShown() then return end
		if leftHint then GameTooltip:AddLine("Left-click: " .. leftHint, 0.1, 1, 0.1) end
		GameTooltip:AddLine("Right-click: " .. hint, 0.1, 1, 0.1)
		GameTooltip:Show()
	end)
end

-- A frame later: whatever else the click does is done by then. Should the client count a right-click as
-- one on the button, that has opened its window, and closed the journal.
waiting:SetScript("OnUpdate", function (self)
	self:Hide()
	if self.window and self.window:IsShown() and not self.open then HideUIPanel(self.window) end
	if self.shown then
		J.frame:Hide()
	else
		J.OpenSection(self.section)
	end
end)

rightClick(LFDMicroButton, "dungeons", "dungeon journal", "LFDParentFrame")
rightClick(CharacterMicroButton, "appearances", "transmog", "CharacterFrame")

local collections = CollectionsMicroButton
if collections then
	rightClick(collections, "mounts", "mounts", nil, "pets")
	-- Its click calls ToggleCollectionsJournal() without saying which of the two it wants.
	collections:HookScript("PreClick", function () J.clickedSection = "pets" end)
	collections:HookScript("PostClick", function () J.clickedSection = nil end)
end
