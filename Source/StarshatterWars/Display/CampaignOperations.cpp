#include "CampaignOperations.h"
#include "CampaignPresentationRules.h"
#include "StarshatterGameDataSubsystem.h"
#include "StarshatterPlayerSubsystem.h"
#include "EconomyAuthority.h"
#include "EconomyServiceEndpoint.h"
#include "Engine/GameInstance.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Text/STextBlock.h"

namespace CampaignOperations
{
using FObject = TSharedPtr<FJsonObject>;

class SOperations final : public SCompoundWidget
{
    enum class EPage { Mine, New, Browser, Invitations };
    EPage Page=EPage::Mine;
    TWeakObjectPtr<UGameInstance> Game;
    TFunction<void(int32)> Close;
    TSharedPtr<SVerticalBox> Body;
    TSharedPtr<SEditableTextBox> Invite, StartUtc;
    TArray<FObject> Rows;
    FString Pilot, World, Token, Status;
    FObject Lobby;
    bool Busy=false, Connected=false, Graduate=false;

    static FString Identity(const FS_PlayerGameInfo& Info)
    {
        return FString::Printf(TEXT("%d:%s"),Info.Empire,*Info.Name);
    }

    TSharedRef<SWidget> Label(const FString& Text,int32 Size=16) const
    {
        return SNew(STextBlock).Text(FText::FromString(Text)).AutoWrapText(true)
            .ColorAndOpacity(FLinearColor(.78f,.9f,1.f)).Font(FCoreStyle::GetDefaultFontStyle("Regular",Size));
    }

    TSharedRef<SWidget> Action(const FString& Text,TFunction<void()> Run,bool Enabled=true)
    {
        return SNew(SButton).IsEnabled_Lambda([this,Enabled]{return Enabled && !Busy;})
            .ButtonColorAndOpacity(FLinearColor(.055f,.20f,.34f)).ContentPadding(FMargin(14,10))
            .OnClicked_Lambda([Run]{Run();return FReply::Handled();})[Label(Text)];
    }

    void Post(const FString& Op,FObject Data=MakeShared<FJsonObject>())
    {
        if (Busy || !Game.IsValid()) return;
        const auto* Players=Game->GetSubsystem<UStarshatterPlayerSubsystem>();
        if (!Players || Identity(Players->GetPlayerInfo())!=Pilot)
        { Status=TEXT("Pilot changed. Reopen Campaign Operations.");return; }
        Graduate=CampaignPresentationRules::HasPassedFlightSchool(Players->GetPlayerInfo());
        if ((Op==TEXT("create") || Op==TEXT("join")) && !Graduate)
        { Status=TEXT("Pass flight school before joining a campaign.");return; }
        // Phase 9.1 is a trusted local adapter. Never send service credentials to a game host.
        if (Pilot.Contains(TEXT("\r")) || Pilot.Contains(TEXT("\n")))
        { Status=TEXT("Invalid pilot ID.");return; }
        const auto Endpoint=FEconomyServiceEndpoint::Load();
        FString Key;
        if (!Endpoint.bValid || !Endpoint.bLoopback || !Endpoint.Url.StartsWith(TEXT("http://127.0.0.1:")) ||
            !FFileHelper::LoadFileToString(Key,*(SSWEconomyAuthority::StateDirectory()/TEXT("authority.key"))) ||
            Key.TrimStartAndEnd().Len()!=64)
        { Status=TEXT("Local campaign service unavailable. Training and Freeverse remain available.");return; }
        Key.TrimStartAndEndInline();
        for (TCHAR C:Key) if (!FChar::IsHexDigit(C)) {Status=TEXT("Invalid local service key.");return;}
        Data->SetStringField(TEXT("pilotId"),Pilot);
        if (Op!=TEXT("browse") && Op!=TEXT("create") && !World.IsEmpty()) Data->SetStringField(TEXT("worldId"),World);
        FString Payload;
        if (!FJsonSerializer::Serialize(Data.ToSharedRef(),TJsonWriterFactory<>::Create(&Payload))) return;
        auto Request=FHttpModule::Get().CreateRequest();
        Request->SetURL(Endpoint.Url+TEXT("/v2/campaigns/")+Op);
        Request->SetVerb(TEXT("POST"));
        Request->SetHeader(TEXT("Authorization"),TEXT("Bearer ")+Key);
        Request->SetHeader(TEXT("Content-Type"),TEXT("application/json"));
        if (Graduate) Request->SetHeader(TEXT("X-SSW-Graduate"),Pilot);
        if (!Token.IsEmpty()) Request->SetHeader(TEXT("X-SSW-Session"),Token);
        Request->SetContentAsString(Payload);
        Request->SetTimeout(12.f);
        Request->OnProcessRequestComplete().BindSP(this,&SOperations::Reply,Op);
        Busy=true;
        if (Op!=TEXT("state")) Status=TEXT("Contacting local universe service...");
        if (!Request->ProcessRequest() && Busy)
        {
            Busy=false;
            Disconnect();
            Status=TEXT("Campaign service offline.");
            Draw();
        }
    }

    void Reply(FHttpRequestPtr,FHttpResponsePtr Response,bool Success,FString Op)
    {
        Busy=false;
        FObject Result;
        if (!Success || !Response || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()),Result) ||
            !Result || Response->GetResponseCode()!=200)
        {
            Status=TEXT("Campaign service unavailable. Refresh to retry.");
            if (Result) Result->TryGetStringField(TEXT("error"),Status);
            if (Op==TEXT("browse")) {Connected=false;Rows.Reset();}
            if (Op==TEXT("state") || Op==TEXT("leave") || Op==TEXT("join")) Disconnect();
            Draw();
            return;
        }
        Connected=true;
        Status.Empty();
        if (Op==TEXT("create"))
        {
            const auto Meta=Result->GetObjectField(TEXT("campaign"));
            double Start=0;
            if (Meta->TryGetNumberField(TEXT("startsAtUtc"),Start) && Start>FDateTime::UtcNow().ToUnixTimestamp())
            { Disconnect(); Show(EPage::Mine); return; }
            World=Result->GetStringField(TEXT("worldId"));Post(TEXT("join"));return;
        }
        if (Op==TEXT("join")) {Token=Result->GetStringField(TEXT("session"));Post(TEXT("state"));return;}
        if (Op==TEXT("leave")) {Disconnect();Page=EPage::Mine;Draw();Post(TEXT("browse"));return;}
        if (Op==TEXT("grant") || Op==TEXT("revoke")) {Post(TEXT("state"));return;}
        if (Op==TEXT("state"))
        {
            // A heartbeat must not steal focus from a commander typing an invitation.
            bool WasPaused=false, IsPaused=false;
            if (Lobby) Lobby->TryGetBoolField(TEXT("campaignPaused"),WasPaused);
            Result->TryGetBoolField(TEXT("campaignPaused"),IsPaused);
            if (Lobby && WasPaused==IsPaused && Lobby->GetIntegerField(TEXT("online"))==Result->GetIntegerField(TEXT("online")) &&
                Lobby->GetObjectField(TEXT("campaign"))->GetNumberField(TEXT("revision"))==
                Result->GetObjectField(TEXT("campaign"))->GetNumberField(TEXT("revision"))) return;
            Lobby=Result;
        }
        if (Op==TEXT("browse"))
        {
            Rows.Reset();
            for (const auto& Value:Result->GetArrayField(TEXT("campaigns"))) Rows.Add(Value->AsObject());
            Graduate=Result->GetBoolField(TEXT("qualified"));
        }
        Draw();
    }

    void Disconnect() {Token.Empty();World.Empty();Lobby.Reset();Invite.Reset();}
    void Show(EPage Next) {Page=Next;Draw();Post(TEXT("browse"));}
    FString Title(const FString& Id) const
    {
        if (Game.IsValid() && Id.IsNumeric())
            if (const auto* Data=Game->GetSubsystem<UStarshatterGameDataSubsystem>())
                if (const auto* Row=Data->GetCampaignByIndex1Based(FCString::Atoi(*Id))) return Row->Name;
        return Id;
    }

    void Add(TSharedRef<SWidget> Item)
    {
        Body->AddSlot().AutoHeight().Padding(0,5)[Item];
    }

    void Draw()
    {
        Body->ClearChildren();
        if (Lobby)
        {
            const auto& Meta=Lobby->GetObjectField(TEXT("campaign"));
            const FString Leader=Meta->GetStringField(TEXT("leader"));
            const bool Coop=Meta->GetStringField(TEXT("mode"))==TEXT("coop");
            Add(Label(Title(Meta->GetStringField(TEXT("campaignId")))+TEXT("   /   ")+World.Left(8),24));
            Add(Label(FString::Printf(TEXT("Commander  %s     |     %d / %d pilots     |     %d online     |     %d missions completed"),
                *Leader,Meta->GetArrayField(TEXT("members")).Num(),Coop?8:1,Lobby->GetIntegerField(TEXT("online")),Meta->GetArrayField(TEXT("missions")).Num())));
            const FObject* Next=nullptr;
            if (Lobby->TryGetObjectField(TEXT("nextStory"),Next) && Next && Next->IsValid())
            {
                const FString Name=(*Next)->GetStringField(TEXT("title"));
                const int64 Start=int64((*Next)->GetNumberField(TEXT("startSeconds")));
                bool bBlocked=false;
                (*Next)->TryGetBoolField(TEXT("blocked"),bBlocked);
                if(bBlocked)
                {
                    Add(Label((*Next)->GetStringField(TEXT("operation"))));
                    TArray<FString> Goals,Complete;
                    (*Next)->TryGetStringArrayField(TEXT("objectives"),Goals);
                    (*Next)->TryGetStringArrayField(TEXT("completedObjectives"),Complete);
                    for(const auto& Goal:Goals)if(!Complete.Contains(Goal))Add(Label(TEXT("    ")+Goal));
                }
                const TCHAR* State=bBlocked ? TEXT("Operation pending") : (*Next)->GetBoolField(TEXT("inFlight")) ? TEXT("Flight in progress") :
                    (*Next)->GetBoolField(TEXT("timeReached")) ? TEXT("Start time reached") : TEXT("Scheduled");
                Add(Label(FString::Printf(TEXT("Next story    %s    |    Day %lld  %02lld:%02lld    |    %s"),
                    *Name,Start/86400+1,(Start/3600)%24,(Start/60)%60,State)));
            }
            const TArray<TSharedPtr<FJsonValue>>* Recap=nullptr;
            if (Lobby->TryGetArrayField(TEXT("catchUp"),Recap) && Recap && Recap->Num())
            {
                Add(Label(TEXT("Previously flown by this group")));
                for (const auto& Leg:*Recap) Add(Label(TEXT("    ")+Leg->AsString()));
            }
            for (const auto& Member:Meta->GetArrayField(TEXT("members"))) Add(Label(Member->AsString()));
            if (Leader==Pilot && Coop)
            {
                const FText SavedText=Invite?Invite->GetText():FText::GetEmpty();
                Add(SNew(SHorizontalBox)
                    +SHorizontalBox::Slot()[SAssignNew(Invite,SEditableTextBox).Text(SavedText).HintText(INVTEXT("Pilot ID (empire:callsign)"))]
                    +SHorizontalBox::Slot().AutoWidth()[Action(TEXT("Invite"),[this]{Manage(TEXT("grant"));})]
                    +SHorizontalBox::Slot().AutoWidth()[Action(TEXT("Revoke"),[this]{Manage(TEXT("revoke"));})]);
                const TArray<TSharedPtr<FJsonValue>>* Pending=nullptr;
                if (Meta->TryGetArrayField(TEXT("invites"),Pending))
                    for (const auto& Entry:*Pending) Add(Label(TEXT("Invited    ")+Entry->AsString()));
            }
            Add(Action(TEXT("Leave session"),[this]{Post(TEXT("leave"));}));
            return;
        }
        Add(SNew(SHorizontalBox)
            +SHorizontalBox::Slot().AutoWidth()[Action(TEXT("My campaigns"),[this]{Show(EPage::Mine);})]
            +SHorizontalBox::Slot().AutoWidth()[Action(TEXT("New campaign"),[this]{Show(EPage::New);})]
            +SHorizontalBox::Slot().AutoWidth()[Action(TEXT("Server browser"),[this]{Show(EPage::Browser);})]
            +SHorizontalBox::Slot().AutoWidth()[Action(TEXT("Invitations"),[this]{Show(EPage::Invitations);})]
            +SHorizontalBox::Slot().AutoWidth()[Action(TEXT("Refresh"),[this]{Post(TEXT("browse"));})]);
        if (!Graduate) Add(Label(TEXT("Complete flight school to start or join. Open Training / Freeverse and visit the training agent.")));
        if (!Connected || !Game.IsValid()) return;
        if (Page==EPage::New)
        {
            const auto* Players=Game->GetSubsystem<UStarshatterPlayerSubsystem>();
            if (!Players) return;
            Add(Label(TEXT("Campaign start (UTC). Leave blank to start now. Time pauses while empty.")));
            Add(SAssignNew(StartUtc,SEditableTextBox).HintText(INVTEXT("YYYY-MM-DD HH:MM")));
            for (int32 Index=2;Index<=5;++Index)
            {
                const FString Id=FString::FromInt(Index);
                const bool Unlocked=CampaignPresentationRules::IsCampaignUnlocked(Index,Players->GetPlayerInfo());
                Add(SNew(SHorizontalBox)
                    +SHorizontalBox::Slot().VAlign(VAlign_Center)[Label(Title(Id)+(Unlocked?TEXT(""):TEXT("  (locked)")))]
                    +SHorizontalBox::Slot().AutoWidth()[Action(TEXT("Solo"),[this,Id]{CreateRun(Id,false,false);},Graduate && Unlocked)]
                    +SHorizontalBox::Slot().AutoWidth()[Action(TEXT("Invite only"),[this,Id]{CreateRun(Id,true,false);},Graduate && Unlocked)]
                    +SHorizontalBox::Slot().AutoWidth()[Action(TEXT("Public"),[this,Id]{CreateRun(Id,true,true);},Graduate && Unlocked && Index==2)]);
            }
            return;
        }
        int32 Count=0;
        for (const auto& Row:Rows)
        {
            const bool Member=Row->GetBoolField(TEXT("member"));
            const bool Public=Row->GetBoolField(TEXT("public"));
            if ((Page==EPage::Mine && !Member) || (Page==EPage::Invitations && !Row->GetBoolField(TEXT("invited"))) ||
                (Page==EPage::Browser && !Public)) continue;
            ++Count;
            const FString Id=Row->GetStringField(TEXT("worldId"));
            const int32 Seats=Row->GetIntegerField(TEXT("pilots")), Max=Row->GetIntegerField(TEXT("capacity"));
            const bool Full=!Member && Seats>=Max;
            bool Scheduled=false;
            Row->TryGetBoolField(TEXT("scheduled"),Scheduled);
            FString Details=FString::Printf(TEXT("%s   /   %s   /   %s   /   %s\n%d of %d pilots     %d online     %d missions completed"),
                *Title(Row->GetStringField(TEXT("campaignId"))),*Id.Left(8),*Row->GetStringField(TEXT("leader")),
                Max==1?TEXT("Solo"):Public?TEXT("Public"):TEXT("Invite only"),Seats,Max,
                Row->GetIntegerField(TEXT("online")),Row->GetIntegerField(TEXT("completed")));
            if (Scheduled)
                Details+=TEXT("   Starts ")+FDateTime::FromUnixTimestamp(int64(Row->GetNumberField(TEXT("startsAtUtc")))).ToString(TEXT("%Y-%m-%d %H:%M UTC"));
            Add(SNew(SHorizontalBox)+SHorizontalBox::Slot()[Label(Details)]
                +SHorizontalBox::Slot().AutoWidth()[Action(Scheduled?TEXT("Scheduled"):Member?TEXT("Continue"):Full?TEXT("Full"):TEXT("Join"),
                    [this,Id]{World=Id;Post(TEXT("join"));},Graduate && !Full && !Scheduled)]);
        }
        if (!Count) Add(Label(Page==EPage::Mine?TEXT("No saved campaigns."):Page==EPage::Browser?TEXT("No public campaigns."):TEXT("No pending invitations.")));
    }

    void Manage(const FString& Op)
    {
        const FString Target=Invite->GetText().ToString().TrimStartAndEnd();
        if (Target.IsEmpty()) return;
        auto Data=MakeShared<FJsonObject>();
        Data->SetStringField(TEXT("memberId"),Target);
        Post(Op,Data);
    }
    void CreateRun(const FString& Id,bool Coop,bool Public)
    {
        auto Data=MakeShared<FJsonObject>();
        const FString Input=StartUtc.IsValid()?StartUtc->GetText().ToString().TrimStartAndEnd():FString();
        if (!Input.IsEmpty())
        {
            FDateTime Start;
            if (Input.Len()!=16 || !FDateTime::ParseIso8601(*(Input.Replace(TEXT(" "),TEXT("T"))+TEXT(":00Z")),Start) ||
                Start.ToString(TEXT("%Y-%m-%d %H:%M"))!=Input || Start<=FDateTime::UtcNow())
            {Status=TEXT("Enter a future UTC start as YYYY-MM-DD HH:MM.");Draw();return;}
            Data->SetNumberField(TEXT("startsAtUtc"),double(Start.ToUnixTimestamp()));
        }
        Data->SetStringField(TEXT("campaignId"),Id);
        Data->SetStringField(TEXT("mode"),Coop?TEXT("coop"):TEXT("solo"));
        Data->SetBoolField(TEXT("public"),Public);
        Post(TEXT("create"),Data);
    }
    EActiveTimerReturnType Heartbeat(double,float)
    {
        if (Lobby && !Busy) Post(TEXT("state"));
        return EActiveTimerReturnType::Continue;
    }
public:
    SLATE_BEGIN_ARGS(SOperations) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&,UGameInstance* Instance,TFunction<void(int32)> Exit)
    {
        Game=Instance;
        Close=MoveTemp(Exit);
        const auto& Info=Instance->GetSubsystem<UStarshatterPlayerSubsystem>()->GetPlayerInfo();
        Pilot=Identity(Info);
        Graduate=CampaignPresentationRules::HasPassedFlightSchool(Info);
        ChildSlot[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(FLinearColor(.009f,.023f,.046f,.99f)).Padding(32)
            [SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
            [SNew(SBox).WidthOverride(1100).HeightOverride(680)
            [SNew(SVerticalBox)
            +SVerticalBox::Slot().AutoHeight().Padding(0,12)[Label(TEXT("CAMPAIGN OPERATIONS     /     ")+Pilot,25)]
            +SVerticalBox::Slot()[SNew(SScrollBox)+SScrollBox::Slot()[SAssignNew(Body,SVerticalBox)]]
            +SVerticalBox::Slot().AutoHeight().Padding(0,12)[SNew(STextBlock).Text_Lambda([this]{return FText::FromString(Status);})]
            +SVerticalBox::Slot().AutoHeight()[SNew(SHorizontalBox)
                .Visibility_Lambda([this]{return Lobby?EVisibility::Collapsed:EVisibility::Visible;})
                +SHorizontalBox::Slot().AutoWidth()[Action(TEXT("Back"),[this]{Close(0);})]
                +SHorizontalBox::Slot().AutoWidth()[Action(TEXT("T2  Rehearsal (no credit)"),[this]{Close(2);},Info.HasCompletedMission(1,101))]
                +SHorizontalBox::Slot().AutoWidth()[Action(TEXT("Training / Freeverse"),[this]{Close(1);})]]
            ]]]];
        Draw();
        RegisterActiveTimer(40.f,FWidgetActiveTimerDelegate::CreateSP(this,&SOperations::Heartbeat));
        Post(TEXT("browse"));
    }
};

TSharedRef<SWidget> Create(UGameInstance* Game,TFunction<void(int32)> Close)
{
    return SNew(SOperations,Game,MoveTemp(Close));
}
}
