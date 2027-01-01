/*
 * mod-forever-journal: the Quests tab. Every quest a character can be given on this realm, under
 * the headings the quest log uses (the quest's zone or sort): zones by continent, dungeons, raids,
 * battlegrounds, classes, professions, world events and the rest, with who gives it and where.
 *
 * A quest is listed when something hands it out: a creature or an object (some only while a
 * world event runs), an item, a spell, a SmartAI script, the Dungeon Finder or the quest before it
 * in a chain. Disabled quests and the hidden tracking quests are left out.
 *
 *   G:<req>              -> GR:<req>:<headings>:<the player's heading>, then GD rows:
 *                           G,<group>,<heading>,<quests>,<countable>,<done>,<era state>,<low level>,<high level>,<name>
 *   Z:<req>:<heading>    -> ZR:<req>:<heading>:<quests sent>:<quests>, ZD rows (Q/R, as Index::HandleQuests), ZE
 *   X:<req>:<text>       -> XR:<req>:<quests>, XD rows: C,<quest>,<heading> before its Q/R rows, XE
 *   I:<req>:<quest>      -> IR:<req>:<0/1>, ID rows as X's for that one quest, IE
 *
 * A quest that's part of a chain has an S row after its Q/R rows: where the chain starts (see
 * Index::HandleQuests).
 *
 * Versions of one quest (the same name at the same step of a chain under the same heading: one per
 * Sparklematic 5200, per faction, per level range) are listed and counted once, as the version the
 * player is furthest along with.
 *
 * groups: E Eastern Kingdoms, K Kalimdor, O Outland, N Northrend, D dungeons, R raids,
 * B battlegrounds, C classes, P professions, W world events, X the rest. Headings are a zone's
 * area id, SORT_BASE + a quest sort, INSTANCE_BASE + a map, or 0 for quests with no place at all.
 * countable leaves out repeatable quests, which are never done for good.
 */

#include "Journal.h"
#include "ConditionMgr.h"
#include "Config.h"
#include "CreatureData.h"
#include "DBCStores.h"
#include "DatabaseEnv.h"
#include "DisableMgr.h"
#include "GameObject.h"
#include "ItemTemplate.h"
#include "Log.h"
#include "MapMgr.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "PoolMgr.h"
#include "QueryResult.h"
#include "QuestDef.h"
#include "ScriptMgr.h"
#include "SharedDefines.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "StringFormat.h"
#include "Timer.h"
#include "World.h"
#include "WorldConfig.h"
#include <algorithm>
#include <map>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace Journal::Quests
{
    namespace
    {
        constexpr uint32 OTHER = 0;
        constexpr uint32 SORT_BASE = 100000;
        constexpr uint32 INSTANCE_BASE = 200000;
        constexpr uint32 IP_QUEST_BASE = 66000;
        constexpr uint32 IP_STATE_MAX = 18;
        constexpr std::size_t MAX_HEADING_QUESTS = 400;
        constexpr std::size_t MAX_SEARCH_RESULTS = 50;

        // The quest log's sorts (QuestSort.dbc, 3.3.5 names: 41 and 241 were reused for Day of
        // the Dead and the Argent Tournament).
        struct SortInfo
        {
            uint32 sort;
            char group;
            char const* name;
        };

        constexpr SortInfo SORTS[] =
        {
            { QUEST_SORT_EPIC, 'X', "Epic" },
            { QUEST_SORT_SEASONAL, 'W', "Seasonal" },
            { QUEST_SORT_HERBALISM, 'P', "Herbalism" },
            { QUEST_SORT_BATTLEGROUNDS, 'B', "Battlegrounds" },
            { QUEST_SORT_ULDAMN_OLD, 'W', "Day of the Dead" },
            { QUEST_SORT_WARLOCK, 'C', "Warlock" },
            { QUEST_SORT_WARRIOR, 'C', "Warrior" },
            { QUEST_SORT_SHAMAN, 'C', "Shaman" },
            { QUEST_SORT_FISHING, 'P', "Fishing" },
            { QUEST_SORT_BLACKSMITHING, 'P', "Blacksmithing" },
            { QUEST_SORT_PALADIN, 'C', "Paladin" },
            { QUEST_SORT_MAGE, 'C', "Mage" },
            { QUEST_SORT_ROGUE, 'C', "Rogue" },
            { QUEST_SORT_ALCHEMY, 'P', "Alchemy" },
            { QUEST_SORT_LEATHERWORKING, 'P', "Leatherworking" },
            { QUEST_SORT_ENGINEERING, 'P', "Engineering" },
            { QUEST_SORT_TREASURE_MAP, 'X', "Treasure Map" },
            { QUEST_SORT_SUNKEN_TEMPLE_OLD, 'X', "Argent Tournament" },
            { QUEST_SORT_HUNTER, 'C', "Hunter" },
            { QUEST_SORT_PRIEST, 'C', "Priest" },
            { QUEST_SORT_DRUID, 'C', "Druid" },
            { QUEST_SORT_TAILORING, 'P', "Tailoring" },
            { QUEST_SORT_SPECIAL, 'W', "Special" },
            { QUEST_SORT_COOKING, 'P', "Cooking" },
            { QUEST_SORT_FIRST_AID, 'P', "First Aid" },
            { QUEST_SORT_LEGENDARY, 'X', "Legendary" },
            { QUEST_SORT_DARKMOON_FAIRE, 'W', "Darkmoon Faire" },
            { QUEST_SORT_AHN_QIRAJ_WAR, 'X', "Ahn'Qiraj War" },
            { QUEST_SORT_LUNAR_FESTIVAL, 'W', "Lunar Festival" },
            { QUEST_SORT_REPUTATION, 'X', "Reputation" },
            { QUEST_SORT_INVASION, 'W', "Scourge Invasion" },
            { QUEST_SORT_MIDSUMMER, 'W', "Midsummer" },
            { QUEST_SORT_BREWFEST, 'W', "Brewfest" },
            { QUEST_SORT_INSCRIPTION, 'P', "Inscription" },
            { QUEST_SORT_DEATH_KNIGHT, 'C', "Death Knight" },
            { QUEST_SORT_JEWELCRAFTING, 'P', "Jewelcrafting" },
            { QUEST_SORT_NOBLEGARDEN, 'W', "Noblegarden" },
            { QUEST_SORT_PILGRIMS_BOUNTY, 'W', "Pilgrim's Bounty" },
            { QUEST_SORT_LOVE_IS_IN_THE_AIR, 'W', "Love is in the Air" },
        };

        struct Spot
        {
            uint32 map = 0;
            float x = 0.0f;
            float y = 0.0f;
            float z = 0.0f;
            uint32 zone = 0;      // 0 in instances
            bool placed = false;
            // The mod-individual-progression states its spawns are there for, from their
            // npc_ipp_* / gobject_ipp_* scripts: from eraMin, until eraEnd (255: for good).
            uint8 eraMin = 0;
            uint8 eraEnd = 255;
            uint32 phases = 0;    // every phase its spawns are in
        };

        // mod-individual-progression's awareness scripts: the states a creature or object
        // with one shows itself to (IndividualProgressionAwareness.cpp).
        struct EraScript
        {
            char const* name;
            uint8 min;
            uint8 end;
        };

        constexpr EraScript ERA_SCRIPTS[] =
        {
            { "npc_ipp_preaq", 3, 255 }, { "gobject_ipp_preaq", 3, 255 },
            { "npc_ipp_we", 3, 4 },
            { "npc_ipp_aqwewar", 3, 5 },
            { "npc_ipp_aqwar", 4, 5 }, { "gobject_ipp_aqwar", 4, 5 },
            { "npc_ipp_aq", 5, 255 },
            { "npc_ipp_si", 6, 7 }, { "gobject_ipp_si", 6, 7 },
            { "npc_ipp_naxx40", 6, 255 }, { "gobject_ipp_naxx40", 6, 255 },
            { "npc_ipp_pre_naxx40", 0, 6 },
            { "npc_ipp_pre_tbc", 0, 8 }, { "gobject_ipp_pre_tbc", 0, 8 },
            { "npc_ipp_tbc", 8, 255 }, { "gobject_ipp_tbc", 8, 255 },
            { "npc_ipp_tbc_pre_t3", 0, 10 },
            { "npc_ipp_tbc_pvp", 8, 13 },
            { "npc_ipp_tbc_S1", 8, 13 }, { "npc_ipp_tbc_S2", 8, 13 }, { "npc_ipp_tbc_S3", 8, 13 }, { "npc_ipp_tbc_S4", 8, 13 },
            { "npc_ipp_wotlk_S5", 13, 255 }, { "npc_ipp_wotlk_S6", 13, 255 }, { "npc_ipp_wotlk_S7", 13, 255 },
            { "npc_ipp_wotlk_S8", 13, 255 },
            { "npc_ipp_tbc_t3", 10, 255 },
            { "gobject_ipp_tbc_t4", 12, 255 },
            { "npc_ipp_pre_wotlk", 0, 13 },
            { "npc_ipp_wotlk", 13, 255 }, { "gobject_ipp_wotlk", 13, 255 },
            { "npc_ipp_wotlk_ulduar", 14, 255 },
            { "npc_ipp_wotlk_totc", 15, 255 },
            { "npc_ipp_wotlk_icc", 16, 255 },
        };

        // mod-individual-progression's phases (an aura it puts on players by area and stage,
        // checkIPPhasing): the states a giver seen only in one of them is there for, by its zone.
        constexpr uint32 IPP_PHASE = 65536;
        constexpr uint32 IPP_PHASE_II = 131072;
        constexpr uint32 IPP_PHASE_III = 262144;
        constexpr uint32 IPP_PHASE_IV = 524288;

        struct EraPhase
        {
            uint32 phase;
            uint32 zone;
            uint8 min;
            uint8 end;
        };

        constexpr EraPhase ERA_PHASES[] =
        {
            // The AQ war in Silithus and its camps in Darkshore.
            { IPP_PHASE, 1377, 4, 5 }, { IPP_PHASE, 148, 4, 5 }, { IPP_PHASE_II, 1377, 5, 255 },
            // The Emerald Dragons' portals.
            { IPP_PHASE, 331, 2, 255 }, { IPP_PHASE, 47, 2, 255 }, { IPP_PHASE, 357, 2, 255 }, { IPP_PHASE, 10, 2, 255 },
            // The Scourge Invasion.
            { IPP_PHASE, 14, 6, 7 }, { IPP_PHASE, 85, 6, 7 }, { IPP_PHASE, 215, 6, 7 }, { IPP_PHASE, 12, 6, 7 },
            { IPP_PHASE, 1, 6, 7 }, { IPP_PHASE, 141, 6, 7 }, { IPP_PHASE, 139, 6, 7 }, { IPP_PHASE, 4, 6, 7 },
            { IPP_PHASE, 440, 6, 7 }, { IPP_PHASE, 618, 6, 7 }, { IPP_PHASE, 16, 6, 7 }, { IPP_PHASE, 46, 6, 7 },
            { IPP_PHASE, 25, 6, 7 }, { IPP_PHASE, 51, 6, 7 }, { IPP_PHASE, 1519, 6, 7 }, { IPP_PHASE, 1637, 6, 7 },
            // The Argent Tournament.
            { IPP_PHASE, 210, 15, 255 },
            // Silvermoon before the Sunwell, and the Isle of Quel'Danas's offensive.
            { IPP_PHASE_II, 3487, 0, 12 }, { IPP_PHASE_II, 4080, 12, 255 }, { IPP_PHASE_III, 4080, 12, 255 },
            { IPP_PHASE_IV, 4080, 12, 255 },
        };

        // Narrows a spot's era window when every spawn of it is in one of
        // mod-individual-progression's phases.
        void ApplyEraPhase(Spot& spot)
        {
            Config const& config = GetConfig();
            if (!config.progressionEnabled || !config.eraLocks || (spot.phases & PHASEMASK_NORMAL) || !spot.zone)
                return;
            for (EraPhase const& e : ERA_PHASES)
                if ((spot.phases & e.phase) && e.zone == spot.zone)
                {
                    spot.eraMin = std::max(spot.eraMin, e.min);
                    spot.eraEnd = std::min(spot.eraEnd, e.end);
                    return;
                }
        }

        // The states a script id shows its creature or object to; [0, 255) for everything else.
        std::pair<uint8, uint8> EraWindow(uint32 scriptId)
        {
            Config const& config = GetConfig();
            if (!scriptId || !config.progressionEnabled || !config.eraLocks)
                return { 0, 255 };
            std::string const& name = sObjectMgr->GetScriptName(scriptId);
            if (name == "npc_ipp_zg")
                return { config.zulGurubState, 255 };
            if (name == "npc_ipp_za")
                return { config.zulAmanState, 255 };
            if (name == "npc_ipp_ds2")
                return { uint8(sConfigMgr->GetOption<bool>("IndividualProgression.AllowEarlyDungeonSet2", false, false) ? 0 : 3), 255 };
            for (EraScript const& e : ERA_SCRIPTS)
                if (name == e.name)
                    return { e.min, e.end };
            return { 0, 255 };
        }

        // Someone or something that hands a quest out, and the creature's faction (0: anyone may ask).
        struct GiverOption
        {
            char kind = '-';
            uint32 entry = 0;
            std::string name;
            Spot spot;
            uint32 faction = 0;
        };

        struct Entry
        {
            uint32 heading = OTHER;
            char giverKind = '-';  // C creature, G gameobject, I item, - something else
            uint32 giverEntry = 0;
            std::string giver;
            Spot spot;
            uint32 giverFaction = 0;
            std::vector<GiverOption> others; // the other creatures that give it (one per faction, say)
            std::vector<GiverOption> enders; // who takes it when it's done
            uint8 era = 0;
            uint8 eraEnd = 255;    // the state its giver goes away at
            uint8 step = 0;        // quests before it in its chain
            uint32 first = 0;      // the quest its chain starts with
            uint8 steps = 0;       // quests in its chain's longest line
            uint32 twin = 0;       // its versions' group (the first one's id), 0 when it has none
            std::string title;     // lower case, for the search
        };

        struct Heading
        {
            uint32 id = OTHER;
            char group = 'X';
            std::string name;
            uint8 era = 0;
            uint8 low = 0;
            uint8 high = 0;
            uint32 zone = 0;       // the zone a zone heading is
            uint32 map = 0;        // the map an instance heading is
            std::vector<uint32> quests;
        };

        struct Data
        {
            std::unordered_map<uint32, Entry> entries;
            std::unordered_map<uint32, std::vector<uint32>> twins; // group -> the versions of a quest
            std::vector<Heading> headings;
            std::unordered_map<uint32, std::size_t> byId;
        };

        Data sData;

        // The zone an area is in (an area of a subzone, a subzone of a zone).
        AreaTableEntry const* TopZone(uint32 areaId)
        {
            AreaTableEntry const* area = sAreaTableStore.LookupEntry(areaId);
            for (uint8 i = 0; area && area->zone && i < 4; ++i)
                if (AreaTableEntry const* parent = sAreaTableStore.LookupEntry(area->zone))
                    area = parent;
                else
                    break;
            return area;
        }

        char MapGroup(uint32 mapId)
        {
            switch (mapId)
            {
                case 0: case 609: return 'E'; // Eastern Kingdoms, the Scarlet Enclave
                case 1: return 'K';
                case 530: return 'O';
                case 571: return 'N';
                default: break;
            }
            MapEntry const* map = sMapStore.LookupEntry(mapId);
            if (!map)
                return 'X';
            if (map->IsBattlegroundOrArena())
                return 'B';
            if (map->IsRaid())
                return 'R';
            if (map->Instanceable())
                return 'D';
            return 'X';
        }

        char ZoneGroup(AreaTableEntry const* zone)
        {
            switch (zone->ID)
            {
                case 3430: case 3433: case 3487: case 4080: // Eversong Woods, Ghostlands, Silvermoon, Isle of Quel'Danas
                    return 'E';
                case 3524: case 3525: case 3557:            // Azuremyst Isle, Bloodmyst Isle, the Exodar
                    return 'K';
                default:
                    return MapGroup(zone->mapid);
            }
        }

        Heading& HeadingFor(uint32 id)
        {
            auto [itr, inserted] = sData.byId.emplace(id, sData.headings.size());
            if (inserted)
            {
                sData.headings.emplace_back();
                sData.headings.back().id = id;
            }
            return sData.headings[itr->second];
        }

        Heading& ZoneHeading(AreaTableEntry const* zone)
        {
            bool fresh = !sData.byId.count(zone->ID);
            Heading& h = HeadingFor(zone->ID);
            if (fresh)
            {
                h.group = ZoneGroup(zone);
                h.name = Index::AreaName(zone->ID);
                h.zone = zone->ID;
                h.map = zone->mapid;
                h.era = Collections::ZoneEra(zone->mapid, zone->ID);
                // Battlegrounds aren't in the dungeon journal: by their map's expansion.
                if (MapEntry const* map = sMapStore.LookupEntry(zone->mapid); map && map->Instanceable())
                    h.era = std::max(h.era, Index::MapEra(zone->mapid));
            }
            return h;
        }

        Heading& SortHeading(uint32 sort)
        {
            for (SortInfo const& info : SORTS)
                if (info.sort == sort)
                {
                    bool fresh = !sData.byId.count(SORT_BASE + sort);
                    Heading& h = HeadingFor(SORT_BASE + sort);
                    if (fresh)
                    {
                        h.group = info.group;
                        h.name = info.name;
                    }
                    return h;
                }
            return HeadingFor(OTHER);
        }

        // A quest with neither zone nor sort, given inside an instance.
        Heading& InstanceHeading(uint32 mapId)
        {
            bool fresh = !sData.byId.count(INSTANCE_BASE + mapId);
            Heading& h = HeadingFor(INSTANCE_BASE + mapId);
            if (fresh)
            {
                Index::Place place;
                h.group = MapGroup(mapId);
                h.name = Index::FindInstanceOnMap(mapId, place) ? place.name : Index::MapName(mapId);
                h.map = mapId;
                h.era = Index::MapEra(mapId);
            }
            return h;
        }

        // The zone a spot on an open map is in; 0 in instances. A first start may load terrain
        // here, before the world loop runs: keep the freeze detector from taking it for a hang.
        uint32 ZoneAt(uint32 map, float x, float y, float z)
        {
            static uint32 computed = 0;
            MapEntry const* entry = sMapStore.LookupEntry(map);
            if (!entry || entry->Instanceable())
                return 0;
            uint32 zone = 0;
            uint32 area = 0;
            sMapMgr->GetZoneAndAreaId(PHASEMASK_NORMAL, zone, area, map, x, y, z);
            if (++computed % 50 == 0)
                ++World::m_worldLoopCounter;
            return zone;
        }

        // Where each giver stands: of its spawns, one in the normal phase on an open map in the
        // most open era (a Darkmoon Faire barker in Elwynn rather than Terokkar), else the first.
        // Its era window covers all its spawns: one spawn for classic and one for later is there
        // for good. templateScript: the giver's own script id.
        template <class Spawns, class TemplateScript>
        void ChooseSpots(Spawns const& spawns, std::unordered_map<uint32, Spot>& wanted, TemplateScript&& templateScript)
        {
            std::unordered_map<uint32, uint32> best;
            auto score = [](uint32 map, uint32 phaseMask)
            {
                MapEntry const* entry = sMapStore.LookupEntry(map);
                return ((phaseMask & PHASEMASK_NORMAL) ? 0u : 1000u) + (entry && !entry->Instanceable() ? 0u : 100u)
                    + Index::MapEra(map);
            };
            for (auto const& [spawnId, data] : spawns)
            {
                auto itr = wanted.find(data.id);
                if (itr == wanted.end())
                    continue;
                auto [eraMin, eraEnd] = EraWindow(data.ScriptId ? data.ScriptId : templateScript(data.id));
                uint32 s = score(data.mapid, data.phaseMask);
                auto [b, inserted] = best.emplace(data.id, s);
                itr->second.phases |= data.phaseMask;
                if (!inserted)
                {
                    itr->second.eraMin = std::min(itr->second.eraMin, eraMin);
                    itr->second.eraEnd = std::max(itr->second.eraEnd, eraEnd);
                    if (s >= b->second)
                        continue;
                }
                else
                {
                    itr->second.eraMin = eraMin;
                    itr->second.eraEnd = eraEnd;
                }
                b->second = s;
                Spot& spot = itr->second;
                spot.map = data.mapid;
                spot.x = data.posX;
                spot.y = data.posY;
                spot.z = data.posZ;
                spot.placed = true;
            }
            for (auto& [entry, spot] : wanted)
                if (spot.placed)
                {
                    spot.zone = ZoneAt(spot.map, spot.x, spot.y, spot.z);
                    ApplyEraPhase(spot);
                }
        }

        // The quest before this one: the one it asks for, or the one that offers it on turn-in.
        uint32 ParentOf(Quest const* q)
        {
            if (q->GetPrevQuestId() > 0)
                return uint32(q->GetPrevQuestId());
            if (!q->prevChainQuests.empty())
                return q->prevChainQuests.front();
            return 0;
        }

        // The core's own answer, but wherever the player is: a raid's 10 or 25 player quest is only
        // given out in that size, which says nothing about the character.
        bool CanTake(Player* player, Quest const* q)
        {
            if (player->CanTakeQuest(q, false))
                return true;
            ConditionList conditions = sConditionMgr->GetConditionsForNotGroupedEntry(CONDITION_SOURCE_TYPE_QUEST_AVAILABLE, q->GetQuestId());
            std::size_t before = conditions.size();
            std::erase_if(conditions, [](Condition const* c) { return c->ConditionType == CONDITION_SPAWNMASK; });
            return conditions.size() < before && !DisableMgr::IsDisabledFor(DISABLE_TYPE_QUEST, q->GetQuestId(), player)
                && player->SatisfyQuestStatus(q, false) && player->SatisfyQuestExclusiveGroup(q, false)
                && player->SatisfyQuestClass(q, false) && player->SatisfyQuestRace(q, false)
                && player->SatisfyQuestSkill(q, false) && player->SatisfyQuestReputation(q, false)
                && player->SatisfyQuestTimed(q, false) && player->SatisfyQuestNextChain(q, false)
                && player->SatisfyQuestDay(q, false) && player->SatisfyQuestWeek(q, false)
                && sConditionMgr->IsObjectMeetToConditions(player, conditions);
        }

        QuestState StateOf(Player* player, Quest const* q, uint8 era, uint8 eraEnd)
        {
            uint32 questId = q->GetQuestId();
            QuestStatus status = player->GetQuestStatus(questId);
            if (status == QUEST_STATUS_COMPLETE)
                return QSTATE_COMPLETE;
            if (status == QUEST_STATUS_INCOMPLETE || status == QUEST_STATUS_FAILED)
                return QSTATE_ACTIVE;
            if (!q->IsRepeatable() && player->IsQuestRewarded(questId))
                return QSTATE_DONE;
            if (era && ProgressionState(player) < era)
                return QSTATE_ERA;
            // Its giver is gone at the character's stage (game masters see every spawn).
            if (eraEnd < 255 && !player->IsGameMaster() && ProgressionState(player) >= eraEnd)
                return QSTATE_LOCKED;
            if (!player->SatisfyQuestLevel(q, false))
                return QSTATE_LOW_LEVEL;
            if (!player->SatisfyQuestPreviousQuest(q, false) || !player->SatisfyQuestPrevChain(q, false))
                return QSTATE_PREREQ;
            // Done for today, or this week.
            if (!player->SatisfyQuestDay(q, false) || !player->SatisfyQuestWeek(q, false))
                return QSTATE_DONE;
            return CanTake(player, q) ? QSTATE_AVAILABLE : QSTATE_LOCKED;
        }

        // A quest that can still be done for good by the character, or was: not repeatable, its
        // giver not gone at their stage, not a breadcrumb they've gone past.
        bool Countable(Player* player, Quest const* q, Entry const& e)
        {
            if (q->IsRepeatable())
                return false;
            uint32 questId = q->GetQuestId();
            if (player->IsQuestRewarded(questId))
                return true;
            if (e.eraEnd < 255 && !player->IsGameMaster() && ProgressionState(player) >= e.eraEnd)
                return false;
            if (uint32 target = q->GetBreadcrumbForQuestId())
                if (player->IsQuestRewarded(target) || player->GetQuestStatus(target) != QUEST_STATUS_NONE)
                    return false;
            return true;
        }

        // A giver the player can talk to: one whose faction isn't hostile to theirs.
        bool Friendly(Player* player, uint32 faction)
        {
            if (!faction)
                return true;
            FactionTemplateEntry const* theirs = sFactionTemplateStore.LookupEntry(faction);
            FactionTemplateEntry const* mine = player->GetFactionTemplateEntry();
            return !theirs || !mine || !theirs->IsHostileTo(*mine);
        }

        // The continent a map lies on (an instance: the one its entrance is on).
        uint32 ContinentOf(uint32 map)
        {
            int32 entrance = 0;
            float x = 0.0f, y = 0.0f;
            MapEntry const* entry = sMapStore.LookupEntry(map);
            return entry && entry->Instanceable() && entry->GetEntrancePos(entrance, x, y) ? uint32(entrance) : map;
        }

        // Of several, the one to show the player: one their faction can talk to, one on their
        // continent first.
        GiverOption PickOf(Player* player, GiverOption best, std::vector<GiverOption> const& others)
        {
            if (others.empty())
                return best;
            uint32 continent = ContinentOf(player->GetMapId());
            auto here = [&](GiverOption const& g) { return g.spot.placed && ContinentOf(g.spot.map) == continent; };
            bool bestFriendly = Friendly(player, best.faction);
            bool bestHere = here(best);
            for (GiverOption const& g : others)
            {
                bool friendly = Friendly(player, g.faction);
                bool near = here(g);
                if ((friendly && !bestFriendly) || (friendly == bestFriendly && near && !bestHere))
                {
                    best = g;
                    bestFriendly = friendly;
                    bestHere = near;
                }
            }
            return best;
        }

        // The giver to show the player.
        GiverOption PickGiver(Player* player, Entry const& e)
        {
            return PickOf(player, { e.giverKind, e.giverEntry, e.giver, e.spot, e.giverFaction }, e.others);
        }

        // A quest open to every race that only creatures hostile to the player hand out (their
        // own faction keeps it to them, as Fel'zerul's Sunken Temple quest is Horde only).
        bool HostileOnly(Player* player, Quest const* q)
        {
            if (q->GetAllowableRaces())
                return false;
            auto itr = sData.entries.find(q->GetQuestId());
            if (itr == sData.entries.end() || itr->second.giverKind != 'C')
                return false;
            Entry const& e = itr->second;
            if (Friendly(player, e.giverFaction))
                return false;
            for (GiverOption const& g : e.others)
                if (Friendly(player, g.faction))
                    return false;
            return true;
        }

        // Of a pool's daily or weekly quests only the ones the server picked are given out; one still
        // in the log from before stays the player's.
        bool OnOffer(Player* player, uint32 questId)
        {
            return !sPoolMgr->IsPartOfAPool<Quest>(questId) || sPoolMgr->IsSpawnedObject<Quest>(questId)
                || player->GetQuestStatus(questId) != QUEST_STATUS_NONE;
        }

        // Every (giver, quest) pair, with the ones of pools that aren't on offer now.
        template <class Pooled>
        std::vector<std::pair<uint32, uint32>> AllGivers(QuestRelations const& now, Pooled const& pooled)
        {
            std::vector<std::pair<uint32, uint32>> out(now.begin(), now.end());
            for (auto const& [questId, entry] : pooled)
            {
                auto range = now.equal_range(entry);
                if (std::none_of(range.first, range.second, [questId = questId](auto const& r) { return r.second == questId; }))
                    out.emplace_back(entry, questId);
            }
            return out;
        }

        // Varimathras hands these out until the Battle for the Undercity, Bragor Bloodfist after.
        constexpr uint32 BATTLE_FOR_UNDERCITY[] = { 13267, 13377 };
        constexpr std::pair<uint32, uint32> UNDERCITY_QUESTS[] = { { 5725, 14356 }, { 1048, 14355 } };

        bool GiverIsBack(Player* player, uint32 questId)
        {
            for (auto const& [before, after] : UNDERCITY_QUESTS)
                if (questId == before || questId == after)
                {
                    if (player->GetQuestStatus(questId) != QUEST_STATUS_NONE || player->IsQuestRewarded(questId))
                        return true;
                    bool fought = std::any_of(std::begin(BATTLE_FOR_UNDERCITY), std::end(BATTLE_FOR_UNDERCITY),
                        [player](uint32 battle) { return player->IsQuestRewarded(battle); });
                    return fought == (questId == after);
                }
            return true;
        }

        // Atiesh, Greatstaff of the Guardian: a quest for each class that can have it, which only the
        // staff it gives tells apart. (quest, class)
        constexpr std::pair<uint32, uint8> ATIESH_STAFFS[] =
        {
            { 9257, CLASS_PRIEST }, { 9269, CLASS_DRUID }, { 9270, CLASS_MAGE }, { 9271, CLASS_WARLOCK },
        };

        // Whether it's the one for another class, when there's one for the player's; one they took
        // all the same is theirs.
        bool OtherClassStaff(Player* player, uint32 questId)
        {
            uint8 its = 0;
            bool hasOwn = false;
            for (auto const& [quest, playerClass] : ATIESH_STAFFS)
            {
                if (quest == questId)
                    its = playerClass;
                hasOwn = hasOwn || playerClass == player->getClass();
            }
            return its && hasOwn && its != player->getClass() && player->GetQuestStatus(questId) == QUEST_STATUS_NONE
                && !player->IsQuestRewarded(questId);
        }

        bool CanSee(Player* player, Quest const* q)
        {
            if (!OnOffer(player, q->GetQuestId()) || !GiverIsBack(player, q->GetQuestId())
                || OtherClassStaff(player, q->GetQuestId()))
                return false;
            return player->IsGameMaster() || (player->SatisfyQuestRace(q, false) && player->SatisfyQuestClass(q, false)
                && !HostileOnly(player, q));
        }

        // The quest before a quest, taking the one the player can do where there is one per faction
        // (Deliana's or Mokvar's).
        uint32 ParentFor(Player* player, Quest const* cur)
        {
            if (cur->GetPrevQuestId() > 0)
                return uint32(cur->GetPrevQuestId());
            uint32 parent = 0;
            for (uint32 id : cur->prevChainQuests)
            {
                Quest const* before = sObjectMgr->GetQuestTemplate(id);
                if (!before)
                    continue;
                if (!parent)
                    parent = id;
                if (CanSee(player, before))
                    return id;
            }
            // The ones that open it together (the four tests of skulls): one still to do first.
            if (!parent)
                for (int32 id : cur->prevQuests)
                {
                    Quest const* before = id > 0 ? sObjectMgr->GetQuestTemplate(uint32(id)) : nullptr;
                    if (!before || !CanSee(player, before))
                        continue;
                    if (!parent || player->IsQuestRewarded(parent))
                        parent = uint32(id);
                }
            return parent;
        }

        // The quest a quest can't be taken without. One that only sends the player to it (The Barrens
        // Oases, to the Crossroads for The Forgotten Pools) isn't.
        uint32 NeededFor(Player* player, Quest const* cur)
        {
            if (cur->GetPrevQuestId() > 0)
                return uint32(cur->GetPrevQuestId());
            uint32 needed = 0;
            for (int32 id : cur->prevQuests)
            {
                Quest const* before = id > 0 ? sObjectMgr->GetQuestTemplate(uint32(id)) : nullptr;
                if (before && CanSee(player, before) && (!needed || player->IsQuestRewarded(needed)))
                    needed = uint32(id);
            }
            return needed;
        }

        // Where a chain starts for the player: back through the quests that have to be done first.
        // before: how many those are.
        uint32 FirstFor(Player* player, uint32 questId, uint8& before)
        {
            before = 0;
            uint32 root = questId;
            std::unordered_set<uint32> seen{ root };
            for (uint8 step = 0; step < 60; ++step)
            {
                Quest const* cur = sObjectMgr->GetQuestTemplate(root);
                if (!cur)
                    break;
                uint32 parent = NeededFor(player, cur);
                if (!parent || !seen.insert(parent).second || !sObjectMgr->GetQuestTemplate(parent))
                    break;
                root = parent;
                ++before;
            }
            return root;
        }

        // Which of a quest's versions to show: the one furthest along.
        uint8 StateRank(QuestState state)
        {
            switch (state)
            {
                case QSTATE_COMPLETE: return 0;
                case QSTATE_ACTIVE: return 1;
                case QSTATE_AVAILABLE: return 2;
                case QSTATE_DONE: return 3;
                case QSTATE_PREREQ: return 4;
                case QSTATE_LOW_LEVEL: return 5;
                case QSTATE_LOCKED: return 6;
                default: return 7;
            }
        }

        // The caves and grounds before some dungeons carry the dungeon's own name: the zone they're
        // really in, so that who stands there doesn't seem to be inside. (area, zone)
        constexpr std::pair<uint32, uint32> OUTSIDE_DUNGEONS[] =
        {
            { 718, 17 },    // Wailing Caverns: the Barrens
            { 1337, 3 },    // Uldaman: Badlands
            { 2017, 139 },  // Stratholme: Eastern Plaguelands
            { 2057, 28 },   // Scholomance: Western Plaguelands
            { 2100, 405 },  // Maraudon: Desolace
            { 2557, 357 },  // Dire Maul: Feralas
        };

        uint32 ZoneOutside(uint32 zone)
        {
            for (auto const& [area, outside] : OUTSIDE_DUNGEONS)
                if (area == zone)
                    return outside;
            return zone;
        }

        // Where the giver is, said only when it isn't the heading itself.
        std::string WhereOf(Spot const& spot, Heading const* heading)
        {
            if (!spot.placed)
                return "";
            if (spot.zone)
                return heading && heading->zone == ZoneOutside(spot.zone) ? "" : Index::AreaName(ZoneOutside(spot.zone));
            if (heading && heading->map == spot.map)
                return "";
            // Lower and Upper Blackrock Spire share a map: only the spire is certain.
            Index::Place place;
            if (spot.map != 229 && Index::FindInstanceOnMap(spot.map, place))
                return place.name;
            return Index::MapName(spot.map);
        }

        std::string WhereOf(Entry const& e, Heading const* heading)
        {
            return WhereOf(e.spot, heading);
        }

        Contact ContactOf(GiverOption const& g)
        {
            return { g.kind, g.entry, g.name, g.spot.placed, g.spot.map, g.spot.x, g.spot.y, ZoneOutside(g.spot.zone), WhereOf(g.spot, nullptr) };
        }

        void AppendEntry(Player* player, Quest const* q, Entry const& e, Heading const* heading, std::vector<std::string>& rows)
        {
            GiverOption g = PickGiver(player, e);
            AppendRows(player, q, g.kind, g.entry, g.name, WhereOf(g.spot, heading), rows);
        }
    }

    void Build()
    {
        uint32 start = getMSTime();
        sData = Data();

        // Who hands each quest out.
        std::unordered_map<uint32, std::pair<char, uint32>> giver;
        std::unordered_map<uint32, std::vector<uint32>> creatureGivers; // every creature that gives each
        for (auto const& [creature, quest] : CreatureGivers())
        {
            giver.emplace(quest, std::make_pair('C', creature));
            creatureGivers[quest].push_back(creature);
        }
        for (auto const& [object, quest] : ObjectGivers())
            giver.emplace(quest, std::make_pair('G', object));
        // Holiday quests are given out only while their event runs.
        if (QueryResult result = WorldDatabase.Query("SELECT CAST(quest AS UNSIGNED), CAST(id AS UNSIGNED) FROM game_event_creature_quest"))
            do
            {
                Field* f = result->Fetch();
                giver.emplace(uint32(f[0].Get<uint64>()), std::make_pair('C', uint32(f[1].Get<uint64>())));
                creatureGivers[uint32(f[0].Get<uint64>())].push_back(uint32(f[1].Get<uint64>()));
            } while (result->NextRow());
        if (QueryResult result = WorldDatabase.Query("SELECT CAST(quest AS UNSIGNED), CAST(id AS UNSIGNED) FROM game_event_gameobject_quest"))
            do
            {
                Field* f = result->Fetch();
                giver.emplace(uint32(f[0].Get<uint64>()), std::make_pair('G', uint32(f[1].Get<uint64>())));
            } while (result->NextRow());
        for (auto const& [entry, proto] : *sObjectMgr->GetItemTemplateStore())
            if (proto.StartQuest)
                giver.emplace(proto.StartQuest, std::make_pair('I', entry));
        // And who takes it when it's done.
        std::unordered_map<uint32, std::vector<std::pair<char, uint32>>> takers;
        for (auto const& [creature, quest] : *sObjectMgr->GetCreatureQuestInvolvedRelationMap())
            takers[quest].emplace_back('C', creature);
        for (auto const& [object, quest] : *sObjectMgr->GetGOQuestInvolvedRelationMap())
            takers[quest].emplace_back('G', object);

        // Quests something else hands out: a spell, a SmartAI script, the Dungeon Finder's reward
        // quests, or the quest before them in a chain.
        std::unordered_set<uint32> started;
        for (uint32 i = 0; i < sSpellMgr->GetSpellInfoStoreSize(); ++i)
            if (SpellInfo const* spell = sSpellMgr->GetSpellInfo(i))
                for (SpellEffectInfo const& eff : spell->Effects)
                    if (eff.Effect == SPELL_EFFECT_QUEST_START && eff.MiscValue > 0)
                        started.insert(uint32(eff.MiscValue));
        if (QueryResult result = WorldDatabase.Query("SELECT CAST(action_param1 AS UNSIGNED) FROM smart_scripts WHERE action_type = 7"))
            do
            {
                started.insert(uint32(result->Fetch()[0].Get<uint64>())); // SMART_ACTION_OFFER_QUEST
            } while (result->NextRow());
        if (QueryResult result = WorldDatabase.Query("SELECT CAST(firstQuestId AS UNSIGNED), CAST(otherQuestId AS UNSIGNED) FROM lfg_dungeon_rewards"))
            do
            {
                Field* f = result->Fetch();
                started.insert(uint32(f[0].Get<uint64>()));
                started.insert(uint32(f[1].Get<uint64>()));
            } while (result->NextRow());
        for (auto const& [id, quest] : sObjectMgr->GetQuestTemplates())
            if (quest->GetNextQuestInChain())
                started.insert(quest->GetNextQuestInChain());

        // The highest mod-individual-progression state a quest's own conditions ask for.
        std::unordered_map<uint32, uint8> conditionEra;
        if (GetConfig().progressionEnabled && GetConfig().eraLocks)
            if (QueryResult result = WorldDatabase.Query("SELECT CAST(SourceEntry AS UNSIGNED), CAST(ConditionValue1 AS UNSIGNED) "
                "FROM conditions WHERE SourceTypeOrReferenceId = {} AND ConditionTypeOrReference = {} AND NegativeCondition = 0 "
                "AND ConditionValue1 BETWEEN {} AND {}", uint32(CONDITION_SOURCE_TYPE_QUEST_AVAILABLE), uint32(CONDITION_QUESTREWARDED),
                IP_QUEST_BASE + 1, IP_QUEST_BASE + IP_STATE_MAX))
                do
                {
                    Field* f = result->Fetch();
                    uint8 state = uint8(f[1].Get<uint64>() - IP_QUEST_BASE);
                    uint8& era = conditionEra[uint32(f[0].Get<uint64>())];
                    era = std::max(era, state);
                } while (result->NextRow());

        // The quests, and where their givers stand.
        std::vector<Quest const*> quests;
        std::unordered_map<uint32, Spot> creatureSpots, objectSpots;
        for (auto const& [questId, quest] : sObjectMgr->GetQuestTemplates())
        {
            if (quest->HasFlag(QUEST_FLAGS_TRACKING))
                continue;
            auto g = giver.find(questId);
            if (g == giver.end() && !started.count(questId))
                continue;
            if (DisableMgr::IsDisabledFor(DISABLE_TYPE_QUEST, questId, nullptr))
                continue;
            quests.push_back(quest);
            Entry& e = sData.entries[questId];
            e.title = Lower(quest->GetTitle());
            for (auto const& [kind, entry] : takers[questId])
            {
                if (kind == 'C')
                {
                    creatureSpots.emplace(entry, Spot());
                    if (CreatureTemplate const* t = sObjectMgr->GetCreatureTemplate(entry))
                        e.enders.push_back({ kind, entry, t->Name, Spot(), t->faction });
                }
                else
                {
                    objectSpots.emplace(entry, Spot());
                    if (GameObjectTemplate const* t = sObjectMgr->GetGameObjectTemplate(entry))
                        e.enders.push_back({ kind, entry, t->name, Spot(), 0 });
                }
            }
            if (g == giver.end())
                continue;
            e.giverKind = g->second.first;
            e.giverEntry = g->second.second;
            if (e.giverKind == 'C')
            {
                creatureSpots.emplace(e.giverEntry, Spot());
                if (CreatureTemplate const* t = sObjectMgr->GetCreatureTemplate(e.giverEntry))
                {
                    e.giver = t->Name;
                    e.giverFaction = t->faction;
                }
                for (uint32 other : creatureGivers[questId])
                {
                    CreatureTemplate const* t = sObjectMgr->GetCreatureTemplate(other);
                    if (other == e.giverEntry || !t || std::any_of(e.others.begin(), e.others.end(),
                        [other](GiverOption const& g) { return g.entry == other; }))
                        continue;
                    creatureSpots.emplace(other, Spot());
                    e.others.push_back({ 'C', other, t->Name, Spot(), t->faction });
                }
            }
            else if (e.giverKind == 'G')
            {
                objectSpots.emplace(e.giverEntry, Spot());
                if (GameObjectTemplate const* t = sObjectMgr->GetGameObjectTemplate(e.giverEntry))
                    e.giver = t->name;
            }
            else if (ItemTemplate const* t = sObjectMgr->GetItemTemplate(e.giverEntry))
                e.giver = t->Name1;
        }
        ChooseSpots(sObjectMgr->GetAllCreatureData(), creatureSpots, [](uint32 entry)
        {
            CreatureTemplate const* t = sObjectMgr->GetCreatureTemplate(entry);
            return t ? t->ScriptID : 0u;
        });
        ChooseSpots(sObjectMgr->GetAllGOData(), objectSpots, [](uint32 entry)
        {
            GameObjectTemplate const* t = sObjectMgr->GetGameObjectTemplate(entry);
            return t ? t->ScriptId : 0u;
        });

        // A creature or object that's never spawned (nor summoned) gives nothing.
        quests.erase(std::remove_if(quests.begin(), quests.end(), [&](Quest const* q)
        {
            Entry const& e = sData.entries[q->GetQuestId()];
            bool gone = (e.giverKind == 'C' && !creatureSpots[e.giverEntry].placed && !Index::IsSummonable(e.giverEntry))
                || (e.giverKind == 'G' && !objectSpots[e.giverEntry].placed);
            if (gone && !started.count(q->GetQuestId()))
            {
                sData.entries.erase(q->GetQuestId());
                return true;
            }
            return false;
        }), quests.end());

        // Headings, and each quest's era.
        for (Quest const* q : quests)
        {
            Entry& e = sData.entries[q->GetQuestId()];
            if (e.giverKind == 'C')
                e.spot = creatureSpots[e.giverEntry];
            else if (e.giverKind == 'G')
                e.spot = objectSpots[e.giverEntry];
            for (GiverOption& g : e.others)
                g.spot = creatureSpots[g.entry];
            for (GiverOption& g : e.enders)
                g.spot = (g.kind == 'C' ? creatureSpots : objectSpots)[g.entry];
            // A creature that's never spawned (nor summoned) gives nothing.
            e.others.erase(std::remove_if(e.others.begin(), e.others.end(), [](GiverOption const& g)
            {
                return !g.spot.placed && !Index::IsSummonable(g.entry);
            }), e.others.end());

            AreaTableEntry const* zone = nullptr;
            int32 sort = q->GetZoneOrSort();
            if (sort > 0)
                zone = TopZone(uint32(sort));
            else if (sort == 0 && e.spot.placed && e.spot.zone)
                zone = TopZone(e.spot.zone);

            // A quest the dungeon journal lists under an instance is under that instance here too
            // (Gnomeregan's quests are sorted under its subzone of Dun Morogh), unless it is a
            // class, profession or event quest.
            uint32 instanceMap = sort >= 0 ? Index::QuestMap(q->GetQuestId()) : 0;

            Heading* h;
            if (instanceMap && !(zone && zone->mapid == instanceMap))
                h = &InstanceHeading(instanceMap);
            else if (zone)
                h = &ZoneHeading(zone);
            else if (sort < 0)
                h = &SortHeading(uint32(-sort));
            else if (sort == 0 && e.spot.placed && !e.spot.zone)
                h = &InstanceHeading(e.spot.map);
            else
                h = &HeadingFor(OTHER);
            e.heading = h->id;
            h->quests.push_back(q->GetQuestId());

            uint8 era = std::max(h->era, e.spot.eraMin);
            e.eraEnd = e.spot.eraEnd;
            if (e.spot.placed)
                era = std::max(era, Collections::ZoneEra(e.spot.map, e.spot.zone));
            if (auto itr = conditionEra.find(q->GetQuestId()); itr != conditionEra.end())
                era = std::max(era, itr->second);
            e.era = era;
        }
        if (Heading* other = sData.byId.count(OTHER) ? &sData.headings[sData.byId[OTHER]] : nullptr)
            other->name = "Miscellaneous";

        // Quests with neither zone nor sort given inside an instance, and the dungeon journal's
        // quests of an instance, join the instance's own heading, when its other quests made one.
        for (Heading& h : sData.headings)
        {
            if (h.id < INSTANCE_BASE || h.quests.empty())
                continue;
            for (Heading& zone : sData.headings)
            {
                if (!zone.zone || zone.map != h.map)
                    continue;
                for (uint32 questId : h.quests)
                    sData.entries[questId].heading = zone.id;
                zone.quests.insert(zone.quests.end(), h.quests.begin(), h.quests.end());
                h.quests.clear();
                break;
            }
        }
        sData.headings.erase(std::remove_if(sData.headings.begin(), sData.headings.end(),
            [](Heading const& h) { return h.quests.empty(); }), sData.headings.end());

        // Chains: how many quests come before each, and the quest that starts it, so a heading
        // lists a chain's quests one after another, in the order they're done.
        std::unordered_map<uint32, std::pair<uint32, uint8>> chain; // quest -> (first quest, step)
        for (Quest const* q : quests)
        {
            uint32 root = q->GetQuestId();
            uint8 step = 0;
            std::unordered_set<uint32> seen{ root };
            while (step < 60)
            {
                Quest const* cur = sObjectMgr->GetQuestTemplate(root);
                uint32 parent = cur ? ParentOf(cur) : 0;
                if (!parent || !seen.insert(parent).second || !sObjectMgr->GetQuestTemplate(parent))
                    break;
                root = parent;
                ++step;
            }
            chain[q->GetQuestId()] = { root, step };
            sData.entries[q->GetQuestId()].step = step;
        }
        // Versions of one quest: the same name at the same step of a chain under one heading.
        for (Heading const& h : sData.headings)
        {
            // (The 10 and 25 player ones of a raid's weekly are quests of their own.)
            std::map<std::tuple<std::string, uint8, bool>, std::vector<uint32>> byName;
            for (uint32 questId : h.quests)
                if (Quest const* q = sObjectMgr->GetQuestTemplate(questId))
                    byName[{ q->GetTitle(), chain[questId].second, q->GetType() == QUEST_TYPE_RAID_25 }].push_back(questId);
            for (auto& [key, ids] : byName)
            {
                if (ids.size() < 2)
                    continue;
                std::sort(ids.begin(), ids.end());
                for (uint32 questId : ids)
                    sData.entries[questId].twin = ids.front();
                sData.twins[ids.front()] = ids;
            }
        }

        std::unordered_map<uint32, uint8> chainSteps; // first quest -> quests in its longest line
        for (auto const& [questId, c] : chain)
        {
            uint8& steps = chainSteps[c.first];
            steps = std::max(steps, uint8(c.second + 1));
        }
        for (auto const& [questId, c] : chain)
        {
            Entry& e = sData.entries[questId];
            e.first = c.first;
            e.steps = chainSteps[c.first];
        }

        auto levelOf = [](Quest const* q) { return uint32(q->GetQuestLevel() > 0 ? q->GetQuestLevel() : q->GetMinLevel()); };
        for (Heading& h : sData.headings)
        {
            auto key = [&](uint32 id)
            {
                Quest const* q = sObjectMgr->GetQuestTemplate(id);
                auto [rootId, step] = chain[id];
                Quest const* root = sObjectMgr->GetQuestTemplate(rootId);
                return std::make_tuple(root->GetMinLevel(), levelOf(root), rootId, step, levelOf(q), id);
            };
            std::sort(h.quests.begin(), h.quests.end(), [&](uint32 a, uint32 b) { return key(a) < key(b); });

            // The level range most of its quests are in.
            std::vector<uint32> levels;
            for (uint32 id : h.quests)
                if (Quest const* q = sObjectMgr->GetQuestTemplate(id); q && q->GetQuestLevel() > 0)
                    levels.push_back(uint32(q->GetQuestLevel()));
            std::sort(levels.begin(), levels.end());
            if (!levels.empty())
            {
                h.low = uint8(std::min<uint32>(levels[levels.size() / 10], 255));
                h.high = uint8(std::min<uint32>(levels[(levels.size() - 1) * 9 / 10], 255));
            }
        }

        // Group by group, then in levelling order.
        std::string const groups = "EKONDRBCPWX";
        std::sort(sData.headings.begin(), sData.headings.end(), [&](Heading const& a, Heading const& b)
        {
            std::size_t ga = groups.find(a.group), gb = groups.find(b.group);
            if (ga != gb)
                return ga < gb;
            if (a.id == OTHER || b.id == OTHER)
                return b.id == OTHER && a.id != OTHER;
            // Classes, professions and events by name; places by level.
            if (a.group == 'C' || a.group == 'P' || a.group == 'W' || a.group == 'X')
                return a.name < b.name;
            if (a.low != b.low)
                return a.low < b.low;
            return a.name < b.name;
        });
        sData.byId.clear();
        for (std::size_t i = 0; i < sData.headings.size(); ++i)
            sData.byId[sData.headings[i].id] = i;

        LOG_INFO("server.loading", ">> mod-forever-journal: {} quests under {} headings in {} ms",
            quests.size(), sData.headings.size(), GetMSTimeDiffToNow(start));
    }

    uint32 ShownVersion(Player* player, uint32 questId)
    {
        auto itr = sData.entries.find(questId);
        if (itr == sData.entries.end() || !itr->second.twin)
            return questId;
        uint32 best = 0;
        uint8 bestRank = 255;
        for (uint32 id : sData.twins[itr->second.twin])
        {
            Quest const* q = sObjectMgr->GetQuestTemplate(id);
            if (!q || !CanSee(player, q))
                continue;
            Entry const& e = sData.entries[id];
            uint8 rank = StateRank(StateOf(player, q, e.era, e.eraEnd));
            if (rank < bestRank)
            {
                best = id;
                bestRank = rank;
            }
        }
        return best ? best : questId;
    }

    void AppendRows(Player* player, Quest const* q, char giverKind, uint32 giverEntry, std::string_view giver,
        std::string_view where, std::vector<std::string>& rows)
    {
        uint32 questId = q->GetQuestId();
        uint8 era = 0;
        uint8 eraEnd = 255;
        uint8 step = 0;
        uint32 first = 0;
        uint8 steps = 0;
        if (auto itr = sData.entries.find(questId); itr != sData.entries.end())
        {
            era = itr->second.era;
            eraEnd = itr->second.eraEnd;
            step = itr->second.step;
            first = itr->second.first;
            steps = itr->second.steps;
        }
        // Its place in the chain, from where that starts for the player.
        if (steps > 1)
        {
            uint8 before = 0;
            first = FirstFor(player, questId, before);
            steps = std::max<uint8>(before + 1, steps - std::min(steps, uint8(step - std::min(step, before))));
            step = before;
        }
        QuestState state = StateOf(player, q, era, eraEnd);

        uint32 flags = 0;
        if (q->IsDaily())
            flags |= 1;
        if (q->IsWeekly())
            flags |= 2;
        if (q->IsRepeatable())
            flags |= 4;
        switch (q->GetType())
        {
            case QUEST_TYPE_ELITE:
            case QUEST_TYPE_DUNGEON:
                flags |= 8;
                break;
            case QUEST_TYPE_HEROIC:
                flags |= 8 | 16;
                break;
            case QUEST_TYPE_RAID:
            case QUEST_TYPE_RAID_10:
            case QUEST_TYPE_RAID_25:
                flags |= 32;
                break;
            default:
                break;
        }
        if (q->GetRequiredClasses() || (q->GetZoneOrSort() < 0 && ClassByQuestSort(-q->GetZoneOrSort())))
            flags |= 64;

        uint32 xp = 0;
        int64 money = q->GetRewOrReqMoney(player->GetLevel());
        if (player->GetLevel() < sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL))
        {
            xp = player->CalculateQuestRewardXP(q);
            sScriptMgr->OnPlayerQuestComputeXP(player, q, xp);
        }
        else
            money += q->GetRewMoneyMaxLevel();

        rows.push_back(Acore::StringFormat("Q,{},{},{},{},{},{},{},{},{},{},{},{},{},{}", questId, uint32(state),
            q->GetQuestLevel() > 0 ? q->GetQuestLevel() : 0, q->GetMinLevel(), flags, xp, money > 0 ? money : 0,
            giverKind, giverEntry, Escape(q->GetTitle(), 60), Escape(giver, 30), Escape(where, 30), uint32(step), uint32(era)));
        rows.push_back(Acore::StringFormat("R,{},{},{}", questId,
            Index::ItemList(q->RewardItemId, q->RewardItemIdCount, QUEST_REWARDS_COUNT),
            Index::ItemList(q->RewardChoiceItemId, q->RewardChoiceItemCount, QUEST_REWARD_CHOICES_COUNT)));

        // Where its chain starts for the player: the first quest, who gives it and where.
        Quest const* firstQuest = steps > 1 ? sObjectMgr->GetQuestTemplate(first) : nullptr;
        if (!firstQuest)
            return;
        char kind = '-';
        std::string giverOfFirst, whereOfFirst;
        if (auto itr = sData.entries.find(first); itr != sData.entries.end())
        {
            GiverOption g = PickGiver(player, itr->second);
            kind = g.kind;
            giverOfFirst = g.name;
            whereOfFirst = WhereOf(g.spot, nullptr);
        }
        rows.push_back(Acore::StringFormat("S,{},{},{},{},{},{},{}", questId, first, uint32(steps), kind,
            Escape(firstQuest->GetTitle(), 60), Escape(giverOfFirst, 30), Escape(whereOfFirst, 30)));
    }

    void HandleCategories(Player* player, std::string const& req)
    {
        std::vector<std::string> rows;
        for (Heading const& h : sData.headings)
        {
            uint32 total = 0;
            uint32 countable = 0;
            uint32 done = 0;
            std::unordered_map<int32, bool> exclusive; // a group of alternatives counts once
            std::unordered_map<uint32, bool> versions; // so does a quest with versions
            for (uint32 questId : h.quests)
            {
                Quest const* q = sObjectMgr->GetQuestTemplate(questId);
                if (!q || !CanSee(player, q))
                    continue;
                Entry const& e = sData.entries[questId];
                if (!e.twin || ShownVersion(player, questId) == questId)
                    ++total;
                if (!Countable(player, q, e))
                    continue;
                bool rewarded = player->IsQuestRewarded(questId);
                if (e.twin)
                {
                    auto [itr, inserted] = versions.emplace(e.twin, rewarded);
                    itr->second = itr->second || rewarded;
                    continue;
                }
                if (q->GetExclusiveGroup() > 0)
                {
                    auto [itr, inserted] = exclusive.emplace(q->GetExclusiveGroup(), rewarded);
                    itr->second = itr->second || rewarded;
                    continue;
                }
                ++countable;
                if (rewarded)
                    ++done;
            }
            for (auto const& [group, rewarded] : exclusive)
            {
                ++countable;
                if (rewarded)
                    ++done;
            }
            for (auto const& [group, rewarded] : versions)
            {
                ++countable;
                if (rewarded)
                    ++done;
            }
            if (total)
                rows.push_back(Acore::StringFormat("G,{},{},{},{},{},{},{},{},{}", h.group, h.id, total, countable, done,
                    uint32(h.era), uint32(h.low), uint32(h.high), Escape(h.name, 40)));
        }

        // The heading of where the player is: their zone, or the instance they're in.
        uint32 here = OTHER;
        if (AreaTableEntry const* zone = TopZone(player->GetZoneId()); zone && sData.byId.count(zone->ID))
            here = zone->ID;
        else if (sData.byId.count(INSTANCE_BASE + player->GetMapId()))
            here = INSTANCE_BASE + player->GetMapId();

        Send(player, "GR:" + req + ":" + std::to_string(rows.size()) + ":" + std::to_string(here));
        SendRows(player, "GD:" + req, rows);
        Send(player, "GE:" + req);
    }

    void HandleCategory(Player* player, std::string const& req, std::vector<std::string_view> const& args)
    {
        uint32 id = 0;
        auto itr = args.size() > 2 && ParseUInt(args[2], id) ? sData.byId.find(id) : sData.byId.end();
        if (itr == sData.byId.end())
        {
            SendError(player, req, "bad");
            return;
        }
        Heading const& h = sData.headings[itr->second];
        std::vector<std::string> rows;
        uint32 count = 0;
        uint32 total = 0;
        for (uint32 questId : h.quests)
        {
            Quest const* q = sObjectMgr->GetQuestTemplate(questId);
            if (!q || !CanSee(player, q) || ShownVersion(player, questId) != questId)
                continue;
            if (++total > MAX_HEADING_QUESTS)
                continue;
            AppendEntry(player, q, sData.entries[questId], &h, rows);
            ++count;
        }
        Send(player, "ZR:" + req + ":" + std::to_string(h.id) + ":" + std::to_string(count) + ":" + std::to_string(total));
        SendRows(player, "ZD:" + req, rows);
        Send(player, "ZE:" + req);
    }

    void HandleSearch(Player* player, std::string const& req, std::vector<std::string_view> const& args)
    {
        std::string text = args.size() > 2 ? Lower(args[2]) : std::string();
        if (text.size() < 3)
        {
            SendError(player, req, "bad");
            return;
        }
        std::vector<std::string> rows;
        uint32 count = 0;
        for (Heading const& h : sData.headings)
            for (uint32 questId : h.quests)
            {
                if (count >= MAX_SEARCH_RESULTS)
                    break;
                Entry const& e = sData.entries[questId];
                if (e.title.find(text) == std::string::npos)
                    continue;
                Quest const* q = sObjectMgr->GetQuestTemplate(questId);
                if (!q || !CanSee(player, q) || ShownVersion(player, questId) != questId)
                    continue;
                rows.push_back(Acore::StringFormat("C,{},{}", questId, h.id));
                AppendEntry(player, q, e, &h, rows);
                ++count;
            }
        Send(player, "XR:" + req + ":" + std::to_string(count));
        SendRows(player, "XD:" + req, rows);
        Send(player, "XE:" + req);
    }

    void HandleQuest(Player* player, std::string const& req, std::vector<std::string_view> const& args)
    {
        uint32 questId = 0;
        if (args.size() < 3 || !ParseUInt(args[2], questId))
        {
            SendError(player, req, "bad");
            return;
        }
        std::vector<std::string> rows;
        // Asked for a version that isn't listed: the one that is.
        if (Quest const* asked = sObjectMgr->GetQuestTemplate(questId); asked && CanSee(player, asked))
            questId = ShownVersion(player, questId);
        auto itr = sData.entries.find(questId);
        Quest const* q = sObjectMgr->GetQuestTemplate(questId);
        auto heading = itr != sData.entries.end() ? sData.byId.find(itr->second.heading) : sData.byId.end();
        if (q && heading != sData.byId.end() && CanSee(player, q))
        {
            rows.push_back(Acore::StringFormat("C,{},{}", questId, itr->second.heading));
            AppendEntry(player, q, itr->second, &sData.headings[heading->second], rows);
        }
        Send(player, "IR:" + req + ":" + std::string(rows.empty() ? "0" : "1"));
        SendRows(player, "ID:" + req, rows);
        Send(player, "IE:" + req);
    }

    bool GiverOf(uint32 questId, char& kind, uint32& entry, std::string& giver, std::string& where)
    {
        auto itr = sData.entries.find(questId);
        if (itr == sData.entries.end() || itr->second.giverKind == '-')
            return false;
        kind = itr->second.giverKind;
        entry = itr->second.giverEntry;
        giver = itr->second.giver;
        where = WhereOf(itr->second, nullptr);
        return true;
    }

    bool ShowGiver(Player* player, std::string const& req, uint32 questId)
    {
        auto itr = sData.entries.find(questId);
        if (itr == sData.entries.end())
            return false;
        GiverOption g = PickGiver(player, itr->second);
        if (!g.spot.placed)
            return false;
        Index::SendPoi(player, g.spot.map, g.spot.x, g.spot.y, g.name);
        Send(player, "M:" + req + ":ok:" + Escape(Index::WhereText(player, g.spot.map, g.spot.x, g.spot.y, ZoneOutside(g.spot.zone)), 120));
        return true;
    }

    std::vector<EventGiver> EventGivers(char kind)
    {
        std::vector<EventGiver> out;
        if (QueryResult result = WorldDatabase.Query("SELECT CAST(id AS UNSIGNED), CAST(quest AS UNSIGNED), CAST(eventEntry AS UNSIGNED) FROM {}",
            kind == 'C' ? "game_event_creature_quest" : "game_event_gameobject_quest"))
            do
            {
                Field* f = result->Fetch();
                out.push_back({ uint32(f[0].Get<uint64>()), uint32(f[1].Get<uint64>()), uint32(f[2].Get<uint64>()) });
            } while (result->NextRow());
        return out;
    }

    std::vector<std::pair<uint32, uint32>> CreatureGivers()
    {
        std::vector<std::pair<uint32, uint32>> out = AllGivers(*sObjectMgr->GetCreatureQuestRelationMap(), sPoolMgr->mQuestCreatureRelation);
        for (EventGiver const& g : EventGivers('C'))
            if (std::find(out.begin(), out.end(), std::make_pair(g.entry, g.quest)) == out.end())
                out.emplace_back(g.entry, g.quest);
        return out;
    }

    std::vector<std::pair<uint32, uint32>> ObjectGivers()
    {
        std::vector<std::pair<uint32, uint32>> out = AllGivers(*sObjectMgr->GetGOQuestRelationMap(), sPoolMgr->mQuestGORelation);
        for (EventGiver const& g : EventGivers('G'))
            if (std::find(out.begin(), out.end(), std::make_pair(g.entry, g.quest)) == out.end())
                out.emplace_back(g.entry, g.quest);
        return out;
    }

    bool Visible(Player* player, Quest const* quest)
    {
        return CanSee(player, quest);
    }

    bool GiverFor(Player* player, uint32 questId, char& kind, uint32& entry, std::string& giver, std::string& where)
    {
        auto itr = sData.entries.find(questId);
        if (itr == sData.entries.end() || itr->second.giverKind == '-')
            return false;
        GiverOption g = PickGiver(player, itr->second);
        kind = g.kind;
        entry = g.entry;
        giver = g.name;
        where = WhereOf(g.spot, nullptr);
        return true;
    }

    Contact StarterFor(Player* player, uint32 questId)
    {
        auto itr = sData.entries.find(questId);
        return itr != sData.entries.end() ? ContactOf(PickGiver(player, itr->second)) : Contact();
    }

    Contact EnderFor(Player* player, uint32 questId)
    {
        auto itr = sData.entries.find(questId);
        if (itr == sData.entries.end() || itr->second.enders.empty())
            return Contact();
        return ContactOf(PickOf(player, itr->second.enders.front(), itr->second.enders));
    }

    QuestState StateFor(Player* player, Quest const* q)
    {
        Entry none;
        auto itr = sData.entries.find(q->GetQuestId());
        Entry const& e = itr != sData.entries.end() ? itr->second : none;
        QuestState state = StateOf(player, q, e.era, e.eraEnd);
        if (state == QSTATE_AVAILABLE || state == QSTATE_LOW_LEVEL || state == QSTATE_PREREQ)
            if (!q->IsRepeatable() && !Countable(player, q, e))
                return QSTATE_LOCKED;
        return state;
    }

    std::vector<uint32> ChainFor(Player* player, Quest const* quest)
    {
        std::vector<uint32> out{ quest->GetQuestId() };
        for (Quest const* cur = quest; out.size() < 40;)
        {
            Quest const* needs = cur;
            uint32 before = NeededFor(player, cur);
            cur = before ? sObjectMgr->GetQuestTemplate(before) : nullptr;
            if (!cur || std::find(out.begin(), out.end(), before) != out.end())
                break;
            // Of a group that all has to be done, the others too.
            std::vector<uint32> group{ before };
            if (cur->GetExclusiveGroup() < 0)
                for (int32 id : needs->prevQuests)
                {
                    Quest const* other = id > 0 && uint32(id) != before ? sObjectMgr->GetQuestTemplate(uint32(id)) : nullptr;
                    if (other && other->GetExclusiveGroup() == cur->GetExclusiveGroup() && CanSee(player, other)
                        && std::find(out.begin(), out.end(), uint32(id)) == out.end())
                        group.push_back(uint32(id));
                }
            std::sort(group.rbegin(), group.rend());
            out.insert(out.end(), group.begin(), group.end());
        }
        std::reverse(out.begin(), out.end());
        return out;
    }

    uint32 PreviousFor(Player* player, Quest const* quest)
    {
        uint32 parent = ParentFor(player, quest);
        return parent && sObjectMgr->GetQuestTemplate(parent) ? parent : 0;
    }

    char GroupOfZone(uint32 zoneId)
    {
        AreaTableEntry const* zone = sAreaTableStore.LookupEntry(zoneId);
        return zone ? ZoneGroup(zone) : 'X';
    }
}
