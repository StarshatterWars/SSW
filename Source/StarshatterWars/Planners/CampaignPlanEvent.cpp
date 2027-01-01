/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright 2025-2026. All Rights Reserved.

    SUBSYSTEM:    Stars.exe
    FILE:         CampaignPlanEvent.cpp
    AUTHOR:       Carlos Bott

    ORIGINAL AUTHOR AND STUDIO
    =========================
    John DiCamillo / Destroyer Studios LLC

    OVERVIEW
    ========
    CampaignPlanEvent generates simulated combat
    events based on a statistical analysis of the
    combatants within the context of a dynamic
    campaign.
*/

#include "CampaignPlanEvent.h"

#include "GameStructs.h"

#include "Campaign.h"
#include "Combatant.h"
#include "CombatAction.h"
#include "HighlandBlockade.h"
#include "CombatAssignment.h"
#include "CombatEvent.h"
#include "CombatGroup.h"
#include "CombatUnit.h"
#include "CombatZone.h"
#include "Mission.h"
#include "Sim.h"
#include "Random.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "FormatUtil.h"

#include "Misc/CString.h"
#include "StarshatterWarsLog.h"

// +--------------------------------------------------------------------+

CampaignPlanEvent::CampaignPlanEvent(Campaign* c)
    : CampaignPlan(c), event_time(0)
{
    if (campaign) {
        event_time = (int)campaign->GetTime();
    }
}

CampaignPlanEvent::~CampaignPlanEvent()
{
}

// +--------------------------------------------------------------------+

void
CampaignPlanEvent::ExecFrame()
{
    if (campaign && campaign->IsActive()) {
        if (!campaign->GetPlayerGroup())
            return;

        // once every twenty minutes is plenty:
        if (Campaign::GetStardate() - exec_time < 1200)
            return;

        if (!ExecScriptedEvents())
            ExecStatisticalEvents();

        exec_time = Campaign::GetStardate();
        event_time = (int)campaign->GetTime();
    }
}

void
CampaignPlanEvent::SetLockout(int seconds)
{
    exec_time = Campaign::GetStardate() + seconds;
}

// +--------------------------------------------------------------------+

bool
CampaignPlanEvent::ExecScriptedEvents()
{
    bool scripted_event = false;

    if (campaign) {
        ListIter<CombatAction> iter = campaign->GetActions();
        while (++iter) {
            CombatAction* action = iter.value();

            if (action->IsAvailable()) {
                if (campaign->GetCampaignId()==2 && action->Identity()==200 &&
                    !HighlandBlockade::Read(*campaign).Complete())
                    continue;

                auto& Fleet=campaign->GetPersistentFleet();
                const bool bBorova=campaign->GetCampaignId()==3 && action->Identity()==250;
                if(bBorova)
                {
                    if(auto* WorldSim=Sim::GetSim())
                        if(auto* Flight=WorldSim->GetMission(); Flight && !Flight->IsComplete())
                        {
                            const FString File=FPaths::GetBaseFilename(UTF8_TO_TCHAR(Flight->FileName()));
                            if(File==TEXT("IS_Defend_Titan") || File==TEXT("FS_Defend_Titan"))continue;
                        }
                }
                switch (action->Type()) {
                case ECombatActionType::COMBAT_EVENT:
                {
                    CombatEvent* event = new CombatEvent(
                        campaign,
                        static_cast<ECombatEventType>(action->Subtype()),
                        (int)campaign->GetTime(),
                        action->GetIFF(),
                        action->GetSource(),
                        action->Region());

                    if (!event)
                        return false;

                    if(bBorova && Fleet.OperationResults.Contains(TEXT("BorovaFlown")))
                    {
                        auto* Group=campaign->FindGroup(action->GetIFF(),action->AssetType(),action->AssetId());
                        auto* Titan=Group ? Group->FindUnit("Titan") : nullptr;
                        bool bAlive=Titan && Titan->GetCount()>Titan->DeadCount();
                        for(const auto& Pair:Fleet.Hulls)
                            if(Pair.Value.Name==TEXT("Titan") && Pair.Value.bDestroyed)bAlive=false;
                        if(bAlive)
                        {
                            const bool bSaved=Fleet.OperationResults.Contains(TEXT("TitanDefended"));
                            Fleet.OperationResults.Add(TEXT("TitanSurvived"));
                            Fleet.bDirty=true;
                            event->SetTitle(bSaved ? "Titan defended at Borova" : "Titan withdraws from Borova");
                            event->SetInformation(bSaved ?
                                "BOROVA - The defence flight broke up the attack on Titan. The carrier remains in service. Cover the withdrawal of her escorts." :
                                "BOROVA - Titan withdrew under fire. Escort the remaining ships out of Borova orbit.");
                            campaign->GetEvents().append(event);
                            action->FireAction();
                            scripted_event=true;
                            break;
                        }
                    }
                    event->SetTitle(action->GetTitle());
                    event->SetInformation(action->GetText());
                    if (const char* Cue = action->GetSoundFile(); Cue && *Cue)
                        event->SetAudioFile(Cue);

                    if (*action->Filename() != 0)
                        event->SetFilename(action->Filename());

                    if (*action->ImageFile() != 0)
                        event->SetImageFile(action->ImageFile());

                    if (*action->SceneFile() != 0)
                        event->SetSceneFile(action->SceneFile());

                    event->Load();

                    // A played defence already accounted for all casualties.
                    if(!bBorova || !Fleet.OperationResults.Contains(TEXT("BorovaFlown")))
                        ProsecuteKills(action);
                    campaign->GetEvents().append(event);

                    action->FireAction();
                    scripted_event = true;

                    if (action->Subtype() == (int) ECombatEventType::CAMPAIGN_END) {
                        UE_LOG(LogTemp, Log,
                            TEXT(">>>>> CAMPAIGN %d END  (Action %03d) <<<<<"),
                            campaign->GetCampaignId(), action->Identity());
                        campaign->SetCampaignStatus(ECampaignStatus::SUCCESS);
                    }

                    else if (action->Subtype() == (int) ECombatEventType::CAMPAIGN_FAIL) {
                        UE_LOG(LogTemp, Log,
                            TEXT(">>>>> CAMPAIGN %d FAIL (Action %03d) <<<<<"),
                            campaign->GetCampaignId(), action->Identity());
                        campaign->SetCampaignStatus(ECampaignStatus::FAILED);
                    }
                }
                break;

                case ECombatActionType::STRATEGIC_DIRECTIVE:
                {
                    CombatGroup* g = campaign->FindGroup(action->GetIFF(),
                        action->AssetType(),
                        action->AssetId());

                    if (g) {
                        g->SetStrategicDirection(action->GetText());
                        action->FireAction();
                    }
                    else {
                        action->FailAction();
                    }

                    scripted_event = true;
                }
                break;

                case ECombatActionType::CAMPAIGN_SITUATION:
                {
                    if(campaign->GetCampaignId()==3 && action->Identity()==310 && Fleet.OperationResults.Contains(TEXT("TitanSurvived")))
                        campaign->SetSituation("Titan survived the Borova attack. Cover the withdrawing escorts.");
                    else campaign->SetSituation(action->GetText());
                    action->FireAction();
                    scripted_event = true;
                }
                break;

                case ECombatActionType::CAMPAIGN_ORDERS:
                {
                    campaign->SetOrders(action->GetText());
                    action->FireAction();
                    scripted_event = true;
                }
                break;

                case ECombatActionType::INTEL_EVENT:
                {
                    CombatGroup* g = campaign->FindGroup(action->GetIFF(),
                        action->AssetType(),
                        action->AssetId());

                    if (g)
                    {
                        g->SetIntelLevel(
                            static_cast<EIntel>(
                                action->Subtype()));

                        action->FireAction();
                    }
                    else {
                        UE_LOG(LogTemp, Warning,
                            TEXT("WARNING: Action %d (intel level) Could not find group (IFF:%d, type:%d, id:%d)"),
                            action->Identity(),
                            action->GetIFF(),
                            action->AssetType(),
                            action->AssetId());

                        action->FailAction();
                    }

                    scripted_event = true;
                }
                break;

                case ECombatActionType::ZONE_ASSIGNMENT:
                {
                    CombatGroup* g = campaign->FindGroup(action->GetIFF(),
                        action->AssetType(),
                        action->AssetId());

                    if (g) {
                        bool found = false;

                        if (*action->Region()) {
                            CombatZone* zone = campaign->GetZone(action->Region());

                            if (zone) {
                                g->SetAssignedZone(zone);
                                g->SetZoneLock(true);
                                found = true;

                                // don't announce the move unless it's for the player's team:
                                if (action->GetIFF() == campaign->GetPlayerIFF() &&
                                    FCStringAnsi::Stricmp(action->GetText(), "do-not-display") != 0) {

                                    CombatEvent* event = new CombatEvent(
                                        campaign,
                                        ECombatEventType::MOVE_TO,
                                        (int)campaign->GetTime(),
                                        action->GetIFF(),
                                        ECombatEventSource::FORCOM,
                                        action->Region());

                                    if (!event)
                                        return false;

                                    Text title = Text(g->GetName()) + " Orders: Proceed to " + action->Region() + " Sector";
                                    event->SetTitle(title);

                                    double eta = campaign->GetTime() + 3600;
                                    eta -= fmod(eta, 1800);

                                    char text[64];
                                    FormatDayTime(text, eta);

                                    Text info = "ORDERS:\n\nEffective immediately, ";
                                    info += g->GetDescription();
                                    info += " and all associated units shall proceed to ";
                                    info += action->Region();
                                    info += " sector and commence spaceborne operations in that area.  ETA rendevous point ";
                                    info += text;
                                    info += ".\n\nFleet Admiral A. Evars FORCOM\nCommanding";

                                    event->SetInformation(info);

                                    if (*action->ImageFile() != 0)
                                        event->SetImageFile(action->ImageFile());

                                    if (*action->SceneFile() != 0)
                                        event->SetSceneFile(action->SceneFile());

                                    event->Load();
                                    campaign->GetEvents().append(event);
                                }
                            }
                        }

                        if (!found) {
                            UE_LOG(LogTemp, Warning,
                                TEXT("WARNING: Action %d Could not find assigned zone '%s' for '%s'"),
                                action->Identity(),
                                ANSI_TO_TCHAR(action->Region() ? action->Region() : "NULL"),
                                ANSI_TO_TCHAR(g->GetName().data()));

                            g->SetAssignedZone(0);
                        }

                        action->FireAction();
                    }
                    else {
                        UE_LOG(LogTemp, Warning,
                            TEXT("WARNING: Action %d (zone assignment) Could not find group (IFF:%d, type:%d, id:%d)"),
                            action->Identity(),
                            action->GetIFF(),
                            action->AssetType(),
                            action->AssetId());

                        action->FailAction();
                    }

                    scripted_event = true;
                }
                break;

                case ECombatActionType::SYSTEM_ASSIGNMENT:
                {
                    CombatGroup* g = campaign->FindGroup(action->GetIFF(),
                        action->AssetType(),
                        action->AssetId());

                    if (g) {
                        bool found = false;

                        if (*action->System()) {
                            Text system = action->System();

                            if (campaign->GetSystem(system)) {
                                g->SetAssignedSystem(system);
                                found = true;

                                // don't announce the move unless it's for the player's team:
                                if (action->GetIFF() == campaign->GetPlayerIFF() &&
                                    FCStringAnsi::Stricmp(action->GetText(), "do-not-display") != 0) {

                                    CombatEvent* event = new CombatEvent(
                                        campaign,
                                        ECombatEventType::MOVE_TO,
                                        (int)campaign->GetTime(),
                                        action->GetIFF(),
                                        ECombatEventSource::FORCOM,
                                        action->Region());

                                    if (!event)
                                        return false;

                                    Text title = Text(g->GetName()) + " Orders: Proceed to " + action->System() + " System";
                                    event->SetTitle(title);

                                    double eta = campaign->GetTime() + 3600;
                                    eta -= fmod(eta, 1800);

                                    char text[64];
                                    FormatDayTime(text, eta);

                                    Text info = "ORDERS:\n\nEffective immediately, ";
                                    info += g->GetDescription();
                                    info += " and all associated units shall proceed to the ";
                                    info += action->System();
                                    info += " star system and commence spaceborne operations in that area.  ETA rendevous point ";
                                    info += text;
                                    info += ".\n\nFleet Admiral A. Evars FORCOM\nCommanding";

                                    event->SetInformation(info);

                                    if (*action->ImageFile() != 0)
                                        event->SetImageFile(action->ImageFile());

                                    if (*action->SceneFile() != 0)
                                        event->SetSceneFile(action->SceneFile());

                                    event->Load();
                                    campaign->GetEvents().append(event);
                                }
                            }
                        }

                        if (!found) {
                            UE_LOG(LogTemp, Warning,
                                TEXT("WARNING: Action %d Could not find assigned system '%s' for '%s'"),
                                action->Identity(),
                                ANSI_TO_TCHAR(action->System() ? action->System() : "NULL"),
                                ANSI_TO_TCHAR(g->GetName().data()));

                            g->SetAssignedSystem("");
                        }

                        action->FireAction();
                    }
                    else {
                        UE_LOG(LogTemp, Warning,
                            TEXT("WARNING: Action %d (system assignment) Could not find group (IFF:%d, type:%d, id:%d)"),
                            action->Identity(),
                            action->GetIFF(),
                            action->AssetType(),
                            action->AssetId());

                        action->FailAction();
                    }

                    scripted_event = true;
                }
                break;

                case ECombatActionType::NO_ACTION:
                    action->FireAction();
                    scripted_event = true;
                    break;

                default:
                    break;
                }
            }
        }
    }

    return scripted_event;
}

// +--------------------------------------------------------------------+

void
CampaignPlanEvent::ProsecuteKills(CombatAction* action)
{
    if (action->AssetKills().size() > 0) {
        CombatGroup* g = campaign->FindGroup(action->GetIFF(),
            action->AssetType(),
            action->AssetId());

        if (g) {
            ListIter<Text> iter = action->AssetKills();
            while (++iter) {
                Text* name = iter.value();
                CombatUnit* asset = g->FindUnit(*name);

                if (asset) {
                    int value_killed = asset->GetKill(1);

                    ListIter<Combatant> iter2 = campaign->GetCombatants();
                    while (++iter2) {
                        Combatant* c = iter2.value();
                        if (c->GetIFF() > 0 && c->GetIFF() != asset->GetIFF()) {
                            // damage to neutral assets must be scored to bad guys:
                            if (asset->GetIFF() > 0 || c->GetIFF() > 1) {
                                c->AddScore(value_killed);
                                break;
                            }
                        }
                    }
                }
            }
        }
    }

    if (action->TargetKills().size() > 0) {
        CombatGroup* g = campaign->FindGroup(action->TargetIFF(),
            action->TargetType(),
            action->TargetId());

        if (g) {
            ListIter<Text> iter = action->TargetKills();
            while (++iter) {
                Text* name = iter.value();
                CombatUnit* target = g->FindUnit(*name);

                if (target) {
                    int value_killed = target->GetKill(1);

                    ListIter<Combatant> iter2 = campaign->GetCombatants();
                    while (++iter2) {
                        Combatant* c = iter2.value();
                        if (c->GetIFF() > 0 && c->GetIFF() != target->GetIFF()) {
                            // damage to neutral assets must be scored to bad guys:
                            if (target->GetIFF() > 0 || c->GetIFF() > 1) {
                                c->AddScore(value_killed);
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
}

// +--------------------------------------------------------------------+

bool
CampaignPlanEvent::ExecStatisticalEvents()
{
    bool result = false;

    if (campaign) {
        ListIter<Combatant> iter = campaign->GetCombatants();
        while (++iter && !result) {
            Combatant* c = iter.value();
            CombatAssignment* a = ChooseAssignment(c->GetForce());

            // prefer assignments not in player's zone:
            if (a) {
                CombatGroup* objective = a->GetObjective();
                CombatGroup* player = campaign->GetPlayerGroup();

                if (objective && player &&
                    objective->GetCurrentZone() == player->GetCurrentZone())
                    a = ChooseAssignment(c->GetForce());
            }

            if (a) {
                result = CreateEvent(a);
            }
        }
    }

    return result;
}

// +--------------------------------------------------------------------+

bool
CampaignPlanEvent::CreateEvent(CombatAssignment* a)
{
    CombatEvent* event = 0;

    if (campaign && a && a->GetResource() && RandomChance(1, 2)) {
        event_time = FMath::RandRange(event_time, (int)campaign->GetTime());

        CombatGroup* group = a->GetResource();

        if (group == campaign->GetPlayerGroup()) {

            if (group->GetType() == ECOMBATGROUP_TYPE::DESTROYER_SQUADRON ||
                group->GetType() == ECOMBATGROUP_TYPE::BATTLE_GROUP ||
                group->GetType() == ECOMBATGROUP_TYPE::CARRIER_GROUP) {

                return false;
            }
        }

        CombatGroup* target = a->GetObjective();

        if (target && target == campaign->GetPlayerGroup()) {

            if (target->GetType() == ECOMBATGROUP_TYPE::DESTROYER_SQUADRON ||
                target->GetType() == ECOMBATGROUP_TYPE::BATTLE_GROUP ||
                target->GetType() == ECOMBATGROUP_TYPE::CARRIER_GROUP) {

                return false;
            }
        }

        switch (a->Type()) {
        case (int)EMissionType::DEFEND:
            event = CreateEventDefend(a);
            break;

        case (int)EMissionType::ASSAULT:
            if (group->IsStarshipGroup())
                event = CreateEventStarship(a);
            else
                event = CreateEventFighterAssault(a);
            break;

        case (int)EMissionType::STRIKE:
            if (group->IsStarshipGroup())
                event = CreateEventStarship(a);
            else
                event = CreateEventFighterStrike(a);
            break;

        case (int)EMissionType::SWEEP:
            event = CreateEventFighterSweep(a);
            break;
        }

        if (event) {
            campaign->GetEvents().append(event);
            return true;
        }
    }

    return false;
}

// +--------------------------------------------------------------------+

static void FindAssignments(CombatGroup* g, List<CombatAssignment>& alist)
{
    if (!g) return;

    alist.append(g->GetAssignments());

    ListIter<CombatGroup> iter = g->GetComponents();
    while (++iter)
        FindAssignments(iter.value(), alist);
}

CombatAssignment*
CampaignPlanEvent::ChooseAssignment(CombatGroup* g)
{
    List<CombatAssignment> alist;
    FindAssignments(g, alist);

    int tries = 5;

    if (alist.size() > 0) {
        while (tries-- > 0) {
            
            if (alist.size() == 0)
                return nullptr;

            int index = FMath::RandRange(0, alist.size() - 1);

            if (index >= alist.size())
                index = 0;

            CombatAssignment* a = alist[index];

            if (!a) continue;

            CombatGroup* resource = a->GetResource();
            CombatGroup* objective = a->GetObjective();

            if (!resource || !objective)
                continue;

            if (resource->IsReserve() || objective->IsReserve())
                continue;

            if (resource->CalcValue() < 50 || objective->CalcValue() < 50)
                continue;

            if (resource == campaign->GetPlayerGroup() || objective == campaign->GetPlayerGroup())
                continue;

            return a;
        }
    }

    return 0;
}

// +--------------------------------------------------------------------+

CombatEvent*
CampaignPlanEvent::CreateEventDefend(CombatAssignment* a)
{
    bool friendly = IsFriendlyAssignment(a);

    if (!friendly)
        return 0;

    CombatEvent* event = 0;
    CombatGroup* group = a->GetResource();
    CombatGroup* obj = a->GetObjective();
    CombatUnit* unit = group->GetRandomUnit();
    CombatUnit* tgt = obj->GetRandomUnit();

    if (!unit || !tgt)
        return 0;

    bool success = Success(a);
    Text rgn = group->GetRegion();
    Text title = Text(group->GetName()) + " in Defensive Engagement";
    Text info;

    event = new CombatEvent(
        campaign,
        ECombatEventType::DEFEND,
        event_time,
        group->GetIFF(),
        ECombatEventSource::TACNET,
        rgn);

    if (!event)
        return 0;

    int tgt_count = 0;
    int unit_count = 0;

    if (!success) {
        if (tgt) {
            if (tgt->GetKill(1) > 0)
                tgt_count++;
            Combatant* c = group->GetCombatant();
            if (c)     c->AddScore(tgt->GetSingleValue());
        }

        if (unit && RandomChance(1, 5)) {
            if (unit->GetKill(1) > 0)
                unit_count++;
            Combatant* c = obj->GetCombatant();
            if (c)     c->AddScore(unit->GetSingleValue());
        }
    }

    if (obj->IsStrikeTarget()) {
        info = Text("EVENT:  ") + rgn + " Sector\n\n";
    }
    else {
        info = Text("MISSION:  Escort ") + obj->GetName() + ", " + rgn + " Sector\n\n";
    }

    info += GetTeamName(group);
    info += Text(" ") + group->GetDescription();

    if (success)
        info += " successfully defended ";
    else
        info += " was unable to defend ";

    info += GetTeamName(obj);
    info += Text(" ") + obj->GetDescription() + ".\n\n";

    event->SetTitle(title);
    event->SetInformation(info);
    return event;
}

// +--------------------------------------------------------------------+

CombatEvent*
CampaignPlanEvent::CreateEventFighterAssault(CombatAssignment* a)
{
    CombatEvent* event = 0;
    CombatGroup* group = a->GetResource();
    CombatGroup* obj = a->GetObjective();
    CombatUnit* unit = group->GetRandomUnit();
    CombatUnit* tgt = obj->GetRandomUnit();

    if (!unit || !tgt)
        return 0;

    bool success = Success(a);
    Text rgn = group->GetRegion();
    Text title = Text(group->GetName());
    Text info;

    event = new CombatEvent(
        campaign,
        ECombatEventType::ATTACK,
        event_time,
        group->GetIFF(),
        ECombatEventSource::TACNET,
        rgn);

    if (!event)
        return 0;

    title += Text(" Assault ") + obj->GetName();

    int tgt_count = 0;
    int unit_count = 0;

    if (success) {
        if (tgt) {
            int killed = tgt->GetKill(1 + tgt->GetCount() / 2);
            if (killed > 0)
                tgt_count += killed / tgt->GetSingleValue();
            Combatant* c = group->GetCombatant();
            if (c)     c->AddScore(tgt->GetSingleValue());
        }

        if (unit && RandomChance(1, 5)) {
            if (unit->GetKill(1) > 0)
                unit_count++;
            Combatant* c = obj->GetCombatant();
            if (c)     c->AddScore(unit->GetSingleValue());
        }
    }
    else {
        for (int i = 0; i < 2; i++) {
            if (unit && RandomChance(1, 4)) {
                if (unit->GetKill(1) > 0)
                    unit_count++;
                Combatant* c = obj->GetCombatant();
                if (c)     c->AddScore(unit->GetSingleValue());
            }
        }
    }

    CombatGroup* us = group;
    CombatGroup* them = obj;
    int us_count = unit_count;
    int them_count = tgt_count;

    bool friendly = IsFriendlyAssignment(a);

    if (friendly) {
        info = Text("MISSION:  Strike, ") + rgn + " Sector\n\n";
    }
    else {
        info = Text("EVENT:  ") + rgn + " Sector\n\n";
        us = obj;
        them = group;
        us_count = tgt_count;
        them_count = unit_count;
    }

    info += GetTeamName(group);
    info += Text(" ") + group->GetDescription();

    if (success)
        info += " successfully assault ";
    else if (!friendly)
        info += " assault averted against ";
    else
        info += " attempted assault on ";

    info += GetTeamName(obj);
    info += Text(" ") + obj->GetDescription() + ".\n\n";

    char text[256];

    if (them_count) {
        if (friendly) {
            if (them_count > 1)
                sprintf_s(text, "ENEMY KILLED:\t %d %s destroyed\n", them_count, tgt->GetName().data());
            else
                sprintf_s(text, "ENEMY KILLED:\t %s destroyed\n", tgt->GetName().data());
        }
        else {
            sprintf_s(text, "ENEMY KILLED:\t %d %s destroyed\n", them_count, them->GetName().data());
        }

        info += text;
    }
    else {
        info += "ENEMY KILLED:\t 0\n";
    }

    if (us_count) {
        if (!friendly)
            sprintf_s(text, "ALLIED LOSSES:\t %s destroyed\n", tgt->GetName().data());
        else
            sprintf_s(text, "ALLIED LOSSES:\t %d %s destroyed", us_count, us->GetName().data());

        info += text;
    }
    else {
        info += "ALLIED LOSSES:\t 0";
    }

    event->SetTitle(title);
    event->SetInformation(info);
    return event;
}

// +--------------------------------------------------------------------+

CombatEvent*
CampaignPlanEvent::CreateEventFighterStrike(CombatAssignment* a)
{
    CombatEvent* event = 0;
    CombatGroup* group = a->GetResource();
    CombatGroup* obj = a->GetObjective();
    CombatUnit* unit = group->GetRandomUnit();
    CombatUnit* tgt = obj->GetRandomUnit();

    if (!unit || !tgt)
        return 0;

    bool success = Success(a);
    Text rgn = group->GetRegion();
    Text title = Text(group->GetName());
    Text info;

    event = new CombatEvent(campaign,
        ECombatEventType::ATTACK,
        event_time,
        group->GetIFF(),
        ECombatEventSource::TACNET,
        rgn);

    if (!event)
        return 0;

    if (unit)
        title += Text(" ") + unit->GetDesign()->abrv + "s";

    if (success) {
        title += " Successfully Strike " + obj->GetName();
    }
    else {
        title += " Attempt Strike on " + obj->GetName();
    }

    int tgt_count = 0;
    int unit_count = 0;

    if (success) {
        if (tgt) {
            int killed = tgt->GetKill(1 + tgt->GetCount() / 2);
            if (killed > 0)
                tgt_count += killed / tgt->GetSingleValue();
            Combatant* c = group->GetCombatant();
            if (c)     c->AddScore(tgt->GetSingleValue());
        }

        if (unit && RandomChance(1, 5)) {
            if (unit->GetKill(1) > 0)
                unit_count++;
            Combatant* c = obj->GetCombatant();
            if (c)     c->AddScore(unit->GetSingleValue());
        }
    }
    else {
        for (int i = 0; i < 2; i++) {
            if (unit && RandomChance(1, 4)) {
                if (unit->GetKill(1) > 0)
                    unit_count++;
                Combatant* c = obj->GetCombatant();
                if (c)     c->AddScore(unit->GetSingleValue());
            }
        }
    }

    CombatGroup* us = group;
    CombatGroup* them = obj;
    int us_count = unit_count;
    int them_count = tgt_count;

    bool friendly = IsFriendlyAssignment(a);

    if (friendly) {
        info = Text("MISSION:  Strike, ") + rgn + " Sector\n\n";
    }
    else {
        info = Text("EVENT:  ") + rgn + " Sector\n\n";
        us = obj;
        them = group;
        us_count = tgt_count;
        them_count = unit_count;
    }

    info += GetTeamName(group);
    info += Text("/navy? ") + group->GetDescription();

    if (success)
        info += " successfully strike ";
    else if (!friendly)
        info += " strike against ";
    else
        info += " attempted strike on ";

    info += GetTeamName(obj);
    info += Text(" ") + obj->GetDescription();

    if (!success && !friendly)
        info += " averted.\n\n";
    else
        info += ".\n\n";

    char text[256];

    if (them_count) {
        if (friendly) {
            if (them_count > 1)
                sprintf_s(text, "ENEMY KILLED:\t %d %s destroyed\n", them_count, tgt->GetName().data());
            else
                sprintf_s(text, "ENEMY KILLED:\t %s destroyed\n", tgt->GetName().data());
        }
        else {
            sprintf_s(text, "ENEMY KILLED:\t %d %s destroyed\n", them_count, them->GetName().data());
        }

        info += text;
    }
    else {
        info += "ENEMY KILLED:\t 0\n";
    }

    if (us_count) {
        if (!friendly)
            sprintf_s(text, "ALLIED LOSSES:\t %s destroyed\n", tgt->GetName().data());
        else
            sprintf_s(text, "ALLIED LOSSES:\t %d %s destroyed", us_count, us->GetName().data());

        info += text;
    }
    else {
        info += "ALLIED LOSSES:\t 0";
    }

    event->SetTitle(title);
    event->SetInformation(info);
    return event;
}

// +--------------------------------------------------------------------+

CombatEvent*
CampaignPlanEvent::CreateEventFighterSweep(CombatAssignment* a)
{
    CombatEvent* event = 0;
    CombatGroup* group = a->GetResource();
    CombatGroup* obj = a->GetObjective();
    CombatUnit* unit = group->GetRandomUnit();
    CombatUnit* tgt = obj->GetRandomUnit();

    if (!unit || !tgt)
        return 0;

    bool success = Success(a);
    Text rgn = group->GetRegion();
    Text title = Text(group->GetName());
    Text info;

    event = new CombatEvent(campaign,
        ECombatEventType::ATTACK,
        event_time,
        group->GetIFF(),
        ECombatEventSource::TACNET,
        rgn);

    if (!event)
        return 0;

    if (unit)
        title += Text(" ") + unit->GetDesign()->abrv + "s";
    else
        title += " Fighters";

    if (RandomChance(1, 4))  title += " Clash with ";
    else if (RandomChance(1, 4))  title += " Engage ";
    else if (RandomChance(1, 4))  title += " Intercept ";
    else                          title += " Encounter ";

    title += obj->GetName();

    int tgt_count = 0;
    int unit_count = 0;

    if (success) {
        for (int i = 0; i < 2; i++) {
            if (tgt && RandomChance(3, 4)) {
                if (tgt->GetKill(1) > 0)
                    tgt_count++;
                Combatant* c = group->GetCombatant();
                if (c)     c->AddScore(tgt->GetSingleValue());
            }
        }

        if (tgt_count > 1) {
            if (tgt && RandomChance(1, 4)) {
                if (tgt->GetKill(1) > 0)
                    tgt_count++;
                Combatant* c = group->GetCombatant();
                if (c)     c->AddScore(tgt->GetSingleValue());
            }
        }
        else {
            if (unit && RandomChance(1, 5)) {
                if (unit->GetKill(1) > 0)
                    unit_count++;
                Combatant* c = obj->GetCombatant();
                if (c)     c->AddScore(unit->GetSingleValue());
            }
        }
    }
    else {
        for (int i = 0; i < 2; i++) {
            if (unit && RandomChance(3, 4)) {
                if (unit->GetKill(1) > 0)
                    unit_count++;
                Combatant* c = obj->GetCombatant();
                if (c)     c->AddScore(unit->GetSingleValue());
            }
        }

        if (tgt && RandomChance(1, 4)) {
            if (tgt->GetKill(1) > 0)
                tgt_count++;
            Combatant* c = group->GetCombatant();
            if (c)     c->AddScore(tgt->GetSingleValue());
        }
    }

    CombatGroup* us = group;
    CombatGroup* them = obj;
    int us_count = unit_count;
    int them_count = tgt_count;

    bool friendly = IsFriendlyAssignment(a);

    if (!friendly) {
        us = obj;
        them = group;
        us_count = tgt_count;
        them_count = unit_count;
    }

    if (friendly) {
        if (RandomChance())
            info = Text("MISSION:  OCA Sweep, ") + rgn + " Sector\n\n";
        else
            info = Text("MISSION:  FORCAP, ") + rgn + " Sector\n\n";

        info += GetTeamName(group);
        info += Text(" ") + group->GetDescription();
        info += Text(" engaged ") + GetTeamName(obj);
        info += Text(" ") + obj->GetDescription() + ".\n\n";
    }
    else {
        info = Text("MISSION:  Patrol, ") + rgn + " Sector\n\n";

        info += GetTeamName(obj);
        info += Text(" ") + obj->GetDescription();
        info += Text(" engaged ") + GetTeamName(group);
        info += Text(" ") + group->GetDescription() + ".\n\n";
    }

    char text[256];

    if (them_count) {
        sprintf_s(text, "ENEMY KILLED:\t %d %s destroyed\n", them_count, them->GetName().data());
        info += text;
    }
    else {
        info += "ENEMY KILLED:\t 0\n";
    }

    if (us_count) {
        sprintf_s(text, "ALLIED LOSSES:\t %d %s destroyed", us_count, us->GetName().data());
        info += text;
    }
    else {
        info += "ALLIED LOSSES:\t 0";
    }

    event->SetTitle(title);
    event->SetInformation(info);
    return event;
}

// +--------------------------------------------------------------------+

CombatEvent*
CampaignPlanEvent::CreateEventStarship(CombatAssignment* a)
{
    CombatEvent* event = 0;
    CombatGroup* group = a->GetResource();
    CombatGroup* obj = a->GetObjective();
    CombatUnit* unit = group->GetRandomUnit();
    CombatUnit* tgt = obj->GetRandomUnit();

    if (!unit || !tgt)
        return 0;

    bool success = Success(a);
    Text rgn = group->GetRegion();
    Text title = Text(group->GetName());
    Text info;

    event = new CombatEvent(campaign,
        ECombatEventType::ATTACK,
        event_time,
        group->GetIFF(),
        ECombatEventSource::TACNET,
        group->GetRegion());

    if (!event)
        return 0;

    title += Text(" Assaults ") + a->GetObjective()->GetName();

    int tgt_count = 0;
    int unit_count = 0;

    if (success) {
        if (tgt) {
            if (tgt->GetKill(1) > 0)
                tgt_count++;
            Combatant* c = group->GetCombatant();
            if (c)     c->AddScore(tgt->GetSingleValue());
        }

        if (unit && RandomChance(1, 5)) {
            if (unit->GetKill(1) > 0)
                unit_count++;
            Combatant* c = obj->GetCombatant();
            if (c)     c->AddScore(unit->GetSingleValue());
        }
    }
    else {
        for (int i = 0; i < 2; i++) {
            if (unit && RandomChance(1, 4)) {
                if (unit->GetKill(1) > 0)
                    unit_count++;
                Combatant* c = obj->GetCombatant();
                if (c)     c->AddScore(unit->GetSingleValue());
            }
        }
    }

    CombatGroup* us = group;
    CombatGroup* them = obj;
    int us_count = unit_count;
    int them_count = tgt_count;

    bool friendly = IsFriendlyAssignment(a);

    if (friendly) {
        info = Text("MISSION:  Fleet Action, ") + rgn + " Sector\n\n";
    }
    else {
        info = Text("EVENT:  ") + rgn + " Sector\n\n";
        us = obj;
        them = group;
        us_count = tgt_count;
        them_count = unit_count;
    }

    info += GetTeamName(group);
    info += Text(" ") + group->GetDescription();

    if (success)
        info += " successfully assaulted ";
    else if (!friendly)
        info += " assault against ";
    else
        info += " attempted assault on ";

    info += GetTeamName(obj);
    info += Text(" ") + obj->GetDescription();

    if (!success && !friendly)
        info += " failed.\n\n";
    else
        info += ".\n\n";

    char text[256];

    if (them_count) {
        if (friendly) {
            if (tgt->GetCount() > 1) {
                sprintf_s(text, "ENEMY KILLED:\t %d %s destroyed\n", them_count, tgt->GetName().data());
            }
            else {
                sprintf_s(text, "ENEMY KILLED:\t %s destroyed\n", tgt->GetName().data());
            }
        }
        else {
            if (unit->GetCount() > 1) {
                sprintf_s(text, "ENEMY KILLED:\t %d %s destroyed\n", them_count, unit->GetName().data());
            }
            else {
                sprintf_s(text, "ENEMY KILLED:\t %s destroyed\n", unit->GetName().data());
            }
        }

        info += text;
    }
    else {
        info += "ENEMY KILLED:\t 0\n";
    }

    if (us_count) {
        if (!friendly)
            sprintf_s(text, "ALLIED LOSSES:\t %s destroyed\n", tgt->GetName().data());
        else
            sprintf_s(text, "ALLIED LOSSES:\t %s destroyed", unit->GetName().data());

        info += text;
    }
    else {
        info += "ALLIED LOSSES:\t 0";
    }

    event->SetTitle(title);
    event->SetInformation(info);
    return event;
}

// +--------------------------------------------------------------------+

bool
CampaignPlanEvent::IsFriendlyAssignment(CombatAssignment* a)
{
    if (!campaign || !a || !a->GetResource())
        return false;

    int a_team = a->GetResource()->GetIFF();
    CombatGroup* player = campaign->GetPlayerGroup();

    if (player && (player->GetIFF() == a_team))
        return true;

    return false;
}

bool
CampaignPlanEvent::Success(CombatAssignment* a)
{
    if (!campaign || !a || !a->GetResource())
        return false;

    int odds = 6 - campaign->GetCampaignId();

    if (odds < 1)
        odds = 1;

    bool success = RandomChance(odds, 5);

    if (!IsFriendlyAssignment(a))
        success = !success;

    return success;
}

// +--------------------------------------------------------------------+

Text
CampaignPlanEvent::GetTeamName(CombatGroup* g)
{
    while (g->GetParent())
        g = g->GetParent();

    return g->GetName();
}

