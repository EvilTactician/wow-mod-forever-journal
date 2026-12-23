-- Right-clicking the Dungeon Finder's micro button opens the Dungeons tab, or closes it.

local J = Journal

local button = LFDMicroButton
if button then
	local waiting = CreateFrame("Frame")
	waiting:Hide()
	-- A frame later: whatever else the click does is done by then. Should the client count a right-click
	-- as one on the Dungeon Finder, that has opened, and closed the journal.
	waiting:SetScript("OnUpdate", function (self)
		self:Hide()
		if LFDParentFrame and LFDParentFrame:IsShown() and not self.finder then HideUIPanel(LFDParentFrame) end
		if self.shown then
			J.frame:Hide()
		else
			J.OpenSection("dungeons")
		end
	end)
	-- Hooks, never SetScript: the button's own click stays the client's.
	button:HookScript("OnMouseUp", function (self, which)
		if which ~= "RightButton" or not MouseIsOver(self) then return end
		waiting.finder = LFDParentFrame and LFDParentFrame:IsShown()
		waiting.shown = J.frame:IsShown() and J.view.section == "dungeons"
		waiting:Show()
	end)
	button:HookScript("OnEnter", function ()
		if not GameTooltip:IsShown() then return end
		GameTooltip:AddLine("Right-click: dungeon journal", 0.1, 1, 0.1)
		GameTooltip:Show()
	end)
end
