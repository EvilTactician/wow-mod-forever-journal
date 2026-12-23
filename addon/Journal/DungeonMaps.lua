-- The world map's page of a dungeon or raid, opened from its page in the journal. Wrath's dungeon maps
-- are in every client, the older ones in a map patch (WDM, part of Project Reforged).

local J = Journal

-- Map id -> what SetMapByID takes for it, the folder its pictures are in, and how many floors it has.
-- terrain: the first of them is the land around, which the client numbers 0.
local MAPS = {
	[33] = { area = 764, file = "ShadowfangKeep", floors = 7 },
	[34] = { area = 690, file = "TheStockade", floors = 1 },
	[36] = { area = 756, file = "TheDeadmines", floors = 2 },
	[43] = { area = 749, file = "WailingCaverns", floors = 1 },
	[47] = { area = 761, file = "RazorfenKraul", floors = 1 },
	[48] = { area = 688, file = "BlackfathomDeeps", floors = 3 },
	[70] = { area = 692, file = "Uldaman", floors = 2 },
	[90] = { area = 691, file = "Gnomeregan", floors = 4 },
	[109] = { area = 687, file = "TheTempleOfAtalHakkar", floors = 3 },
	[129] = { area = 760, file = "RazorfenDowns", floors = 1 },
	[189] = { area = 762, file = "ScarletMonastery", floors = 4 },
	[209] = { area = 686, file = "ZulFarrak", floors = 1, terrain = true },
	[229] = { area = 721, file = "BlackrockSpire", floors = 7 },
	[230] = { area = 704, file = "BlackrockDepths", floors = 2 },
	[249] = { area = 718, file = "OnyxiasLair", floors = 1 },
	[269] = { area = 733, file = "CoTTheBlackMorass", floors = 1, terrain = true },
	[289] = { area = 763, file = "Scholomance", floors = 4 },
	[309] = { area = 697, file = "ZulGurub", floors = 1, terrain = true },
	[329] = { area = 765, file = "Stratholme", floors = 2 },
	[349] = { area = 750, file = "Maraudon", floors = 2 },
	[369] = { area = 922, file = "DeeprunTram", floors = 2 },
	[389] = { area = 680, file = "Ragefire", floors = 1 },
	[409] = { area = 696, file = "MoltenCore", floors = 1 },
	[429] = { area = 699, file = "DireMaul", floors = 6 },
	[469] = { area = 755, file = "BlackwingLair", floors = 4 },
	[509] = { area = 717, file = "RuinsofAhnQiraj", floors = 1, terrain = true },
	[531] = { area = 766, file = "AhnQiraj", floors = 3 },
	[532] = { area = 799, file = "Karazhan", floors = 17 },
	[533] = { area = 535, file = "Naxxramas", floors = 6 },
	[534] = { area = 775, file = "CoTMountHyjal", floors = 1, terrain = true },
	[540] = { area = 710, file = "TheShatteredHalls", floors = 1 },
	[542] = { area = 725, file = "TheBloodFurnace", floors = 1 },
	[543] = { area = 797, file = "HellfireRamparts", floors = 1 },
	[544] = { area = 779, file = "MagtheridonsLair", floors = 1 },
	[545] = { area = 727, file = "TheSteamvault", floors = 2 },
	[546] = { area = 726, file = "TheUnderbog", floors = 1 },
	[547] = { area = 728, file = "TheSlavePens", floors = 1 },
	[548] = { area = 780, file = "CoilfangReservoir", floors = 1 },
	[550] = { area = 782, file = "TempestKeep", floors = 1 },
	[552] = { area = 731, file = "TheArcatraz", floors = 3 },
	[553] = { area = 729, file = "TheBotanica", floors = 1 },
	[554] = { area = 730, file = "TheMechanar", floors = 2 },
	[555] = { area = 724, file = "ShadowLabyrinth", floors = 1 },
	[556] = { area = 723, file = "SethekkHalls", floors = 2 },
	[557] = { area = 732, file = "ManaTombs", floors = 1 },
	[558] = { area = 722, file = "AuchenaiCrypts", floors = 2 },
	[560] = { area = 734, file = "CoTHillsbradFoothills", floors = 1, terrain = true },
	[564] = { area = 796, file = "BlackTemple", floors = 8, terrain = true },
	[565] = { area = 776, file = "GruulsLair", floors = 1 },
	[568] = { area = 781, file = "ZulAman", floors = 1, terrain = true },
	[574] = { area = 523, file = "UtgardeKeep", floors = 3 },
	[575] = { area = 524, file = "UtgardePinnacle", floors = 2 },
	[576] = { area = 520, file = "TheNexus", floors = 1 },
	[578] = { area = 528, file = "Nexus80", floors = 4 },
	[580] = { area = 789, file = "SunwellPlateau", floors = 2, terrain = true },
	[585] = { area = 798, file = "MagistersTerrace", floors = 2 },
	[595] = { area = 521, file = "CoTStratholme", floors = 2, terrain = true },
	[599] = { area = 526, file = "Ulduar77", floors = 1 },
	[600] = { area = 534, file = "DrakTharonKeep", floors = 2 },
	[601] = { area = 533, file = "AzjolNerub", floors = 3 },
	[602] = { area = 525, file = "HallsofLightning", floors = 2 },
	[603] = { area = 529, file = "Ulduar", floors = 6, terrain = true },
	[604] = { area = 530, file = "Gundrak", floors = 1 },
	[608] = { area = 536, file = "VioletHold", floors = 1 },
	[615] = { area = 531, file = "TheObsidianSanctum", floors = 1, terrain = true },
	[616] = { area = 527, file = "TheEyeofEternity", floors = 1 },
	[619] = { area = 522, file = "Ahnkahet", floors = 1 },
	[624] = { area = 532, file = "VaultofArchavon", floors = 1 },
	[631] = { area = 604, file = "IcecrownCitadel", floors = 8 },
	[632] = { area = 601, file = "TheForgeofSouls", floors = 1 },
	[649] = { area = 543, file = "TheArgentColiseum", floors = 2 },
	[650] = { area = 542, file = "TheArgentColiseum", floors = 1 },
	[658] = { area = 602, file = "PitofSaron", floors = 1, terrain = true },
	[668] = { area = 603, file = "HallsofReflection", floors = 1 },
	[724] = { area = 609, file = "TheRubySanctum", floors = 1, terrain = true },
}

-- The floors of the patch's maps, which come without the client's DUNGEON_FLOOR_ texts. English only.
local FLOOR_NAMES = {
	ShadowfangKeep = {
		"The Courtyard", "Dining Hall", "The Vacant Den", "Lower Observatory", "Upper Observatory",
		"Archmage Arugal's Chamber", "The Wall Walk",
	},
	TheDeadmines = { "The Deadmines", "Ironclad Cove" },
	BlackfathomDeeps = { "The Pool of Ask'Ar", "Moonshrine Sanctum", "The Forgotten Pool" },
	Uldaman = { "Hall of the Keepers", "Khaz'Goroth's Seat" },
	Gnomeregan = { "The Hall of Gears", "The Dormitory", "Launch Bay", "Tinkers' Court" },
	TheTempleOfAtalHakkar = { "The Temple of Atal'Hakkar", "Great Hall", "The Pit of Refuse" },
	ScarletMonastery = { "Graveyard", "Library", "Armory", "Cathedral" },
	BlackrockSpire = {
		"Tazz'Alaor", "Skitterweb Tunnels", "Hordemar City", "Hall of Blackhand", "Dragonspire Hall",
		"The Rookery", "Blackrock Stadium",
	},
	BlackrockDepths = { "Detention Block", "Shadowforge City" },
	Scholomance = {
		"The Reliquary", "Chamber of Summoning", "The Headmaster's Study", "Barov Family Vault",
	},
	Stratholme = { "Crusader's Square", "The Gauntlet" },
	Maraudon = { "Caverns of Maraudon", "Zaetar's Grave" },
	DireMaul = {
		"Gordok Commons", "Capital Gardens", "Court of the Highborne", "Prison of Immol'Thar",
		"Warpwood Quarter", "The Shrine of Eldretharr",
	},
	BlackwingLair = { "Dragonmaw Garrison", "Halls of Strife", "Crimson Laboratories", "Nefarian's Lair" },
	AhnQiraj = { "The Hive Undergrounds", "The Temple Gates", "Vault of C'Thun" },
	Karazhan = {
		"Servant's Quarters", "Upper Livery Stables", "The Banquet Hall", "The Guest Chambers",
		"Opera Hall Balcony", "Master's Terrace", "Lower Broken Stair", "Upper Broken Stair",
		"The Menagerie", "Guardian's Library", "The Repository", "Upper Library", "The Celestial Watch",
		"Gamesman's Hall", "Medivh's Chambers", "The Power Station", "Netherspace",
	},
	TheSteamvault = { "The Steamvault", "The Cooling Pools" },
	TheArcatraz = { "Stasis Block: Trion", "Stasis Block: Maximus", "Containment Core" },
	TheMechanar = { "The Mechanar", "Calculation Chamber" },
	SethekkHalls = { "Veil Sethekk", "Halls of Mourning" },
	AuchenaiCrypts = { "Halls of the Hereafter", "Bridge of Souls" },
	BlackTemple = {
		"Illidari Training Grounds", "Karabor Sewers", "Sanctuary of Shadows", "Halls of Anguish",
		"Gorefiend's Vigil", "Den of Mortal Delights", "Chamber of Command", "Temple Summit",
	},
	SunwellPlateau = { "Sunwell Plateau", "Shrine of the Eclipse" },
	MagistersTerrace = { "Grand Magister's Asylum", "Observation Grounds" },
}

-- Dungeon Finder id of a wing -> the floor its bosses are on (the first of them).
local WING_FLOORS = {
	[18] = 1, [165] = 2, [163] = 3, [164] = 4, -- Scarlet Monastery
	[34] = 5, [36] = 2, [38] = 1,              -- Dire Maul: East, West, North
	[272] = 1, [26] = 1, [273] = 2,            -- Maraudon: Purple, Orange, Pristine Waters
	[40] = 1, [274] = 2,                       -- Stratholme: Main Gate, Service Entrance
	[30] = 1, [276] = 2,                       -- Blackrock Depths: Prison, Upper City
}

local missing = {} -- those this client turned out not to have

-- The picture of one of the 12 tiles (4 by 3) of a floor, as the world map names them.
function J.MapTile(map, floor, tile)
	local m = MAPS[map]
	local number = m.terrain and floor - 1 or floor
	return "Interface\\WorldMap\\" .. m.file .. "\\" .. m.file .. (number > 0 and (number .. "_") or "") .. tile
end

local probe = J.frame:CreateTexture(nil, "BACKGROUND")
probe:Hide()

function J.HasDungeonMap(map)
	if not MAPS[map] then return false end
	if missing[map] == nil then missing[map] = not probe:SetTexture(J.MapTile(map, 1, 1)) end
	return not missing[map]
end

function J.MapFloors(map)
	return MAPS[map] and MAPS[map].floors or 0
end

-- nil for a map of one floor.
function J.MapFloorName(map, floor)
	local m = MAPS[map]
	if not m or m.floors < 2 then return end
	local number = m.terrain and floor - 1 or floor
	return _G["DUNGEON_FLOOR_" .. m.file:upper() .. number] or FLOOR_NAMES[m.file] and FLOOR_NAMES[m.file][floor]
		or string.format(FLOOR_NUMBER or "Area %d", floor)
end

function J.WingFloor(wing)
	return WING_FLOORS[wing.lfgId]
end

-- The journal's window sits above the world map's small window, and would cover it. A strata below the
-- map's, not at the bottom of the same one: the journal's border has a level above the map's picture.
local STRATA = J.frame:GetFrameStrata()
local BELOW = { LOW = "BACKGROUND", MEDIUM = "LOW", HIGH = "MEDIUM" }
local hooked = false
local function stepBehindMap()
	-- The full screen map is above it already.
	local below = BELOW[WorldMapFrame:GetFrameStrata()]
	if not below then return end
	if not hooked then
		hooked = true
		WorldMapFrame:HookScript("OnHide", function () J.frame:SetFrameStrata(STRATA) end)
	end
	J.frame:SetFrameStrata(below)
end

-- floor: the one to open, the first when left out. Returns whether the map is on screen.
function J.ShowDungeonMap(map, floor)
	local area = MAPS[map] and MAPS[map].area
	if not area then return false end
	if not WorldMapFrame:IsShown() then
		-- Showing the map is protected in combat; turning the page of an open one isn't.
		if InCombatLockdown() then
			J.Print("the world map can't be opened from here in combat.")
			return false
		end
		-- Before the page is turned: opening it goes to the zone you're in.
		local open = J.frame:IsShown()
		ShowUIPanel(WorldMapFrame)
		-- The client closes other windows for it. The journal stays, behind it.
		if open and not J.frame:IsShown() then J.frame:Show() end
	end
	SetMapByID(area)
	if (GetCurrentMapAreaID() or 0) - 1 ~= area then
		missing[map] = true
		SetMapToCurrentZone()
		J.Print("your game client has no map of this dungeon. The older dungeons' come with a map patch.")
		return false
	end
	if floor and MAPS[map].floors > 1 then SetDungeonMapLevel(floor) end
	stepBehindMap()
	return true
end
