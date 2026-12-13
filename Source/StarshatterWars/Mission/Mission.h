/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (C) 2025-2026. All Rights Reserved.

    ORIGINAL AUTHOR AND STUDIO: John DiCamillo / Destroyer Studios LLC

    SUBSYSTEM:    Stars.exe
    FILE:         Mission.h
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    Mission
    - Mission definition and parsing.
    - MissionElement has been separated into MissionElement.h to keep this header lighter.
    - MissionLoad and MissionShip remain here for now (implementation stays where it is).
*/

#pragma once

#include "Types.h"
#include "Intel.h"
#include "RLoc.h"
#include "SimUniverse.h"
#include "SimScene.h"
#include "Skin.h"
#include "Physical.h"
#include "List.h"
#include "Text.h"

// Unreal math types:
#include "Math/Vector.h"               // FVector
#include "Math/Color.h"                // FColor
#include "Math/UnrealMathUtility.h"    // Math

#include "MissionElement.h"
#include "MissionLoad.h"

#include "GameStructs.h"

// +--------------------------------------------------------------------+

class Mission;
class MissionLoad;
class MissionEvent;
class MissionShip;

class CombatGroup;
class CombatUnit;

class Ship;
class SimSystem;
class SimElement;
class ShipDesign;
class WeaponDesign;
class StarSystem;
class Instruction;

class Term;
class TermArray;
class TermStruct;

// +--------------------------------------------------------------------+

class Mission
{
public:
    static const char* TYPENAME() { return "Mission"; }

public:
    Mission();  
    Mission(int id, const char* filename = 0, const char* path = 0);
    virtual ~Mission();

    int operator == (const Mission& m) const { return id == m.id; }

    virtual void            Validate();
    virtual bool            Save();
    bool BuildEditableJson(FString& Out);
    virtual bool            ParseMission(const char* buffer);
    virtual void            SetPlayer(MissionElement* player_element);
    virtual MissionElement* GetPlayer();

    // accessors/mutators:
    static constexpr int FreeFlightId = 900001;
    static constexpr int TestFlightId = 900002;
    bool IsTestFlight() const { return id == TestFlightId; }
    bool IsFreeFlight() const { return id == FreeFlightId || IsTestFlight(); }
    static constexpr int RegionalAgentMissionOffset = 910000;
    bool IsRegionalAgentMission() const { return id > RegionalAgentMissionOffset && id < 1000000; }
    int               GetIdentity()     const { return id; }
    const char*       FileName()        const { return filename; }
    const char*       GetName()         const { return name; }
    const char*       GetDescription()  const { return desc; }
    const char*       GetSituation()    const { return sitrep; }
    const char*       GetObjective()    const { return objective; }
    const char*       GetSystem()       const { return system; }
    const char*       GetScriptName()   const { return script; }
    const char*       GetSubtitles()    const;
    FString           GetBriefingCaptionText(bool bIncludeTemplateObjective = true) const;
    FString           GetBriefingVoiceOverAsset(const FString& SpeakerPreset) const;
    FString           GetRadioBriefingSpeaker() const;
    int32             GetBriefingCampaignId() const { return BriefingCampaignId; }
    const FString&    GetBriefingUnlockScene() const { return BriefingUnlockScene; }
    int               GetStart()        const { return start; }
    double            GetStardate()     const { return stardate; }
    int               GetMissionType()  const { return type; }
    const char*       GetTypeName()     const { return GetRoleName(type); }
    int               GetTeam()         const { return team; }
    bool              IsOK()            const { return ok; }
    bool              IsActive()        const { return active; }
    bool              IsComplete()      const { return complete; }

    StarSystem*       GetStarSystem() const { return star_system; }
    List<StarSystem>& GetSystemList() { return system_list; }
    const char*       GetRegion()     const { return region; }

    List<MissionElement>& GetElements() { return elements; }
    virtual MissionElement* FindElement(const char* name);
    virtual void            AddElement(MissionElement* elem);

    List<MissionEvent>& GetEvents() { return events; }
    MissionEvent* FindEvent(int event_type) const;
    virtual void       AddEvent(MissionEvent* event);

    MissionElement* GetTarget() const { return target; }
    MissionElement* GetWard()   const { return ward; }

    void              SetName(const char* n) { name = n; }
    void              SetIdentity(int i) { id = i; }
    void              SetDescription(const char* d) { desc = d; }
    void              SetSituation(const char* sit) { sitrep = sit; }
    void              SetObjective(const char* obj) { objective = obj; }
    void              SetScriptName(const char* scr) { script = scr; }
    void              SetSystem(const char* sys) { system = sys; }
    void              SetStart(int s) { start = s; }
    void              SetEnd(int e) { end = e; }
    void              SetMissionType(int t) { type = t; }
    void              SetTeam(int iff) { team = iff; }
    void              SetDisplayTime(EMissionDisplayType dt) { DisplayType = dt; }
    void              SetStarSystem(StarSystem* s);
    void              SetRegion(const char* rgn) { region = rgn; }
    void              SetOK(bool a) { ok = a; }
    void              SetActive(bool a) { active = a; }
    void              SetComplete(bool c) { complete = c; }
    void              EndFromScript(TOptional<bool> Outcome) { ScriptedOutcome = Outcome; bScriptedEndReached = true; }
    void              ResetScriptedEnding() { ScriptedOutcome.Reset(); bScriptedEndReached = false; }
    bool              HasReachedScriptedEnd() const { return bScriptedEndReached; }
    TOptional<bool>   GetScriptedOutcome() const { return ScriptedOutcome; }
    void              SetTarget(MissionElement* t) { target = t; }
    void              SetWard(MissionElement* w) { ward = w; }
    

    void              ClearSystemList();
    void              InitializeFromInfo(const MissionInfo& Info);

    void              IncreaseElemPriority(int index);
    void              DecreaseElemPriority(int index);
    void              IncreaseEventPriority(int index);
    void              DecreaseEventPriority(int index);

    bool IsStoryMission() const { return bStoryMission; }
    void SetStoryMission(int32 Points) { bStoryMission = true; StoryPoints = FMath::Max(0, Points); }
    int32 GetStoryPoints() const { return StoryPoints; }
    EMissionSource GetSource() const { return Source; }
    void SetSource(EMissionSource InSource) { Source = InSource; }

    bool IsScripted() const { return Source == EMissionSource::Scripted; }
    bool IsTemplate() const { return Source == EMissionSource::Template; }

    static const char* GetRoleName(int role);
    static EMissionType EnumFromName(const char* n);
    static int         TypeFromName(const char* n);

    Text              ErrorMessage() const { return errmsg; }
    void              AddError(Text err);

    Text              Serialize(const char* player_elem = 0, int player_index = 0, bool use_simulation = true);

    template <typename TMissionData>
    bool LoadMissionCommon(const TMissionData& InData, bool bFullReset);

    bool LoadFromCampaignMissionData(const FS_CampaignMission& InMission);
    bool LoadFromTemplateMissionData(const FS_TemplateMission& InTemplate);

protected:
    const TCHAR* GetTemplateBriefingName() const;
    MissionElement* ParseElement(TermStruct* val);
    MissionEvent* ParseEvent(TermStruct* val);
    MissionShip* ParseShip(TermStruct* val, MissionElement* element);
    Instruction* ParseInstruction(TermStruct* val, MissionElement* element);
    void              ParseLoadout(TermStruct* val, MissionElement* element);
    RLoc* ParseRLoc(TermStruct* val);

    int               id;
    char              filename[64];
    FString           SaveDirectory;
    Text              region;
    Text              system;
    Text              name;
    Text              desc;
    Text              script;
    int               type;
    int               team;
    int               start;
    int               end;
    double            stardate;
    bool              ok;
    bool              active;
    bool              complete;
    bool              degrees;
    EMissionDisplayType DisplayType;
    Text              objective;
    Text              sitrep;
    FString           BriefingVoiceOver;
    TMap<FString, FString> BriefingVoiceOverAssets;
    int32             BriefingCampaignId = 0;
    FString           BriefingUnlockScene;
    Text              errmsg;
    Text              subtitles;
    StarSystem*       star_system;
    List<StarSystem>  system_list;
    bool              bTemplate;

    List<MissionElement> elements;
    List<MissionEvent>   events;

    MissionElement* target;
    MissionElement* ward;
    MissionElement* current;

    EMissionSource Source = EMissionSource::Unknown;
    bool bStoryMission = false;
    int32 StoryPoints = 0;
    bool bScriptedEndReached = false;
    TOptional<bool> ScriptedOutcome;
};

