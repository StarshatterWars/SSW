// Game-thread only. The broker owns the opaque credentials outside the worker directory.
#include "HighlandBlockade.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"

namespace CampaignWorker
{
static void Commit(Campaign& Story,Mission& Flight,bool bPrimary,bool bWon)
{
    FString Directory,Instance,Text;
    const TCHAR* Args=FCommandLine::Get();
    if(!IsRunningDedicatedServer() || !FParse::Param(Args,TEXT("SSWManagedFleet")) ||
       !FParse::Value(Args,TEXT("FractalVerseSaveDir="),Directory) ||
       !FParse::Value(Args,TEXT("FractalVerseInstance="),Instance) ||
       !FFileHelper::LoadFileToString(Text,*(Directory/TEXT("sortie-order.json"))))return;
    TSharedPtr<FJsonObject> Order;
    if(!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Order) || !Order ||
       Order->GetStringField(TEXT("instance"))!=Instance ||
       Order->GetIntegerField(TEXT("campaign"))!=Story.GetCampaignId())return;
    const FString Key=Order->GetStringField(TEXT("missionId"));
    const FString File=FPaths::GetCleanFilename(UTF8_TO_TCHAR(Flight.FileName()));
    if(Key!=File && Key!=FString::FromInt(Flight.GetIdentity()))return;
    TArray<TSharedPtr<FJsonValue>> Events;
    auto Add=[&](const FString& Type)
    {
        auto Item=MakeShared<FJsonObject>();
        Item->SetStringField(TEXT("type"),Type);
        Events.Add(MakeShared<FJsonValueObject>(Item));
        return Item;
    };
    if(bPrimary)
    {
        auto Item=Add(TEXT("primary"));
        Item->SetStringField(TEXT("id"),TEXT("flight"));
        Item->SetStringField(TEXT("status"),bWon ? TEXT("complete") : TEXT("failed"));
    }
    if(Story.GetCampaignId()==2)
    {
        const auto Progress=HighlandBlockade::Read(Story);
        for(int32 I=0;I<5;++I)if(Progress.Cleared&(1<<I))
        {
            auto Field=Add(TEXT("minefield"));
            Field->SetStringField(TEXT("region"),TEXT("Trellis"));
            Field->SetStringField(TEXT("name"),FString::Printf(TEXT("Minefield %c"),'A'+I));
            Field->SetNumberField(TEXT("remaining"),0);
        }
        if(Progress.bUdelDestroyed)Add(TEXT("loss"))->SetStringField(TEXT("id"),TEXT("Dantari/805"));
    }
    if(!Flight.IsStoryMission() && (Story.GetCampaignId()==4 || Story.GetCampaignId()==5))
    {
        for(auto* Group=Flight.GetTarget() ? Flight.GetTarget()->GetCombatGroup() : nullptr;Group;Group=Group->GetParent())
        {
            const int32 Type=int32(Group->GetType()),Number=Group->GetID();
            if(Group->GetIFF()!=2)continue;
            if(Story.GetCampaignId()==4 ? !(Type==7 && (Number==3 || Number==5)) :
               !((Type==11 && (Number==4 || Number==12)) || (Type==7 && Number==9)))continue;
            auto Item=Add(TEXT("formation"));
            Item->SetStringField(TEXT("faction"),TEXT("Marakan Hegemony"));
            Item->SetNumberField(TEXT("groupType"),Type);
            Item->SetNumberField(TEXT("groupId"),Number);
            Item->SetNumberField(TEXT("remaining"),Group->CalcValue());
            break;
        }
    }
    Order->SetArrayField(TEXT("events"),Events);
    FString Body;
    const FString Pending=Directory/TEXT("sortie-result.pending");
    if(!FJsonSerializer::Serialize(Order.ToSharedRef(),TJsonWriterFactory<>::Create(&Body)) ||
       !FFileHelper::SaveStringToFile(Body,*Pending,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
       !IFileManager::Get().Move(*(Directory/TEXT("sortie-result.json")),*Pending,true,true))
        UE_LOG(LogTemp,Warning,TEXT("Campaign debrief could not be published"));
}
}
