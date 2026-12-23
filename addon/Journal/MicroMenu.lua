-- Right-clicks on the micro menu: the Dungeon Finder's button opens the Dungeons tab, DragonUI's Pets &
-- Mounts button the Mounts tab (a left-click the Pets) and the character's the Appearances tab, where
-- mod-transmog-plus adds one. Clicking again closes the journal.

local J = Journal

local waiting = CreateFrame("Frame")
waiting:Hide()

-- window: the name of the client's own window for the button, if it has one.
local function rightClick(button, section, hint, window)
	if not button then return end
	-- Hooks, never SetScript: the button's own click stays its own.
	button:HookScript("OnMouseUp", function (self, which)
		if which ~= "RightButton" or not MouseIsOver(self) or not J.HasSection(section) then return end
		waiting.section = section
		waiting.shown = J.frame:IsShown() and J.view.section == section
		waiting.window = window and _G[window]
		waiting.open = waiting.window and waiting.window:IsShown()
		waiting:Show()
	end)
	button:HookScript("OnEnter", function ()
		if not J.HasSection(section) or not GameTooltip:IsShown() then return end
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
rightClick(CharacterMicroButton, "appearances", "appearances", "CharacterFrame")

local collections = CollectionsMicroButton
if collections then
	rightClick(collections, "mounts", "mounts")
	-- Its click calls ToggleCollectionsJournal() without saying which of the two it wants.
	collections:HookScript("PreClick", function () J.clickedSection = "pets" end)
	collections:HookScript("PostClick", function () J.clickedSection = nil end)
end
