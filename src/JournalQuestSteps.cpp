/*
 * mod-forever-journal: an instance's quests by when they're done. The addon's Quests tab sorts
 * them into what to do before going in, inside, after, and on another run; what it needs for that
 * is where each quest starts, where its objectives are and where it is handed in.
 *
 *   QS:<req>:<instance>  -> QR:<req>:<instance>:<stamp>, QD rows (below), QE: what never changes
 *                           while the character keeps its class and professions
 *   QP:<req>:<instance>  -> QR:<req>:<instance>:<stamp>, QD rows, QE: how far the player is
 *   QI:<req>:<quest>     -> QR:<req>:<quest>, QD rows (Q/R/S as Index::HandleQuests), QE; and for one
 *                           that's part of a chain, a row for each quest of it, in order:
 *                           H,<quest>,<part>,<QuestState>,<name>,<giver kind>,<giver>,<where>
 *                           and H,<quest>,0,<n> where it goes on as n separate quests
 *
 * QS rows:
 *   N,<quest>,<kind>,<level>,<min level>,<flags>,<start>,<end>,<quest before>,<next quest>,<skill it needs>,<name>
 *       kind: 1 one of the instance's quests, 2 one that lets you in, 0 another quest of a line
 *       flags: as Index::HandleQuests' Q rows, 128 a trade-in, 256 and 512 for the raid's 10 or 25
 *       player size; start and end: i inside, o outside
 *   G,<quest>,<kind C/G/I/->,<entry>,<giver>,<where>     who starts it
 *   E,<quest>,<kind C/G/->,<entry>,<name>,<where>        who takes it (left out when the giver does)
 *   O,<quest>,<K creature|U object|I item|E something else>,<entry>,<count>,<i|o>,<instance>,<boss>,<name>,<source>,<elsewhere>
 *       instance and boss: the journal boss it is or drops from, 0,-1 for anything else; source: the
 *       only creature or object an item comes from, when that's no boss
 *       elsewhere: the other instance it's found in, 0 when that's out in the world
 *   B,<quest>,<instance>,<boss>      another boss the thing above takes
 *   D,<quest>,<B boss|C creature|G object|M many>,<instance>,<boss>,<name>  what drops the item that starts it in here
 *   W,<quest>,<item>,<name>          a trade-in's only reward
 *   T,<quest>,<note>
 *   V,<quest>/<quest>/...            a line that takes more than one visit, in order
 *
 * QP rows:
 *   <quest>,<QuestState>             QSTATE_REPUTATION and QSTATE_SKILL say why it's locked
 *   L,<quest>,<lead>,<steps>,<visit 0/1>,<lead's state>,<instances>,<lead's name>,<giver kind>,<giver>,<where>
 *       for a quest that needs earlier ones: the one to do now, how many come before the quest,
 *       whether one of them goes into the instance, and the other instances they go into, in order
 *       ("136/137", "-" for none)
 *
 * <stamp> is worked out from the quests listed: another one than QS's means its rows are out of
 * date (a profession learned since).
 */

#include "Journal.h"
#include "CreatureData.h"
#include "DBCStores.h"
#include "DatabaseEnv.h"
#include "DisableMgr.h"
#include "GameEventMgr.h"
#include "GameObject.h"
#include "ItemTemplate.h"
#include "Log.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "QueryResult.h"
#include "QuestDef.h"
#include "ReputationMgr.h"
#include "SharedDefines.h"
#include "StringFormat.h"
#include "Timer.h"
#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace Journal::QuestSteps
{
    namespace
    {
        constexpr uint32 FLAG_TRADE = 128;
        constexpr uint32 FLAG_10_PLAYER = 256;
        constexpr uint32 FLAG_25_PLAYER = 512;
        constexpr std::size_t MAX_LINE = 30;       // quests followed along a line
        constexpr uint32 MAX_WALK = 600;           // quests looked at to find the longest line
        constexpr uint32 OBJECT_BIT = 0x80000000;  // an object's entry among creatures'
        constexpr uint32 FACTION_ALDOR = 932;
        constexpr uint32 FACTION_SCRYERS = 934;

        // What the data can't say, checked by hand: quests whose objective is a script, an item made
        // from others or a creature that's never spawned.
        struct Override
        {
            uint32 quest;
            char start;     // i inside, o outside, 0 as worked out
            char goal;
            char end;
            uint32 map;     // the instance it belongs under, 0 as worked out
            bool hide;      // nobody can get it
            char side;      // only for 'A'lliance or 'H'orde, 0 as the quest says
        };
        // Parts of a quest line that look like a trade-in: an item for a reward, with a reputation or
        // for some classes only.
        constexpr uint32 NOT_TRADES[] =
        {
            9644,             // Nightbane
            8578, 8620, 8730, // the Scepter of the Shifting Sands: the goggles, Draconic for Dummies, the red shard
            7509, 7635,       // Quel'Serrar; the hunters' bow and staff
            24912,            // Shadowmourne
        };
        constexpr Override OVERRIDES[] =
        {
            { 2926, 0, 'o', 0, 0, false, 0 },     // Gnogaine: Irradiated Invaders are in front of Gnomeregan
            { 4743, 0, 'o', 0, 0, false, 0 },     // Seal of Ascension: Emberstrife, in Dustwallow Marsh
            { 8733, 'i', 0, 'o', 109, false, 0 }, // Eranikus, Tyrant of the Dream: Malfurion comes to the Sunken Temple; a wisp near Darnassus
            { 11354, 0, 'i', 0, 543, false, 0 },  // Wanted: Nazan's Riding Crop: his chest in Hellfire Ramparts
            // Wrath of the Lich King: who gives it stands in the Pit of Saron too, on the way in.
            { 24500, 'i', 0, 0, 668, false, 0 }, { 24802, 'i', 0, 0, 668, false, 0 },
            // An Unholy Alliance: a second Small Scroll that nothing drops, and the quest after it.
            { 14352, 0, 0, 0, 0, true, 0 }, { 14353, 0, 0, 0, 0, true, 0 },
            // Securing the Ramparts: Icecrown Citadel shows each side its own lieutenant.
            { 24870, 0, 0, 0, 0, false, 'H' }, { 24877, 0, 0, 0, 0, false, 'H' },
            { 24871, 0, 0, 0, 0, false, 'A' }, { 24876, 0, 0, 0, 0, false, 'A' },
            { 11454, 0, 0, 'i', 230, false, 0 },  // Seek the Saboteurs: Coren Direbrew, during Brewfest
            // Something is in the Air: Apothecary Hummel drops each side its own card.
            { 14483, 0, 0, 0, 0, false, 'H' }, { 24745, 0, 0, 0, 0, false, 'A' },
        };

        // Quests an instance lists though the data doesn't tie them to it: creatures only a script
        // brings in, things made on the spot, or stuff for sale elsewhere too but only found there.
        struct Also
        {
            uint32 quest;
            uint32 map;
            uint32 instance = 0; // which one, where a map holds two
        };
        constexpr Also ALSO[] =
        {
            { 1442, 48 }, { 9692, 48 },                             // the Corrupted Kor Gem
            { 6922, 48 },                                           // Baron Aquanis comes out of the Fathom Stone
            { 4463, 230 }, { 4482, 230 }, { 4483, 230 },            // the librams of Rumination, Tenacity and Resilience
            { 7737, 230 }, { 13662, 230 },                          // Dark Iron Residue
            { 5063, 229, 44 }, { 5067, 229, 44 }, { 5068, 229, 44 }, // the Pristine Hide of the Beast
            { 5166, 229, 44 }, { 5167, 229, 44 }, { 5124, 229, 44 }, // the Chromatic Carapace; Unfired Plate Gauntlets
            { 5103, 229, 44 }, { 5127, 229, 44 },                   // the smithy of Goraluk Anvilcrack
            { 5047, 229, 44 }, { 5160, 229, 44 }, { 6569, 229, 44 }, // Finkle Einhorn in the Beast, Awbee, the black dragonspawn
            { 8829, 289 }, { 8829, 329 },                           // Skin of Shadow, Frayed Abomination Stitching
            { 1192, 70 },                                           // Indurium Ore
            { 5305, 329 }, { 5307, 329 },                           // the Crimson Hammersmith, the Black Guard Swordsmith
            { 9257, 329 }, { 9269, 329 }, { 9270, 329 }, { 9271, 329 }, // Atiesh, on the Consecrated Earth
            { 9737, 329 }, { 7642, 329 },                           // the eternal flame; Stratholme Holy Water
            { 7629, 289 }, { 7647, 289 }, { 7666, 289 }, { 8258, 289 }, { 9723, 289 }, // the lab and the Great Ossuary; Dark Runes
            { 8950, 289 },                                          // Dark Runes
            { 5526, 429 }, { 7631, 429 }, { 7643, 429 },            // the Felvine, the Dreadsteed, the Ancient Equine Spirit
            { 7635, 249 }, { 8620, 249 }, { 8620, 409 },            // Onyxia's sinew; chapters of Draconic for Dummies
            { 8728, 469 }, { 9250, 533 },                           // Elementium Ore; the Splinters of Atiesh
            { 9836, 269 }, { 10902, 269 },                          // Medivh; the Rift Lords and Rift Keepers
            { 10094, 555 }, { 10886, 552 },                         // the Codex of Blood; Millhouse Manastorm
            { 10445, 550 },                                         // Kael'thas, for The Vials of Eternity
            { 24476, 632 }, { 24560, 632 },                         // the Crucible of Souls
        };

        // Single things a quest asks for that the data doesn't place.
        struct GoalOverride
        {
            uint32 quest;
            uint32 entry;       // what it asks for, 0 for something done
            uint32 map;         // where it is
            uint32 creature;    // the boss it takes, 0 for none
            char const* source = nullptr; // what it comes from, where the data can't say
        };
        constexpr GoalOverride GOALS[] =
        {
            { 7029, 17696, 1, 0 }, { 7041, 17696, 1, 0 },           // the orange pool is in front of Maraudon
            { 4024, 11230, 230, 9016 },                             // A Taste of Flame: Bael'Gar
            { 4866, 0, 229, 10596 },                                // Mother's Milk: Mother Smolderweb
            { 5127, 12847, 229, 10899 },                            // The Demon Forge: Goraluk Anvilcrack
            { 7509, 18492, 249, 10184 },                            // The Forging of Quel'Serrar: Onyxia
            { 10946, 0, 550, 19514 },                               // Ruse of the Ashtongue: Al'ar
            { 8201, 19880, 309, 14517 }, { 8201, 19880, 309, 14507 }, { 8201, 19880, 309, 14510 }, // A Collection of Heads:
            { 8201, 19880, 309, 14509 }, { 8201, 19880, 309, 14515 },                             // the five priests
            { 13821, 45814, 603, 32906 },                           // Heroic: Freya's Sigil, out of her gift
            { 5063, 12734, 329, 0 },                                // Enchanted Scarlet Thread
            { 9737, 17915, 329, 0 },                                // the eternal flame in the Alonsus Chapel
            { 2936, 0, 209, 0 },                                    // the Tablet of Theka
            { 2930, 9316, 90, 0 },                                  // the Prismatic Punch Card
            { 7046, 0, 349, 0 }, { 7067, 17758, 349, 0 },           // the ritual of Celebras; the Amulet of Union
            { 5282, 11122, 329, 0 }, { 8945, 0, 329, 0 },           // the restless souls; Ysida Harmon
            { 9645, 0, 532, 0 },                                    // the Master's Terrace
            { 9738, 17894, 546, 0 },                                // Windcaller Claw
            { 10981, 31941, 557, 0 },                               // Yor, in the stasis chamber
            { 10168, 19480, 530, 0 },                               // the ancestors in Nagrand
            { 4201, 11413, 1, 0 },                                  // the Golakka Hot Springs fill Nagmara's Vial
            { 8961, 21989, 1, 0 },                                  // the Cinder of Cynders, from a duke in Silithus
            { 6981, 0, 1, 0 }, { 2843, 0, 0, 0 }, { 8240, 0, 0, 0 }, // Ratchet; Scooty; the Altar of Zanza
            { 4121, 11286, 0, 0 },                                  // Grark Lorkrub's Thorium Shackles
            { 9692, 24225, 389, 0, "Zelemar the Wrathful: click the Blood Filled Orb" }, // only the orb brings him in
            { 9831, 24514, 555, 0 }, { 9832, 24487, 545, 0 }, { 9832, 24488, 552, 0 }, // the Arcane Containers' key fragments
        };

        // Atiesh's quests take anyone, but only these classes can pick up its splinters.
        constexpr uint32 ATIESH_QUESTS[] = { 9250, 9251, 9257, 9269, 9270, 9271 };
        constexpr uint32 ATIESH_SPLINTER = 22726;

        struct Note
        {
            uint32 quest;
            char const* text;
        };
        constexpr Note NOTES[] =
        {
            { 1486, "In a hidden cave above the entrance: climb the hill behind it and drop down" },
            { 1487, "In a hidden cave above the entrance: climb the hill behind it and drop down" },
            { 3801, "Only a ghost can talk to him: go while you're dead" },
            { 3802, "Only a ghost can talk to him: go while you're dead" },
            { 10900, "Inside the Slave Pens, on Heroic" },
            { 10901, "Inside the Slave Pens, on Heroic" },
        };

        // One thing a quest asks for.
        struct Goal
        {
            char kind = 'E';           // K creature, U object, I item, E an event or a place
            uint32 entry = 0;
            uint32 count = 1;
            bool questItem = true;     // an item only quests use: found inside when it's there at all
            std::string name;
            std::string source;        // the only thing an item comes from
            int32 mark = -1;           // which of the client's quest map marks are its
            bool allBosses = false;    // it takes every one of the bosses, not any
            std::set<uint32> maps;     // where it's found, empty when nobody knows
            std::vector<std::pair<uint32, uint32>> bosses; // (instance, boss) it is or only drops from
        };

        struct Step
        {
            std::vector<Goal> goals;
            std::set<uint32> itemStart; // where the item starting it is found
            bool startsFromItem = false;
            uint32 startItem = 0;
            std::vector<std::pair<uint32, uint32>> startBosses; // (instance, boss) that item drops from
            std::map<uint32, std::set<uint32>> startOthers;     // map -> what else has it there
            uint32 startSummoned = 0;                           // the only one that has it, when nothing spawns it
            std::set<uint32> events;    // the world events everyone who starts it is only there for
            char startKind = '-';       // who the database says starts and takes it, spawned or not
            char endKind = '-';
            std::vector<std::set<uint32>> contacts; // where each creature or object that gives or takes it is
            uint32 startEntry = 0;
            uint32 endEntry = 0;
            bool trade = false;
            uint32 upgrades = 0;        // the piece of gear another quest gave that it trades up
        };

        struct Data
        {
            std::unordered_map<uint32, Step> steps;
            std::unordered_map<uint32, std::vector<uint32>> next; // quest -> the ones that follow it
            std::unordered_set<uint32> rewarded;                  // items another quest hands out
        };

        Data sData;

        Override const* OverrideOf(uint32 questId)
        {
            for (Override const& o : OVERRIDES)
                if (o.quest == questId)
                    return &o;
            return nullptr;
        }

        // ---- where items come from --------------------------------------------------------------

        using Sources = std::unordered_map<uint32, std::unordered_set<uint32>>; // item -> loot ids

        // The loot ids of a table that hold a wanted item, directly or through references.
        Sources ReadTable(char const* table, std::unordered_set<uint32> const& items,
            std::unordered_map<uint32, std::unordered_set<uint32>> const& itemsOfReference)
        {
            Sources out;
            if (QueryResult result = WorldDatabase.Query("SELECT CAST(Entry AS UNSIGNED), CAST(Item AS UNSIGNED), "
                "CAST(ABS(Reference) AS UNSIGNED) FROM {}", table))
                do
                {
                    Field* f = result->Fetch();
                    uint32 loot = uint32(f[0].Get<uint64>());
                    uint32 item = uint32(f[1].Get<uint64>());
                    uint32 reference = uint32(f[2].Get<uint64>());
                    if (reference)
                    {
                        if (auto itr = itemsOfReference.find(reference); itr != itemsOfReference.end())
                            for (uint32 i : itr->second)
                                out[i].insert(loot);
                    }
                    else if (items.count(item))
                        out[item].insert(loot);
                } while (result->NextRow());
            return out;
        }

        // reference -> the wanted items in it, also through the references it uses itself.
        std::unordered_map<uint32, std::unordered_set<uint32>> ReadReferences(std::unordered_set<uint32> const& items)
        {
            std::unordered_map<uint32, std::unordered_set<uint32>> found;
            std::vector<std::pair<uint32, uint32>> uses; // (reference, a reference in it)
            if (QueryResult result = WorldDatabase.Query("SELECT CAST(Entry AS UNSIGNED), CAST(Item AS UNSIGNED), "
                "CAST(ABS(Reference) AS UNSIGNED) FROM reference_loot_template"))
                do
                {
                    Field* f = result->Fetch();
                    uint32 entry = uint32(f[0].Get<uint64>());
                    if (uint32 inner = uint32(f[2].Get<uint64>()))
                        uses.emplace_back(entry, inner);
                    else if (uint32 item = uint32(f[1].Get<uint64>()); items.count(item))
                        found[entry].insert(item);
                } while (result->NextRow());
            for (uint8 pass = 0; pass < 6; ++pass)
            {
                bool grew = false;
                for (auto const& [outer, inner] : uses)
                {
                    auto itr = found.find(inner);
                    if (itr == found.end() || outer == inner)
                        continue;
                    std::unordered_set<uint32> const add = itr->second;
                    std::unordered_set<uint32>& into = found[outer];
                    std::size_t before = into.size();
                    into.insert(add.begin(), add.end());
                    grew = grew || into.size() != before;
                }
                if (!grew)
                    break;
            }
            return found;
        }

        // ---- relative to an instance ------------------------------------------------------------

        bool ListedOn(uint32 questId, uint32 map)
        {
            return Index::QuestMap(questId) == map
                || std::any_of(std::begin(ALSO), std::end(ALSO), [&](Also const& a) { return a.quest == questId && a.map == map; });
        }

        // Found in the journal's instances and nowhere else, one or two of them.
        bool OnlyInstances(std::set<uint32> const& maps)
        {
            Index::Place place;
            return !maps.empty() && maps.size() <= 2
                && std::all_of(maps.begin(), maps.end(), [&](uint32 map) { return Index::FindInstanceOnMap(map, place); });
        }

        // Whether a quest starts (or, with ender, ends) inside the instance on a map.
        bool ContactInside(Quest const* q, Step const& step, Quests::Contact const& c, uint32 map, bool ender)
        {
            uint32 questId = q->GetQuestId();
            if (Override const* o = OverrideOf(questId); ender && o && o->end)
                return o->end == 'i' && (!o->map || o->map == map);
            if (!ender)
            {
                if (Override const* o = OverrideOf(questId); o && o->start)
                    return o->start == 'i' && (!o->map || o->map == map);
                if (step.startsFromItem && !step.itemStart.empty())
                    return step.itemStart.count(map) != 0;
            }
            if (c.placed)
                return c.map == map;
            // Nobody known, or someone who only appears during the instance's events.
            return ListedOn(questId, map);
        }

        bool GoalInside(Quest const* q, Goal const& goal, uint32 map, bool startsInside)
        {
            uint32 questId = q->GetQuestId();
            if (Override const* o = OverrideOf(questId); o && o->goal)
                return o->goal == 'i';
            if (!goal.maps.empty())
                return goal.maps.count(map) && (goal.questItem || goal.maps.size() == 1 || (goal.kind != 'I' && OnlyInstances(goal.maps)));
            // Not found anywhere: where the client's quest map marks it.
            if (QuestPOIVector const* pois = sObjectMgr->GetQuestPOIVector(questId))
            {
                bool any = false;
                for (QuestPOI const& poi : *pois)
                    if (poi.ObjectiveIndex != -1 && (goal.mark < 0 || poi.ObjectiveIndex == goal.mark))
                    {
                        any = true;
                        if (poi.MapId == map)
                            return true;
                    }
                if (any)
                    return false;
            }
            // Another quest's reward, or something made or bought; but what a quest given in there
            // asks for and nothing drops is made in there too (a potion mixed on the spot).
            if (goal.kind == 'I' && sData.rewarded.count(goal.entry))
                return false;
            if (goal.kind == 'I' && !goal.questItem)
                if (ItemTemplate const* proto = sObjectMgr->GetItemTemplate(goal.entry);
                    !startsInside || !proto || proto->Class == ITEM_CLASS_TRADE_GOODS || proto->Class == ITEM_CLASS_REAGENT)
                    return false;
            return ListedOn(questId, map);
        }

        Step const& StepOf(uint32 questId)
        {
            static Step const none;
            auto itr = sData.steps.find(questId);
            return itr != sData.steps.end() ? itr->second : none;
        }

        // The other instance a thing is found in (of two, the one the quest goes to anyway); 0 when
        // it's inside this one or out in the world.
        uint32 GoalElsewhere(uint32 questId, Goal const& goal, uint32 map)
        {
            if (goal.maps.count(map) || !OnlyInstances(goal.maps))
                return goal.bosses.size() == 1 && goal.maps.empty() ? goal.bosses.front().first : 0;
            for (auto const& [other, instance] : Index::InstancesOf(questId))
                if (goal.maps.count(other))
                    return instance;
            Index::Place place;
            return Index::FindInstanceOnMap(*goal.maps.begin(), place) ? place.instance : 0;
        }

        // Which parts of a quest are inside the instance.
        struct Parts
        {
            bool start = false;
            bool goal = false;   // any of what it asks for
            bool end = false;

            bool Any() const { return start || goal || end; }
        };

        Parts PartsOf(Player* player, Quest const* q, uint32 map)
        {
            Step const& step = StepOf(q->GetQuestId());
            Parts p;
            p.start = ContactInside(q, step, Quests::StarterFor(player, q->GetQuestId()), map, false);
            p.end = ContactInside(q, step, Quests::EnderFor(player, q->GetQuestId()), map, true);
            for (Goal const& goal : step.goals)
                p.goal = p.goal || GoalInside(q, goal, map, p.start);
            return p;
        }

        // ---- what the player is shown -----------------------------------------------------------

        // Who starts (or takes) a quest; when the Quests tab doesn't know (someone only a script
        // brings in), who the database says, without a place.
        Quests::Contact ContactFor(Player* player, uint32 questId, bool ender)
        {
            Quests::Contact c = ender ? Quests::EnderFor(player, questId) : Quests::StarterFor(player, questId);
            Step const& step = StepOf(questId);
            if (c.kind == '-')
            {
                c.kind = ender ? step.endKind : step.startKind;
                c.entry = ender ? step.endEntry : step.startEntry;
                if (c.kind == 'C')
                {
                    if (CreatureTemplate const* t = sObjectMgr->GetCreatureTemplate(c.entry))
                        c.name = t->Name;
                }
                else if (c.kind == 'G')
                    if (GameObjectTemplate const* t = sObjectMgr->GetGameObjectTemplate(c.entry))
                        c.name = t->name;
            }
            // An item: the instance it drops in.
            if (!ender && c.kind == 'I' && step.itemStart.size() == 1)
            {
                Index::Place place;
                if (Index::FindInstanceOnMap(*step.itemStart.begin(), place))
                    c.where = place.name;
            }
            return c;
        }

        // What drops the item that starts a quest on an instance's map: each boss when it's up to
        // three of them, the one creature or object, or many.
        void AppendDrops(uint32 questId, Step const& step, uint32 map, std::vector<std::string>& rows)
        {
            std::set<uint32> others;
            if (auto itr = step.startOthers.find(map); itr != step.startOthers.end())
                for (uint32 entry : itr->second)
                    others.insert(entry & OBJECT_BIT ? entry : Index::BaseCreature(entry));
            if (step.startSummoned)
                others.insert(step.startSummoned);
            if (!step.startBosses.empty() && step.startBosses.size() <= 3 && others.size() <= 2)
            {
                for (auto const& [instance, boss] : step.startBosses)
                    rows.push_back(Acore::StringFormat("D,{},B,{},{},-", questId, instance, boss));
                return;
            }
            if (step.startBosses.empty() && others.empty())
                return;
            if (!step.startBosses.empty() || others.size() > 1)
            {
                rows.push_back(Acore::StringFormat("D,{},M,0,-1,-", questId));
                return;
            }
            uint32 entry = *others.begin();
            if (entry & OBJECT_BIT)
            {
                if (GameObjectTemplate const* t = sObjectMgr->GetGameObjectTemplate(entry & ~OBJECT_BIT))
                    rows.push_back(Acore::StringFormat("D,{},G,0,-1,{}", questId, Escape(t->name, 40)));
            }
            else if (CreatureTemplate const* t = sObjectMgr->GetCreatureTemplate(entry))
                rows.push_back(Acore::StringFormat("D,{},C,0,-1,{}", questId, Escape(t->Name, 40)));
        }

        // Whether the world event a quest belongs to is on; true for any other quest.
        bool InSeason(Quest const* q, Step const& step)
        {
            auto on = [](uint32 event) { return sGameEventMgr->IsActiveEvent(uint16(event)); };
            if (!step.events.empty())
                return std::any_of(step.events.begin(), step.events.end(), on);
            switch (-q->GetZoneOrSort())
            {
                case QUEST_SORT_MIDSUMMER: return on(1);
                case QUEST_SORT_LUNAR_FESTIVAL: return on(7);
                case QUEST_SORT_LOVE_IS_IN_THE_AIR: return on(8);
                case QUEST_SORT_NOBLEGARDEN: return on(9);
                case QUEST_SORT_BREWFEST: return on(24);
                case QUEST_SORT_SEASONAL: case QUEST_SORT_SPECIAL: return false;
                default: return true;
            }
        }

        // A quest that can be the character's: not another profession's, not the other Shattrath
        // faction's. (Race and class are checked before.) Game masters see all.
        bool Relevant(Player* player, Quest const* q)
        {
            uint32 questId = q->GetQuestId();
            if (Override const* o = OverrideOf(questId); o && o->hide)
                return false;
            if (player->IsGameMaster())
                return true;
            if (player->GetQuestStatus(questId) != QUEST_STATUS_NONE)
                return true;
            // A holiday's quest outside the holiday.
            Step const& step = StepOf(questId);
            if (!InSeason(q, step))
                return false;
            if (player->IsQuestRewarded(questId))
                return true;
            if (Override const* o = OverrideOf(questId); o && o->side && (o->side == 'A') != (player->GetTeamId() == TEAM_ALLIANCE))
                return false;
            // Someone the Quests tab doesn't know (a script brings them in), of the other side.
            if (step.startKind == 'C' && Quests::StarterFor(player, questId).kind == '-')
                if (CreatureTemplate const* t = sObjectMgr->GetCreatureTemplate(step.startEntry))
                    if (FactionTemplateEntry const* theirs = sFactionTemplateStore.LookupEntry(t->faction))
                        if (FactionTemplateEntry const* mine = player->GetFactionTemplateEntry(); mine && theirs->IsHostileTo(*mine))
                            return false;
            // Trading up a ring or trinket they don't have.
            if (step.upgrades && !player->HasItemCount(step.upgrades, 1, true))
                return false;
            // One that starts from, or asks for, something another class's (Atiesh's splinters).
            auto otherClass = [player](uint32 item)
            {
                ItemTemplate const* proto = item ? sObjectMgr->GetItemTemplate(item) : nullptr;
                return proto && !(proto->AllowableClass & player->getClassMask());
            };
            if (std::find(std::begin(ATIESH_QUESTS), std::end(ATIESH_QUESTS), questId) != std::end(ATIESH_QUESTS) && otherClass(ATIESH_SPLINTER))
                return false;
            if (otherClass(step.startItem) || std::any_of(step.goals.begin(), step.goals.end(),
                [&](Goal const& goal) { return goal.kind == 'I' && otherClass(goal.entry); }))
                return false;
            if (q->GetRequiredSkill() && !player->HasSkill(q->GetRequiredSkill()))
                return false;
            // One that follows another class's: Quel'Serrar, after a book only warriors and paladins can read.
            Quest const* needs = q;
            for (uint8 i = 0; i < 40 && needs->GetPrevQuestId() > 0; ++i)
            {
                uint32 before = uint32(needs->GetPrevQuestId());
                needs = sObjectMgr->GetQuestTemplate(before);
                if (!needs || player->IsQuestRewarded(before))
                    break;
                if (!player->SatisfyQuestClass(needs, false) || otherClass(StepOf(before).startItem))
                    return false;
            }
            // One that follows another profession's.
            Quest const* cur = q;
            for (uint8 i = 0; i < 10; ++i)
            {
                uint32 before = Quests::PreviousFor(player, cur);
                if (!before || player->IsQuestRewarded(before))
                    break;
                cur = sObjectMgr->GetQuestTemplate(before);
                if (cur->GetRequiredSkill() && !player->HasSkill(cur->GetRequiredSkill()))
                    return false;
            }
            if (uint32 faction = q->GetRequiredMinRepFaction(); faction == FACTION_ALDOR || faction == FACTION_SCRYERS)
                if (player->GetReputationRank(faction) < REP_NEUTRAL)
                    return false;

            // One that only pays in recipes of a profession they don't have.
            bool recipes = false;
            auto useful = [&](uint32 item)
            {
                ItemTemplate const* proto = item ? sObjectMgr->GetItemTemplate(item) : nullptr;
                if (!proto)
                    return false;
                if (proto->Class != ITEM_CLASS_RECIPE || !proto->RequiredSkill || player->HasSkill(proto->RequiredSkill))
                    return true;
                recipes = true;
                return false;
            };
            for (uint32 item : q->RewardItemId)
                if (useful(item))
                    return true;
            for (uint32 item : q->RewardChoiceItemId)
                if (useful(item))
                    return true;
            return !recipes;
        }

        struct Shown
        {
            uint32 map = 0;
            std::vector<uint32> quests;                // the instance's own
            std::vector<uint32> entry;                 // the ones that let them in
            std::vector<std::vector<uint32>> lines;    // the lines that take more than one visit
            std::vector<uint32> all;                   // each once, in that order
            uint32 stamp = 0;
        };

        // The line from a quest on that goes into the instance most often. inside: whether the
        // player is still in there after the quest before.
        struct Walk
        {
            Player* player;
            uint32 map;
            uint32 looked = 0;
            std::unordered_map<uint32, Parts> parts;

            Parts const& Of(Quest const* q)
            {
                auto itr = parts.find(q->GetQuestId());
                if (itr == parts.end())
                    itr = parts.emplace(q->GetQuestId(), PartsOf(player, q, map)).first;
                return itr->second;
            }

            uint32 From(Quest const* q, bool inside, std::vector<uint32>& path, std::vector<uint32>& best)
            {
                Parts const p = Of(q);
                uint32 visits = 0;
                for (int8 part : { int8(p.start), int8(p.goal ? 1 : -1), int8(p.end) })
                {
                    if (part < 0)
                        continue;
                    if (part && !inside)
                        ++visits;
                    inside = part != 0;
                }
                path.push_back(q->GetQuestId());
                uint32 most = 0;
                std::vector<uint32> rest;
                auto next = sData.next.find(q->GetQuestId());
                if (next != sData.next.end() && path.size() < MAX_LINE)
                    for (uint32 id : next->second)
                    {
                        if (++looked > MAX_WALK || std::find(path.begin(), path.end(), id) != path.end())
                            continue;
                        Quest const* follow = sObjectMgr->GetQuestTemplate(id);
                        if (!follow || follow->IsRepeatable() || StepOf(id).trade || !Quests::Visible(player, follow)
                            || !Relevant(player, follow))
                            continue;
                        std::vector<uint32> after;
                        uint32 more = From(follow, inside, path, after);
                        if (more > most)
                        {
                            most = more;
                            rest = std::move(after);
                        }
                    }
                path.pop_back();
                best.assign(1, q->GetQuestId());
                best.insert(best.end(), rest.begin(), rest.end());
                return visits + most;
            }
        };

        bool Collect(Player* player, uint32 instance, Shown& out)
        {
            std::vector<uint32> listed;
            if (!Index::QuestsFor(player, instance, out.map, listed))
                return false;
            for (uint32 questId : listed)
                if (Quest const* q = sObjectMgr->GetQuestTemplate(questId); q && Relevant(player, q))
                {
                    if (out.quests.size() >= GetConfig().maxQuestsPerInstance)
                        break;
                    out.quests.push_back(questId);
                }
            for (uint32 questId : Index::EntryQuests(player, instance))
                if (sObjectMgr->GetQuestTemplate(questId))
                    out.entry.push_back(questId);

            // Lines: from every quest that no other one of the instance's comes before.
            std::unordered_set<uint32> own(out.quests.begin(), out.quests.end());
            Walk walk{ player, out.map, 0, {} };
            for (uint32 questId : out.quests)
            {
                Quest const* q = sObjectMgr->GetQuestTemplate(questId);
                if (StepOf(questId).trade || q->IsRepeatable())
                    continue;
                bool first = true;
                std::unordered_set<uint32> seen{ questId };
                Quest const* cur = q;
                while (first && seen.size() < MAX_LINE)
                {
                    uint32 before = Quests::PreviousFor(player, cur);
                    if (!before || !seen.insert(before).second)
                        break;
                    first = !own.count(before);
                    cur = sObjectMgr->GetQuestTemplate(before);
                }
                if (!first)
                    continue;
                walk.looked = 0;
                std::vector<uint32> path, best;
                if (walk.From(q, false, path, best) > 1)
                    out.lines.push_back(std::move(best));
            }

            // One that's the end of another (it joins it further on) is that one.
            std::vector<std::vector<uint32>> lines;
            for (std::size_t i = 0; i < out.lines.size(); ++i)
            {
                bool part = false;
                for (std::size_t j = 0; j < out.lines.size() && !part; ++j)
                    part = i != j && out.lines[i].size() < out.lines[j].size()
                        && std::equal(out.lines[i].rbegin(), out.lines[i].rend(), out.lines[j].rbegin());
                if (!part)
                    lines.push_back(out.lines[i]);
            }
            out.lines = std::move(lines);

            std::unordered_set<uint32> have;
            auto add = [&](uint32 questId)
            {
                if (have.insert(questId).second)
                    out.all.push_back(questId);
            };
            for (uint32 questId : out.quests)
                add(questId);
            for (uint32 questId : out.entry)
                add(questId);
            for (std::vector<uint32> const& line : out.lines)
                for (uint32 questId : line)
                    add(questId);
            out.stamp = uint32(out.all.size());
            for (uint32 questId : out.all)
                out.stamp = out.stamp * 31 + questId;
            out.stamp &= 0xFFFFFF; // an exact number in the client's Lua, however it's printed
            return true;
        }

        uint32 FlagsOf(Quest const* q)
        {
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
                    flags |= 32;
                    break;
                case QUEST_TYPE_RAID_10:
                    flags |= 32 | FLAG_10_PLAYER;
                    break;
                case QUEST_TYPE_RAID_25:
                    flags |= 32 | FLAG_25_PLAYER;
                    break;
                default:
                    break;
            }
            if (q->GetRequiredClasses() || (q->GetZoneOrSort() < 0 && ClassByQuestSort(-q->GetZoneOrSort())))
                flags |= 64;
            return flags;
        }

        QuestState StateFor(Player* player, Quest const* q)
        {
            QuestState state = Quests::StateFor(player, q);
            if (state != QSTATE_LOCKED)
                return state;
            if (uint32 faction = q->GetRequiredMinRepFaction())
                if (player->GetReputation(faction) < q->GetRequiredMinRepValue())
                    return QSTATE_REPUTATION;
            if (uint32 skill = q->GetRequiredSkill())
                if (player->HasSkill(skill) && player->GetSkillValue(skill) < q->GetRequiredSkillValue())
                    return QSTATE_SKILL;
            return state;
        }

        Shown const* FindShown(Player* player, std::string const& req, std::vector<std::string_view> const& args, Shown& shown,
            uint32& instance)
        {
            if (args.size() < 3 || !ParseUInt(args[2], instance) || !Collect(player, instance, shown))
            {
                SendError(player, req, "bad");
                return nullptr;
            }
            return &shown;
        }
    }

    void Gather()
    {
        uint32 start = getMSTime();
        sData = Data();

        std::unordered_map<uint32, std::unordered_set<uint32>> creatureMaps = Index::CreatureMaps();
        std::unordered_map<uint32, std::unordered_set<uint32>> objectMaps;
        for (auto const& [spawnId, data] : sObjectMgr->GetAllGOData())
            objectMaps[data.id].insert(data.mapid);

        std::unordered_set<uint32> items;
        std::unordered_map<uint32, uint32> itemStarter; // quest -> the item starting it
        for (auto const& [questId, quest] : sObjectMgr->GetQuestTemplates())
        {
            for (uint32 item : quest->RequiredItemId)
                if (item)
                    items.insert(item);
            for (uint32 item : quest->RewardItemId)
                if (item)
                    sData.rewarded.insert(item);
            for (uint32 item : quest->RewardChoiceItemId)
                if (item)
                    sData.rewarded.insert(item);
        }
        for (auto const& [entry, proto] : *sObjectMgr->GetItemTemplateStore())
            if (proto.StartQuest)
            {
                itemStarter.emplace(proto.StartQuest, entry);
                items.insert(entry);
            }

        // The containers holding one count as places to find it too.
        std::unordered_map<uint32, std::unordered_set<uint32>> containers; // item -> containers
        {
            Sources const inside = ReadTable("item_loot_template", items, ReadReferences(items));
            for (auto const& [item, found] : inside)
                for (uint32 container : found)
                {
                    containers[item].insert(container);
                    items.insert(container);
                }
        }

        auto const references = ReadReferences(items);
        Sources const creatureLoot = ReadTable("creature_loot_template", items, references);
        Sources const pocketLoot = ReadTable("pickpocketing_loot_template", items, references);
        Sources const skinLoot = ReadTable("skinning_loot_template", items, references);
        Sources const objectLoot = ReadTable("gameobject_loot_template", items, references);

        std::unordered_map<uint32, std::vector<uint32>> byLoot, byPocket, bySkin, byObject;
        std::unordered_map<uint32, std::vector<uint32>> creditedBy; // creature -> the ones whose death counts as its
        for (auto const& [entry, cinfo] : *sObjectMgr->GetCreatureTemplates())
        {
            if (cinfo.lootid)
                byLoot[cinfo.lootid].push_back(entry);
            if (cinfo.pickpocketLootId)
                byPocket[cinfo.pickpocketLootId].push_back(entry);
            if (cinfo.SkinLootId)
                bySkin[cinfo.SkinLootId].push_back(entry);
            for (uint32 credit : cinfo.KillCredit)
                if (credit)
                    creditedBy[credit].push_back(entry);
        }
        for (auto const& [entry, go] : *sObjectMgr->GetGameObjectTemplates())
            if (uint32 loot = go.GetLootId())
                byObject[loot].push_back(entry);
        std::unordered_map<uint32, std::unordered_set<uint32>> sellers;
        if (QueryResult result = WorldDatabase.Query("SELECT CAST(entry AS UNSIGNED), CAST(item AS UNSIGNED) FROM npc_vendor WHERE item > 0"))
            do
            {
                Field* f = result->Fetch();
                if (uint32 item = uint32(f[1].Get<uint64>()); items.count(item))
                    sellers[item].insert(uint32(f[0].Get<uint64>()));
            } while (result->NextRow());

        struct Found
        {
            std::set<uint32> maps;
            std::set<std::pair<uint32, uint32>> bosses;
            std::map<uint32, std::set<uint32>> others; // map -> what has it there that's no boss
            std::set<uint32> unplaced;                 // creatures nothing spawns (summoned ones)
        };
        auto addCreature = [&](Found& found, uint32 creature)
        {
            auto itr = creatureMaps.find(Index::BaseCreature(creature));
            Index::Place place;
            bool boss = Index::FindBossOf(creature, place) && place.boss < 100; // rares count as creatures
            if (itr != creatureMaps.end())
                found.maps.insert(itr->second.begin(), itr->second.end());
            if (boss)
                found.bosses.emplace(place.instance, place.boss);
            else if (itr != creatureMaps.end())
                for (uint32 map : itr->second)
                    found.others[map].insert(creature);
            else
                found.unplaced.insert(Index::BaseCreature(creature));
        };
        auto addObject = [&](Found& found, uint32 object)
        {
            auto itr = objectMaps.find(object);
            Index::Place place;
            bool boss = Index::FindBossOfChest(object, place);
            if (itr != objectMaps.end())
                found.maps.insert(itr->second.begin(), itr->second.end());
            if (boss)
                found.bosses.emplace(place.instance, place.boss);
            else if (itr != objectMaps.end())
                for (uint32 map : itr->second)
                    found.others[map].insert(object | OBJECT_BIT);
        };
        auto findItem = [&](auto&& self, Found& found, uint32 item, uint8 depth) -> void
        {
            auto each = [&](Sources const& from, std::unordered_map<uint32, std::vector<uint32>> const& owners, auto&& add)
            {
                if (auto itr = from.find(item); itr != from.end())
                    for (uint32 loot : itr->second)
                        if (auto owner = owners.find(loot); owner != owners.end())
                            for (uint32 entry : owner->second)
                                add(found, entry);
            };
            each(creatureLoot, byLoot, addCreature);
            each(pocketLoot, byPocket, addCreature);
            each(skinLoot, bySkin, addCreature);
            each(objectLoot, byObject, addObject);
            if (auto itr = sellers.find(item); itr != sellers.end())
                for (uint32 creature : itr->second)
                    if (auto maps = creatureMaps.find(Index::BaseCreature(creature)); maps != creatureMaps.end())
                        for (uint32 map : maps->second)
                        {
                            found.maps.insert(map);
                            found.others[map].insert(creature);
                        }
            if (auto itr = containers.find(item); itr != containers.end() && depth < 2)
                for (uint32 container : itr->second)
                    if (container != item)
                        self(self, found, container, depth + 1);
        };
        // The bosses it's got from: when nothing else in their instance has it, or, for a single
        // thing, hardly anything (a second Arugal in the intro of Shadowfang Keep).
        auto onlyBosses = [&](Found const& found, uint32 count)
        {
            std::vector<std::pair<uint32, uint32>> out;
            for (auto const& boss : found.bosses)
            {
                Index::Place place;
                std::size_t shared = 0;
                for (auto const& [map, others] : found.others)
                    if (Index::FindInstanceOnMap(map, place) && place.instance == boss.first)
                        shared = std::max(shared, others.size());
                if (!shared || (count == 1 && shared <= 2))
                    out.push_back(boss);
            }
            return out;
        };
        auto onlySource = [](Found const& found) -> std::string
        {
            std::set<uint32> all;
            for (auto const& [map, others] : found.others)
                all.insert(others.begin(), others.end());
            if (all.size() != 1 || !found.bosses.empty())
                return "";
            uint32 entry = *all.begin();
            if (entry & OBJECT_BIT)
            {
                GameObjectTemplate const* t = sObjectMgr->GetGameObjectTemplate(entry & ~OBJECT_BIT);
                return t ? t->name : "";
            }
            CreatureTemplate const* t = sObjectMgr->GetCreatureTemplate(entry);
            return t ? t->Name : "";
        };

        // Exploration quests: where their area triggers are.
        std::unordered_map<uint32, std::set<uint32>> triggerMaps;
        if (QueryResult result = WorldDatabase.Query("SELECT CAST(id AS UNSIGNED), CAST(quest AS UNSIGNED) FROM areatrigger_involvedrelation"))
            do
            {
                Field* f = result->Fetch();
                if (AreaTrigger const* trigger = sObjectMgr->GetAreaTrigger(uint32(f[0].Get<uint64>())))
                    triggerMaps[uint32(f[1].Get<uint64>())].insert(trigger->map);
            } while (result->NextRow());

        for (auto const& [questId, q] : sObjectMgr->GetQuestTemplates())
        {
            Step& step = sData.steps[questId];
            bool creatures = false;
            bool gear = false;
            uint32 firstItem = 0;
            for (uint8 i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
            {
                int32 target = q->RequiredNpcOrGo[i];
                if (!target)
                    continue;
                creatures = true;
                Goal goal;
                goal.mark = i;
                goal.count = std::max<uint32>(q->RequiredNpcOrGoCount[i], 1);
                Found found;
                if (target > 0)
                {
                    goal.kind = 'K';
                    goal.entry = uint32(target);
                    if (CreatureTemplate const* t = sObjectMgr->GetCreatureTemplate(goal.entry))
                        goal.name = t->Name;
                    addCreature(found, goal.entry);
                    if (auto itr = creditedBy.find(goal.entry); itr != creditedBy.end())
                        for (uint32 creature : itr->second)
                            addCreature(found, creature);
                    // Counted for something the player does, not for a death.
                    if (q->HasSpecialFlag(QUEST_SPECIAL_FLAGS_CAST))
                        goal.kind = 'U';
                }
                else
                {
                    goal.kind = 'U';
                    goal.entry = uint32(-target);
                    if (GameObjectTemplate const* t = sObjectMgr->GetGameObjectTemplate(goal.entry))
                        goal.name = t->name;
                    addObject(found, goal.entry);
                }
                // The words the quest log uses, when the quest has its own.
                if (!q->ObjectiveText[i].empty())
                {
                    goal.name = q->ObjectiveText[i];
                    goal.kind = 'U';
                }
                goal.bosses = onlyBosses(found, goal.count);
                goal.maps = std::move(found.maps);
                step.goals.push_back(std::move(goal));
            }
            for (uint8 i = 0; i < QUEST_ITEM_OBJECTIVES_COUNT; ++i)
            {
                uint32 item = q->RequiredItemId[i];
                ItemTemplate const* proto = item ? sObjectMgr->GetItemTemplate(item) : nullptr;
                if (!proto)
                    continue;
                if (auto itr = itemStarter.find(questId); item == q->GetSrcItemId() || (itr != itemStarter.end() && itr->second == item))
                    continue; // handed out with the quest, or what starts it
                if ((proto->Class == ITEM_CLASS_WEAPON || proto->Class == ITEM_CLASS_ARMOR) && sData.rewarded.count(item))
                    step.upgrades = item;
                gear = gear || proto->Class == ITEM_CLASS_WEAPON || proto->Class == ITEM_CLASS_ARMOR;
                if (!firstItem)
                    firstItem = item;
                Goal goal;
                goal.kind = 'I';
                goal.mark = QUEST_OBJECTIVES_COUNT + i;
                goal.entry = item;
                goal.count = std::max<uint32>(q->RequiredItemCount[i], 1);
                goal.name = proto->Name1;
                goal.questItem = proto->Class == ITEM_CLASS_QUEST || proto->Bonding == BIND_QUEST_ITEM;
                Found found;
                findItem(findItem, found, item, 0);
                goal.bosses = onlyBosses(found, goal.count);
                goal.source = onlySource(found);
                // A heroic version is named after the normal one: "Shattered Hand Executioner (1)".
                if (std::size_t n = goal.source.size(); n > 4 && goal.source[n - 1] == ')' && goal.source[n - 3] == '('
                    && goal.source[n - 4] == ' ' && std::isdigit(static_cast<unsigned char>(goal.source[n - 2])))
                    goal.source.resize(n - 4);
                if (goal.source == goal.name)
                    goal.source.clear();
                goal.maps = std::move(found.maps);
                step.goals.push_back(std::move(goal));
            }
            if (step.goals.empty())
            {
                auto trigger = triggerMaps.find(questId);
                if (trigger != triggerMaps.end() || q->HasSpecialFlag(QUEST_SPECIAL_FLAGS_EXPLORATION_OR_EVENT))
                {
                    Goal goal;
                    if (trigger != triggerMaps.end())
                        goal.maps = trigger->second;
                    step.goals.push_back(std::move(goal));
                }
            }

            for (GoalOverride const& o : GOALS)
                if (o.quest == questId)
                    for (Goal& goal : step.goals)
                        if (goal.entry == o.entry)
                        {
                            Index::Place place;
                            goal.maps = { o.map };
                            goal.questItem = true;
                            if (o.source)
                                goal.source = o.source;
                            if (!o.creature)
                                continue;
                            if (Index::FindBossOf(o.creature, place))
                            {
                                goal.bosses.emplace_back(place.instance, place.boss);
                                goal.allBosses = true;
                            }
                            else if (CreatureTemplate const* t = sObjectMgr->GetCreatureTemplate(o.creature))
                                goal.source = t->Name;
                        }

            if (auto itr = itemStarter.find(questId); itr != itemStarter.end())
            {
                Found found;
                findItem(findItem, found, itr->second, 0);
                step.startBosses = onlyBosses(found, 1);
                if (step.startBosses.empty() && !found.bosses.empty())
                    step.startBosses.assign(found.bosses.begin(), found.bosses.end());
                step.startOthers = std::move(found.others);
                // Only something summoned has it: wherever the quest starts.
                if (found.bosses.empty() && step.startOthers.empty() && found.unplaced.size() == 1)
                    step.startSummoned = *found.unplaced.begin();
                step.itemStart = std::move(found.maps);
                step.startsFromItem = true;
                step.startItem = itr->second;
            }

            // Trade-ins: things handed over for gear or reputation, over and over or once.
            bool pays = q->GetRewItemsCount() || q->GetRewChoiceItemsCount();
            bool regular = q->IsDaily() || q->IsWeekly();
            if (!regular && !creatures)
            {
                ItemTemplate const* first = firstItem ? sObjectMgr->GetItemTemplate(firstItem) : nullptr;
                if (firstItem)
                    step.trade = q->IsRepeatable() || gear || (pays && q->GetRequiredMinRepFaction())
                        || (pays && q->GetRequiredClasses() && first && first->Quality >= ITEM_QUALITY_RARE);
                else if (step.goals.empty())
                    step.trade = pays && q->GetRequiredMinRepFaction();
            }

            if (std::find(std::begin(NOT_TRADES), std::end(NOT_TRADES), questId) != std::end(NOT_TRADES))
                step.trade = false;
            if (!step.trade)
                step.upgrades = 0;

            // The quests it follows.
            auto follows = [&](uint32 before)
            {
                std::vector<uint32>& next = sData.next[before];
                if (before != questId && std::find(next.begin(), next.end(), questId) == next.end())
                    next.push_back(questId);
            };
            for (uint32 before : q->prevChainQuests)
                follows(before);
            for (int32 before : q->prevQuests)
                if (before > 0)
                    follows(uint32(before));
        }

        // Who starts and takes each, also when nothing spawns them; and whether they're only there,
        // or only give it, for a world event.
        std::unordered_set<uint32> anytime; // quests someone starts whatever the date
        auto starters = [&](char kind, auto const& givers, auto const& spawns, char const* eventTable)
        {
            std::unordered_map<uint32, uint32> eventOfSpawn;
            if (QueryResult result = WorldDatabase.Query("SELECT CAST(guid AS UNSIGNED), CAST(eventEntry AS SIGNED) FROM {} WHERE eventEntry > 0", eventTable))
                do
                {
                    Field* f = result->Fetch();
                    eventOfSpawn[uint32(f[0].Get<uint64>())] = uint32(f[1].Get<int64>());
                } while (result->NextRow());
            std::unordered_map<uint32, std::set<uint32>> eventsOf; // giver -> its spawns' events
            std::unordered_set<uint32> always;                     // givers with a spawn outside events
            for (auto const& [spawnId, data] : spawns)
                if (auto itr = eventOfSpawn.find(uint32(spawnId)); itr != eventOfSpawn.end())
                    eventsOf[data.id].insert(itr->second);
                else
                    always.insert(data.id);
            std::map<std::pair<uint32, uint32>, uint32> onlyThen; // (giver, quest) -> the event it's given in
            for (Quests::EventGiver const& g : Quests::EventGivers(kind))
                onlyThen[{ g.entry, g.quest }] = g.event;
            for (auto const& [entry, questId] : givers)
            {
                Step& step = sData.steps[questId];
                step.startKind = kind;
                step.startEntry = entry;
                auto itr = eventsOf.find(entry);
                if (auto then = onlyThen.find({ entry, questId }); then != onlyThen.end())
                    step.events.insert(then->second);
                else if (itr != eventsOf.end() && !always.count(entry))
                    step.events.insert(itr->second.begin(), itr->second.end());
                else
                    anytime.insert(questId);
            }
        };
        starters('C', Quests::CreatureGivers(), sObjectMgr->GetAllCreatureData(), "game_event_creature");
        starters('G', Quests::ObjectGivers(), sObjectMgr->GetAllGOData(), "game_event_gameobject");
        for (auto const& [questId, item] : itemStarter)
            anytime.insert(questId);
        for (uint32 questId : anytime)
            sData.steps[questId].events.clear();
        for (auto const& [creature, questId] : *sObjectMgr->GetCreatureQuestInvolvedRelationMap())
        {
            sData.steps[questId].endKind = 'C';
            sData.steps[questId].endEntry = creature;
        }
        for (auto const& [object, questId] : *sObjectMgr->GetGOQuestInvolvedRelationMap())
        {
            sData.steps[questId].endKind = 'G';
            sData.steps[questId].endEntry = object;
        }

        auto contact = [](uint32 questId, std::unordered_map<uint32, std::unordered_set<uint32>> const& maps, uint32 entry)
        {
            if (auto itr = maps.find(entry); itr != maps.end())
                sData.steps[questId].contacts.emplace_back(itr->second.begin(), itr->second.end());
        };
        for (auto const& [creature, questId] : Quests::CreatureGivers())
            contact(questId, creatureMaps, Index::BaseCreature(creature));
        for (auto const& [creature, questId] : *sObjectMgr->GetCreatureQuestInvolvedRelationMap())
            contact(questId, creatureMaps, Index::BaseCreature(creature));
        for (auto const& [object, questId] : Quests::ObjectGivers())
            contact(questId, objectMaps, object);
        for (auto const& [object, questId] : *sObjectMgr->GetGOQuestInvolvedRelationMap())
            contact(questId, objectMaps, object);

        // The order they're offered in, whatever the container's.
        for (auto& [questId, next] : sData.next)
            std::sort(next.begin(), next.end());

        LOG_INFO("server.loading", ">> mod-forever-journal: where {} quests are done, in {} ms",
            sData.steps.size(), GetMSTimeDiffToNow(start));
    }

    uint32 BetterMap(Quest const* q, uint32 map)
    {
        uint32 questId = q->GetQuestId();
        if (Override const* o = OverrideOf(questId); o && o->map)
            return o->map;
        Step const& step = StepOf(questId);
        std::set<uint32> places;
        for (Goal const& goal : step.goals)
        {
            if (goal.maps.empty() || goal.maps.count(map))
                return map;
            if (goal.maps.size() == 1)
                if (MapEntry const* entry = sMapStore.LookupEntry(*goal.maps.begin()); entry && entry->IsDungeon())
                    places.insert(entry->MapID);
        }
        if (step.goals.empty() && step.itemStart.size() == 1 && !step.itemStart.count(map))
            if (MapEntry const* entry = sMapStore.LookupEntry(*step.itemStart.begin()); entry && entry->IsDungeon())
                places.insert(entry->MapID);
        if (places.size() != 1)
            return map;

        // Someone inside gives or takes it: it stays.
        if (step.itemStart.count(map) || std::any_of(step.contacts.begin(), step.contacts.end(),
            [map](std::set<uint32> const& maps) { return maps.count(map) != 0; }))
            return map;
        return *places.begin();
    }

    std::map<uint32, uint32> SentTo(uint32 questId, uint32 listed)
    {
        std::map<uint32, uint32> out;
        if (Override const* o = OverrideOf(questId); o && o->hide)
            return out;
        Step const& step = StepOf(questId);
        for (Also const& a : ALSO)
            if (a.quest == questId)
                out.emplace(a.map, a.instance);
        // Trade-ins stay with the instance they're listed under, and so does a scroll won at the
        // Darkmoon Faire that sends you to a chest.
        if (step.trade || questId == 7938 || questId == 7944)
            return out;
        // What's in one instance, then what's in either of two, unless one of those is on the way.
        for (std::size_t size : { std::size_t(1), std::size_t(2) })
            for (Goal const& goal : step.goals)
                if (goal.maps.size() == size && (goal.kind != 'I' || goal.questItem) && OnlyInstances(goal.maps)
                    && std::none_of(goal.maps.begin(), goal.maps.end(), [&](uint32 map) { return out.count(map) || map == listed; }))
                    for (uint32 map : goal.maps)
                        out.emplace(map, 0);
        if (OnlyInstances(step.itemStart))
            for (uint32 map : step.itemStart)
                out.emplace(map, 0);
        for (std::set<uint32> const& maps : step.contacts)
            if (maps.size() == 1 && OnlyInstances(maps))
                out.emplace(*maps.begin(), 0);
        for (Goal const& goal : step.goals)
            for (auto const& [instance, boss] : goal.bosses)
                for (auto& [map, hint] : out)
                    if (!hint && goal.maps.count(map))
                        hint = instance;
        return out;
    }

    void HandleSteps(Player* player, std::string const& req, std::vector<std::string_view> const& args)
    {
        Shown shown;
        uint32 instance = 0;
        if (!FindShown(player, req, args, shown, instance))
            return;

        std::unordered_set<uint32> own(shown.quests.begin(), shown.quests.end());
        std::unordered_set<uint32> entry(shown.entry.begin(), shown.entry.end());
        std::unordered_map<uint32, uint32> nextInLine;
        for (std::vector<uint32> const& line : shown.lines)
            for (std::size_t i = 0; i + 1 < line.size(); ++i)
                nextInLine.emplace(line[i], line[i + 1]);

        std::vector<std::string> rows;
        for (uint32 questId : shown.all)
        {
            Quest const* q = sObjectMgr->GetQuestTemplate(questId);
            Step const& step = StepOf(questId);
            Quests::Contact const giver = ContactFor(player, questId, false);
            Quests::Contact const ender = ContactFor(player, questId, true);
            bool startsInside = ContactInside(q, step, giver, shown.map, false);

            // What it leads to: along its line, else the one offered next, else one of the
            // instance's that waits for it.
            uint32 next = 0;
            if (auto itr = nextInLine.find(questId); itr != nextInLine.end())
                next = itr->second;
            else if (auto follow = sData.next.find(questId); follow != sData.next.end())
                for (uint32 id : follow->second)
                    if (own.count(id))
                    {
                        next = id;
                        break;
                    }

            std::string skill = "-";
            if (q->GetRequiredSkill())
                if (SkillLineEntry const* line = sSkillLineStore.LookupEntry(q->GetRequiredSkill()))
                    skill = Escape(std::string(DbcString(line->name)) + " " + std::to_string(q->GetRequiredSkillValue()), 40);
            rows.push_back(Acore::StringFormat("N,{},{},{},{},{},{},{},{},{},{},{}", questId, own.count(questId) ? 1 : entry.count(questId) ? 2 : 0,
                q->GetQuestLevel() > 0 ? q->GetQuestLevel() : 0, q->GetMinLevel(), FlagsOf(q) | (step.trade ? FLAG_TRADE : 0),
                startsInside ? 'i' : 'o', ContactInside(q, step, ender, shown.map, true) ? 'i' : 'o',
                Quests::PreviousFor(player, q), next, skill, Escape(q->GetTitle(), 60)));
            rows.push_back(Acore::StringFormat("G,{},{},{},{},{}", questId, giver.kind, giver.entry, Escape(giver.name, 40), Escape(giver.where, 40)));
            if (ender.kind != giver.kind || ender.entry != giver.entry)
                rows.push_back(Acore::StringFormat("E,{},{},{},{},{}", questId, ender.kind, ender.entry, Escape(ender.name, 40), Escape(ender.where, 40)));

            if (startsInside && giver.kind == 'I')
                AppendDrops(questId, step, shown.map, rows);

            for (Goal const& goal : step.goals)
            {
                // The boss in this instance, else the only one there is.
                std::pair<uint32, int32> boss{ 0, -1 };
                for (auto const& [inst, key] : goal.bosses)
                    if (inst == instance || goal.bosses.size() == 1)
                        boss = { inst, int32(key) };
                bool inside = GoalInside(q, goal, shown.map, startsInside);
                rows.push_back(Acore::StringFormat("O,{},{},{},{},{},{},{},{},{},{}", questId, goal.kind, goal.entry, goal.count,
                    inside ? 'i' : 'o', boss.first, boss.second, Escape(goal.name, 60),
                    Escape(goal.source, 60), inside ? 0 : GoalElsewhere(questId, goal, shown.map)));
                if (goal.allBosses)
                    for (auto const& [inst, key] : goal.bosses)
                        if (inst != boss.first || int32(key) != boss.second)
                            rows.push_back(Acore::StringFormat("B,{},{},{}", questId, inst, key));
            }
            if (step.trade)
            {
                uint32 reward = 0;
                uint32 rewards = 0;
                for (uint32 item : q->RewardItemId)
                    if (item)
                    {
                        reward = item;
                        ++rewards;
                    }
                for (uint32 item : q->RewardChoiceItemId)
                    if (item)
                    {
                        reward = item;
                        ++rewards;
                    }
                if (rewards == 1)
                    if (ItemTemplate const* proto = sObjectMgr->GetItemTemplate(reward))
                        rows.push_back(Acore::StringFormat("W,{},{},{}", questId, reward, Escape(proto->Name1, 60)));
            }
            for (Note const& note : NOTES)
                if (note.quest == questId)
                    rows.push_back(Acore::StringFormat("T,{},{}", questId, Escape(note.text, 120)));
        }
        for (std::vector<uint32> const& line : shown.lines)
        {
            std::string text = "V,";
            for (uint32 questId : line)
                text += (text.size() > 2 ? "/" : "") + std::to_string(questId);
            rows.push_back(text);
        }

        Send(player, Acore::StringFormat("QR:{}:{}:{}", req, instance, shown.stamp));
        SendRows(player, "QD:" + req, rows);
        Send(player, "QE:" + req);
    }

    void HandleProgress(Player* player, std::string const& req, std::vector<std::string_view> const& args)
    {
        Shown shown;
        uint32 instance = 0;
        if (!FindShown(player, req, args, shown, instance))
            return;

        std::unordered_set<uint32> known(shown.all.begin(), shown.all.end());
        std::vector<std::string> rows, leads;
        for (uint32 questId : shown.all)
        {
            Quest const* q = sObjectMgr->GetQuestTemplate(questId);
            QuestState state = StateFor(player, q);
            rows.push_back(std::to_string(questId) + "," + std::to_string(uint32(state)));
            if (state != QSTATE_PREREQ)
                continue;

            // Back to the quest that can be done now.
            Quest const* lead = q;
            QuestState leadState = state;
            uint32 steps = 0;
            bool visit = false;
            std::vector<uint32> through; // the other instances on the way, the last one first
            std::unordered_set<uint32> seen{ questId };
            while (leadState == QSTATE_PREREQ && steps < MAX_LINE)
            {
                uint32 before = Quests::PreviousFor(player, lead);
                if (!before || !seen.insert(before).second)
                    break;
                QuestState beforeState = Quests::StateFor(player, sObjectMgr->GetQuestTemplate(before));
                if (beforeState == QSTATE_DONE)
                    break; // it waits for something else
                lead = sObjectMgr->GetQuestTemplate(before);
                leadState = beforeState;
                ++steps;
                visit = visit || PartsOf(player, lead, shown.map).Any();
                for (auto const& [map, other] : Index::InstancesOf(before))
                    if (map != shown.map && std::find(through.begin(), through.end(), other) == through.end()
                        && PartsOf(player, lead, map).Any())
                        through.push_back(other);
            }
            std::string way;
            for (auto itr = through.rbegin(); itr != through.rend(); ++itr)
                way += (way.empty() ? "" : "/") + std::to_string(*itr);
            if (way.empty())
                way = "-";
            uint32 leadId = lead->GetQuestId();
            if (known.count(leadId))
                leads.push_back(Acore::StringFormat("L,{},{},{},{},{},{}", questId, leadId, steps, visit ? 1 : 0, uint32(leadState), way));
            else
            {
                Quests::Contact const giver = ContactFor(player, leadId, false);
                leads.push_back(Acore::StringFormat("L,{},{},{},{},{},{},{},{},{},{}", questId, leadId, steps, visit ? 1 : 0, uint32(leadState), way,
                    Escape(lead->GetTitle(), 60), giver.kind, Escape(giver.name, 40), Escape(giver.where, 40)));
            }
        }
        rows.insert(rows.end(), leads.begin(), leads.end());

        Send(player, Acore::StringFormat("QR:{}:{}:{}", req, instance, shown.stamp));
        SendRows(player, "QD:" + req, rows);
        Send(player, "QE:" + req);
    }

    void HandleInfo(Player* player, std::string const& req, std::vector<std::string_view> const& args)
    {
        uint32 questId = 0;
        Quest const* q = args.size() > 2 && ParseUInt(args[2], questId) ? sObjectMgr->GetQuestTemplate(questId) : nullptr;
        if (!q || !Quests::Visible(player, q))
        {
            SendError(player, req, "bad");
            return;
        }
        Quests::Contact const giver = Quests::StarterFor(player, questId);
        std::vector<std::string> rows;
        Quests::AppendRows(player, q, giver.kind, giver.entry, giver.name, giver.where, rows);

        // The chain it's part of: what has to be done before it, itself, and what follows, up to
        // where that splits into several quests; ones that all have to be done are still one chain.
        std::vector<uint32> chain = Quests::ChainFor(player, q);
        std::set<std::string> split;
        auto listed = [&chain](uint32 id) { return std::find(chain.begin(), chain.end(), id) != chain.end(); };
        for (uint32 cur = questId; chain.size() < 40;)
        {
            std::vector<uint32> way, all;
            int32 group = 0;
            split.clear();
            if (auto next = sData.next.find(cur); next != sData.next.end())
                for (uint32 id : next->second)
                {
                    Quest const* n = sObjectMgr->GetQuestTemplate(id);
                    if (!n || n->IsRepeatable() || StepOf(id).trade || listed(id) || !Quests::Visible(player, n) || !Relevant(player, n))
                        continue;
                    std::vector<uint32> to = Quests::ChainFor(player, n);
                    if (std::find(to.begin(), to.end(), cur) == to.end())
                        continue;
                    split.insert(n->GetTitle());
                    if (all.empty())
                        group = n->GetExclusiveGroup();
                    else if (group != n->GetExclusiveGroup())
                        group = 0;
                    all.push_back(id);
                    if (way.empty())
                        way = std::move(to);
                }
            if (group < 0 && split.size() > 1)
            {
                split.clear();
                way = std::move(all);
            }
            else if (split.size() != 1)
                break;
            for (uint32 id : way)
                if (!listed(id))
                    chain.push_back(id);
            cur = way.back();
        }
        if (chain.size() > 1)
            for (uint32 id : chain)
            {
                Quest const* part = sObjectMgr->GetQuestTemplate(id);
                Quests::Contact const from = ContactFor(player, id, false);
                rows.push_back(Acore::StringFormat("H,{},{},{},{},{},{},{}", questId, id, uint32(StateFor(player, part)),
                    Escape(part->GetTitle(), 60), from.kind, Escape(from.name, 40), Escape(from.where, 40)));
            }
        if (split.size() > 1 && chain.size() > 1)
            rows.push_back(Acore::StringFormat("H,{},0,{}", questId, split.size()));
        Send(player, "QR:" + req + ":" + std::to_string(questId));
        SendRows(player, "QD:" + req, rows);
        Send(player, "QE:" + req);
    }

    void HandleMapPin(Player* player, std::string const& req, uint32 questId)
    {
        Quests::Contact const ender = Quests::EnderFor(player, questId);
        if (!ender.placed)
        {
            SendError(player, req, "none");
            return;
        }
        Index::SendPin(player, req, ender.map, ender.x, ender.y, ender.zone, ender.name);
    }
}
