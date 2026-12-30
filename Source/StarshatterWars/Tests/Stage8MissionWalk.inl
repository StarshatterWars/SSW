#if WITH_EDITOR
#include "../Display/AgentsDlg.h"
#include "PlayerSaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "MissionEvent.h"
#include "AirfieldOperations.h"
#include "DynamicMissionAI.h"

// Called only from the isolated, standalone Janek survey. No writes to career slots.
struct FStage8MissionWalk
{
    static bool ShowJournal(UWorld* World)
    {
        auto* Saved=Cast<UPlayerSaveGame>(UGameplayStatics::LoadGameFromSlot(TEXT("Stage8Outcome"),0));
        auto* Pilot=PlayerCharacter::GetCurrentPlayer();
        auto* Game=Cast<USSWGameInstance>(World->GetGameInstance());
        if (!Saved || !Game || !Pilot) return false;
        auto* Profiles=Game->GetSubsystem<UStarshatterPlayerSubsystem>();
        if (!Profiles) return false;
        const auto& Source=Saved->PlayerInfo;
        AgentAI Fixture;
        if (!Fixture.RestoreJournal(Source.AgentJournalJson)) return false;
        const auto* Outcome=Fixture.LatestOutcome(TEXT("Restart escort"));
        if (!Outcome || !Outcome->Issuer.ToString().StartsWith(TEXT("Watch"))) return false;
        const FName Key=AgentAI::PilotKey(*Pilot);
        // Match the synthetic restart fixture to the live UI pilot and the catalog
        // issuer of AllianceWatch2. Keep the assignment, result and payment intact.
        TArray<TSharedPtr<FJsonValue>> Rows;
        if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source.AgentJournalJson),Rows)) return false;
        for (auto& Row:Rows)
        {
            auto Obj=Row->AsObject();
            if (!Obj || Obj->GetStringField(TEXT("Pilot"))!=TEXT("Restart escort")) return false;
            Obj->SetStringField(TEXT("Pilot"),Key.ToString());
            Obj->SetStringField(TEXT("Issuer"),TEXT("MeridianFleetCommand"));
        }
        FString Json;
        if (!FJsonSerializer::Serialize(Rows,TJsonWriterFactory<>::Create(&Json))) return false;
        auto& Profile=Profiles->GetMutablePlayerInfo();
        Profile.DynamicAssignmentsJson=Source.DynamicAssignmentsJson;
        auto& Journal=Game->GetTrainingAgent();
        if (!Journal.RestoreJournal(Json) || !Journal.IsCompleted(Key,Outcome->MissionId)) return false;
        auto* Screen=CreateWidget<UAgentsDlg>(World->GetFirstPlayerController(),UAgentsDlg::StaticClass());
        if (!Screen) return false;
        Screen->UseStandaloneFrame();
        Screen->DirectoryScope=EAgentDirectoryScope::EmpireWide;
        Screen->SelectedSystem=TEXT("Solus");
        Screen->SelectedAgent=TEXT("MeridianFleetCommand");
        Screen->AddToViewport(50000);
        Screen->RefreshBoard();
        UE_LOG(LogTemp,Display,TEXT("HistoryQA issuer=%s report=%s"),*Screen->SelectedAgent.ToString(),*DynamicMissionAI::Debrief(Profile,Outcome->MissionId));
        return Screen->SelectedAgent==TEXT("MeridianFleetCommand");
    }

    static bool Airfield(Ship& Site,int32 Step)
    {
        struct FEvent { int Type,Value,Side,Owner,Damage; };
        static const FEvent Events[]={
            {MissionEvent::DAMAGE,15,0,1,15},{MissionEvent::IFF,2,0,2,15},
            {MissionEvent::DAMAGE,3,1,2,15},{MissionEvent::DAMAGE,3,2,2,12},
            {MissionEvent::DAMAGE,12,2,2,0},{MissionEvent::DAMAGE,15,0,2,15},
            {MissionEvent::IFF,1,0,1,15},{MissionEvent::DAMAGE,1,1,1,14},
            {MissionEvent::DAMAGE,2,1,1,12},{MissionEvent::DAMAGE,12,1,1,0}};
        if (!Site.GetFlightDeck(0) || !Site.IsGroundUnit() || Step<0 || Step>=UE_ARRAY_COUNT(Events)) return false;
        const FEvent& E=Events[Step];
        MissionEvent Event;
        Event.SetEvent(E.Type);
        Event.SetEventShip(Site.GetName());
        Event.SetEventMessage("Airfield");
        const int Params[]={E.Value,E.Side};
        Event.SetEventParams(Params,E.Type==MissionEvent::IFF ? 1 : 2);
        Event.Execute(false);
        const int32 Damage=Site.GetFlightDeck(0)->FacilityDamage;
        const auto* Why=AirfieldOperations::Denial(Site,E.Owner,true,true);
        UE_LOG(LogTemp,Display,TEXT("CaptureQA step=%d base=%hs owner=%d damage=%d status=%s"),
            Step,Site.GetName(),Site.GetIFF(),Damage,Why ? Why : TEXT("ready"));
        return Site.GetIFF()==E.Owner && Damage==E.Damage && (Why!=nullptr)==(Damage!=0);
    }
};
#endif
