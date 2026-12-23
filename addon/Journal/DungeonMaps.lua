-- The world map's page of a dungeon or raid, opened from its page in the journal. Wrath's dungeon maps
-- are in every client, the older ones in a map patch (WDM, part of Project Reforged).

local J = Journal

-- Map id -> what SetMapByID takes for it.
local MAPS = {
	[33]=764, [34]=690, [36]=756, [43]=749, [47]=761, [48]=688, [70]=692, [90]=691,
	[109]=687, [129]=760, [189]=762, [209]=686, [229]=721, [230]=704, [249]=718, [269]=733,
	[289]=763, [309]=697, [329]=765, [349]=750, [369]=922, [389]=680, [409]=696, [429]=699,
	[469]=755, [509]=717, [531]=766, [532]=799, [533]=535, [534]=775, [540]=710, [542]=725,
	[543]=797, [544]=779, [545]=727, [546]=726, [547]=728, [548]=780, [550]=782, [552]=731,
	[553]=729, [554]=730, [555]=724, [556]=723, [557]=732, [558]=722, [560]=734, [564]=796,
	[565]=776, [568]=781, [574]=523, [575]=524, [576]=520, [578]=528, [580]=789, [585]=798,
	[595]=521, [599]=526, [600]=534, [601]=533, [602]=525, [603]=529, [604]=530, [608]=536,
	[615]=531, [616]=527, [619]=522, [624]=532, [631]=604, [632]=601, [649]=543, [650]=542,
	[658]=602, [668]=603, [724]=609,
}

local missing = {} -- those this client turned out not to have

function J.HasDungeonMap(map)
	return MAPS[map] ~= nil and not missing[map]
end

-- The journal's window sits above the world map's small window, and would cover it.
local STRATA = J.frame:GetFrameStrata()
local BELOW = { BACKGROUND = true, LOW = true, MEDIUM = true, HIGH = true }
local hooked = false
local function stepBehindMap()
	-- The full screen map is above it already.
	if not BELOW[WorldMapFrame:GetFrameStrata()] then return end
	if not hooked then
		hooked = true
		WorldMapFrame:HookScript("OnHide", function () J.frame:SetFrameStrata(STRATA) end)
	end
	J.frame:SetFrameStrata(WorldMapFrame:GetFrameStrata())
	J.frame:Lower()
end

-- Returns whether the map is on screen.
function J.ShowDungeonMap(map)
	local area = MAPS[map]
	if not area then return false end
	if not WorldMapFrame:IsShown() then
		-- Showing the map is protected in combat; turning the page of an open one isn't.
		if InCombatLockdown() then
			J.Print("the world map can't be opened from here in combat.")
			return false
		end
		-- Before the page is turned: opening it goes to the zone you're in.
		ShowUIPanel(WorldMapFrame)
	end
	SetMapByID(area)
	if (GetCurrentMapAreaID() or 0) - 1 ~= area then
		missing[map] = true
		SetMapToCurrentZone()
		J.Print("your game client has no map of this dungeon. The older dungeons' come with a map patch.")
		return false
	end
	stepBehindMap()
	return true
end
