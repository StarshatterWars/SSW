#include "OrionCasino.h"
#include "../Display/FleetRegister.h"
#include "TimerManager.h"
#include "Components/Border.h"
#include "../Mission/MissionUIStyle.h"
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Components/Button.h"
#include "Components/Image.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/CoreStyle.h"
#include "OrionOfficerQuarters.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Blueprint/UserWidget.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"
#include "UObject/UnrealType.h"

namespace OrionCasino
{
struct FGame
{
    const TCHAR* Title;
    const TCHAR* Data;
    const TCHAR* Clip;
};
const FGame Games[] = {
    {TEXT("Blackjack"), TEXT("BlackJackBlueprint/Versions/Version1/DA_BlackJackVersion1_DataAsset"), TEXT("Blackjack/Player/AS_Player_BJ_Idle")},
    {TEXT("Video Poker"), TEXT("VideoPokerBlueprint/VideoPokerVersions/Version1/DA_VideoPokerVersion1_DataAsset"), TEXT("Slot_Machine/Waiting_Result/AS_Slot_Waiting_Result_Loop")},
    {TEXT("Bingo"), TEXT("BingoBlueprint/BingoVersions/Version1/DA_BingoVersion1_DataAsset"), TEXT("Slot_Machine/Waiting_Result/AS_Slot_Waiting_Result_Loop")},
    {TEXT("Dice Slots"), TEXT("DiceSlotsBlueprint/Versions/Version1/DA_DiceSlotsVersion1_DataAsset"), TEXT("Slot_Machine/Waiting_Result/AS_Slot_Waiting_Result_Loop")},
    {TEXT("Slots"), TEXT("SlotsCreatorBlueprint/SlotsVersions/BarsAndSevens/DA_SlotsBarsAndSevens_DataAsset"), TEXT("Slot_Machine/Waiting_Result/AS_Slot_Waiting_Result_Loop")},
    {TEXT("Ring Poker"), TEXT("RingGamePokerBlueprint/Blueprints/DataAssets/DA_SampleVersionPoker_DataAsset"), TEXT("Blackjack/Player/AS_Player_BJ_Idle")}
};
UObject* Data(int32 Game)
{
    return LoadObject<UObject>(nullptr, *(FString(TEXT("/Game/TeddysPokerClub/"))+Games[Game].Data));
}
UAnimSequence* Clip(int32 Game)
{
    return LoadObject<UAnimSequence>(nullptr, *(FString(TEXT("/Game/Casino_Animation/Animation/"))+Games[Game].Clip));
}
UClass* WidgetType(UObject* Asset)
{
    if (!Asset) return nullptr;
    auto* Field = FindFProperty<FObjectPropertyBase>(Asset->GetClass(), TEXT("WidgetClass"));
    if (!Field) Field = FindFProperty<FObjectPropertyBase>(Asset->GetClass(), TEXT("SlotsWidgetClass"));
    return Field ? Cast<UClass>(Field->GetObjectPropertyValue_InContainer(Asset)) : nullptr;
}
bool Assign(UObject* Object, const TCHAR* Name, UObject* Value)
{
    if (!Object || !Value) return false;
    auto* Field = FindFProperty<FObjectPropertyBase>(Object->GetClass(), Name);
    if (!Field || !Value->IsA(Field->PropertyClass)) return false;
    Field->SetObjectPropertyValue_InContainer(Object, Value);
    return true;
}
class FClose final : public IInputProcessor
{
public:
    TWeakObjectPtr<AOrionCasino> Station;
    virtual void Tick(float, FSlateApplication&, TSharedRef<ICursor>) override {}
    virtual bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& Event) override
    {
        const auto Key = Event.GetKey();
        if (Key != EKeys::Escape && Key != EKeys::Gamepad_FaceButton_Right) return false;
        if (!Event.IsRepeat() && Station.IsValid()) Station->Leave();
        return true;
    }
};
}

AOrionCasino::AOrionCasino()
{
    PrimaryActorTick.bCanEverTick = false;
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Station"));
}

const TCHAR* AOrionCasino::Title() const { return OrionCasino::Games[Game].Title; }

AOrionCasino* AOrionCasino::Target(APlayerController& Controller, FTransform& OutMount)
{
    APawn* Pawn = Controller.GetPawn();
    if (!Pawn || Controller.GetNetMode()!=NM_Standalone) return nullptr;
    FVector Eye;
    FRotator View;
    Controller.GetPlayerViewPoint(Eye,View);
    FHitResult Hit;
    if (!Controller.GetWorld()->LineTraceSingleByChannel(Hit,Eye,Eye+View.Vector()*550.,ECC_Visibility,
        FCollisionQueryParams(SCENE_QUERY_STAT(OrionCasino),false,Pawn)) ||
        FVector::DistSquared(Pawn->GetActorLocation(),Hit.ImpactPoint)>FMath::Square(240.)) return nullptr;
    const auto* Mesh = Cast<UStaticMeshComponent>(Hit.GetComponent());
    const auto* Room = Cast<AOrionOfficerQuarters>(Hit.GetActor());
    if (!Room || !Mesh || !Mesh->GetStaticMesh()) return nullptr;
    const FName Name = Mesh->GetStaticMesh()->GetFName();
    if (Name!=TEXT("SM_ArcadeMachine") && Name!=TEXT("SM_GameTable")) return nullptr;
    OutMount=Mesh->GetComponentTransform();
    if (const auto* Inst=Cast<UInstancedStaticMeshComponent>(Mesh))
        if (!Inst->GetInstanceTransform(Hit.Item,OutMount,true)) return nullptr;
    if (Name==TEXT("SM_GameTable")) return GetMutableDefault<AOrionRingPoker>();
    // The fit script and room instance batch both preserve corridor-to-window order.
    switch (Hit.Item)
    {
    case 0:return GetMutableDefault<AOrionBlackjack>();
    case 1:return GetMutableDefault<AOrionVideoPoker>();
    case 2:return GetMutableDefault<AOrionBingo>();
    case 3:return GetMutableDefault<AOrionDiceSlots>();
    case 4:return GetMutableDefault<AOrionSlots>();
    default:return nullptr;
    }
}

bool AOrionCasino::CheckAssets() const
{
    UObject* Asset = OrionCasino::Data(Game);
    if (!Asset || !OrionCasino::Clip(Game)) return false;
    if (Game==5) return true;
    auto* Type = OrionCasino::WidgetType(Asset);
    return Type && FindFProperty<FIntProperty>(Type,BalanceField) && Type->IsChildOf(UUserWidget::StaticClass()) &&
        FindFProperty<FObjectPropertyBase>(Type,Game==0 ? TEXT("BlackJackDataAsset") : TEXT("DataAsset")) &&
        FindFProperty<FObjectPropertyBase>(Type,TEXT("ArcadeActorRef"));
}

TSharedPtr<SWidget> AOrionCasino::Panel(APlayerController& Controller)
{
    UObject* Asset = OrionCasino::Data(Game);
    UClass* Type = OrionCasino::WidgetType(Asset);
    UClass* Host = LoadClass<AActor>(nullptr,TEXT("/Game/TeddysPokerClub/Blueprints/BP_ArcadeActor.BP_ArcadeActor_C"));
    if (!Type || !Host) return nullptr;
    FActorSpawnParameters Args;
    Args.Owner=this;
    Args.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const FTransform HostTransform(FVector(0.,0.,-100000.));
    Arcade=GetWorld()->SpawnActor<AActor>(Host,HostTransform,Args);
    if (!Arcade) return nullptr;
    Arcade->SetActorHiddenInGame(true);
    Arcade->SetActorEnableCollision(false);
    Arcade->SetActorTickEnabled(false);
    Arcade->DisableInput(&Controller);
    GamePanel=CreateWidget<UUserWidget>(&Controller, Type);
    if (!OrionCasino::Assign(GamePanel,Game==0 ? TEXT("BlackJackDataAsset") : TEXT("DataAsset"),Asset) ||
        !OrionCasino::Assign(GamePanel,TEXT("ArcadeActorRef"),Arcade)) return nullptr;
    auto PanelWidget=GamePanel->TakeWidget();
    ApplyMWRStyle();
    return PanelWidget;
}

void AOrionCasino::ApplyMWRStyle()
{
    if (!GamePanel || !GamePanel->WidgetTree) return;
    GamePanel->WidgetTree->ForEachWidgetAndDescendants([this](UWidget* Widget)
    {
        const FString ID=Widget->GetName();
        if (Game==0 && ID==TEXT("BetSettingsCanvas"))
        {
            Widget->SetRenderTransformPivot(FVector2D(.5f,.5f));
            Widget->SetRenderScale(FVector2D(1.f,1.f));
        }
        if (Game==3 && ID==TEXT("GameCardsCanvas"))
        {
            Widget->SetRenderTransformPivot(FVector2D(.5f,.5f));
            Widget->SetRenderScale(FVector2D(.94f,.82f));
            Widget->SetRenderTranslation(FVector2D(0,-12));
        }
        if (Game==3 && (ID==TEXT("SymbolsPointsCanvas") || ID==TEXT("GameInfoCanvas")))
            Widget->SetRenderOpacity(1.f);
        if (Widget->GetName().Contains(TEXT("LobbyButton")) || Widget->GetName().Contains(TEXT("BuyCoins")))
        {
            Widget->SetVisibility(ESlateVisibility::Collapsed);
            return;
        }
        if (auto* Border=Cast<UBorder>(Widget))
            if (Widget->GetName().Contains(TEXT("Background"))) Border->SetBrushColor(FLinearColor(.04f,.09f,.16f));
        if (auto* Image=Cast<UImage>(Widget))
        {
            auto* Texture=Image->GetBrush().GetResourceObject();
            const FString Name=Texture ? Texture->GetName() : Image->GetName();
            if (ID==TEXT("BetSettingBackground"))
            {
                Image->SetBrush(*FCoreStyle::Get().GetBrush("WhiteBrush"));
                Image->SetColorAndOpacity(FLinearColor(.025f,.067f,.115f,1.f));
                Image->SetRenderOpacity(1.f);
            }
            else if (Name.Contains(TEXT("Logo")) || Name.Contains(TEXT("Title")) ||
                Name.Contains(TEXT("Thumbnail")) || Name.Contains(TEXT("Teddy")) || Name.Contains(TEXT("Terry")))
                Image->SetRenderOpacity(0.f);
            else if (Name.Equals(TEXT("T_Background_Diffuse"),ESearchCase::IgnoreCase) ||
                Name.Contains(TEXT("GameBackground")) || Name.Contains(TEXT("SlotsBackground")) || Name.Contains(TEXT("LobbyBackground")))
            {
                Image->SetBrush(*FCoreStyle::Get().GetBrush("WhiteBrush"));
                Image->SetColorAndOpacity(FLinearColor(.016f,.041f,.074f,1));
            }
        }
        if (auto* Label=Cast<UTextBlock>(Widget))
        {
            const FString Value=Label->GetText().ToString();
            if (Value.Contains(TEXT("Teddy")) || Value.Contains(TEXT("Terry")) || Value.Contains(TEXT("Poker Club")))
                Label->SetText(FText::FromString(TEXT("ALLIANCE MWR")));
            if (Game==3 && (Value.Contains(TEXT("POINTS")) || Value.Contains(TEXT("Balance")) ||
                Value.Contains(TEXT("Profit")) || Value.Contains(TEXT("Bonus")) || ID.Contains(TEXT("MultiplierText"))))
                Label->SetColorAndOpacity(FSlateColor(FLinearColor(.85f,.93f,1.f)));
            if (Label->GetFont().Size>0 && !Value.IsEmpty())
                Label->SetFont(MissionUIStyle::GetLimerickFont(FMath::RoundToInt(Label->GetFont().Size)));
        }
        if (auto* Button=Cast<UButton>(Widget))
        {
            auto Style=Button->GetStyle();
            Style.Normal.TintColor=FSlateColor(FLinearColor(.36f,.62f,.84f));
            Style.Hovered.TintColor=FSlateColor(FLinearColor(.55f,.87f,1));
            Style.Pressed.TintColor=FSlateColor(FLinearColor(.24f,.54f,.75f));
            Button->SetStyle(Style);
        }
    });
}

int32* AOrionCasino::Credits()
{
    if (!GamePanel) return nullptr;
    auto* Field=FindFProperty<FIntProperty>(GamePanel->GetClass(),BalanceField);
    return Field ? Field->ContainerPtrToValuePtr<int32>(GamePanel) : nullptr;
}

void AOrionCasino::Fund(int32 Amount)
{
    if (auto* Value=Credits()) *Value=Amount;
    for (const auto* Key : {TEXT("BalanceTextChild"),TEXT("BalanceAmountTextChild"),TEXT("PlayerBalanceTextChild")})
    {
        auto* Field=FindFProperty<FObjectPropertyBase>(GamePanel->GetClass(),Key);
        if (auto* Text=Field ? Cast<UTextBlock>(Field->GetObjectPropertyValue_InContainer(GamePanel)) : nullptr)
            Text->SetText(FText::AsNumber(Amount));
    }
}

void AOrionCasino::Choose(bool UseWallet)
{
    if (bChosen || !Credits()) return;
    const int64 Funds=UseWallet ? Wallet.Balance() : 2000;
    if (Funds<(Game==5?5:1)) { Status=TEXT("Insufficient credits"); return; }
    bChosen=true;
    bWallet=UseWallet;
    LastCredits=int32(FMath::Min<int64>(Funds,2000));
    Fund(LastCredits);
    CheckBalance();
    GetWorldTimerManager().SetTimer(WalletTimer,this,&AOrionCasino::CheckBalance,.25f,true);
}

bool AOrionCasino::Settle()
{
    if (!bWallet) return true;
    const auto* Value=Credits();
    if (!Value || *Value<0) return false;
    if (*Value==LastCredits) return true;
    const int64 Delta=int64(*Value)-LastCredits;
    if (!Wallet.Post(Delta)) return false;
    LastCredits=*Value;
    return true;
}

void AOrionCasino::CheckBalance()
{
    if (!bChosen) return;
    const bool Ok=Settle();
    if (GamePanel) GamePanel->SetIsEnabled(Ok);
    Status=Ok ? FString::Printf(TEXT("%s   %d CR"),bWallet?TEXT("TABLE"):TEXT("PRACTICE"),Credits()?*Credits():0)
              : TEXT("Wallet save failed. Retrying");
}

bool AOrionCasino::Open(APlayerController& Controller)
{
    auto* Local=Controller.GetLocalPlayer();
    if (bPlaying || !Local || !Local->ViewportClient || GetNetMode()!=NM_Standalone || !CheckAssets()) return false;
    bCursor=Controller.bShowMouseCursor;
    Player=&Controller;
    auto Content=Panel(Controller);
    if (!Content) { Restore(); return false; }
    bPlaying=true;
    const bool HasWallet=Wallet.Bind(GetWorld(),FName(Title()));
    if (!HasWallet) Choose(false);
    else Status=FString::Printf(TEXT("Wallet   %lld CR"),Wallet.Balance());
    Overlay=SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(FLinearColor(.018f,.049f,.087f,1)).Padding(8)
        [SNew(SVerticalBox)
        +SVerticalBox::Slot().AutoHeight().Padding(12,4,12,10)
        [SNew(SHorizontalBox)
        +SHorizontalBox::Slot().VAlign(VAlign_Center)
        [SNew(STextBlock).Font(MissionUIStyle::GetSerpentineFont(18)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
            .ColorAndOpacity(FLinearColor(.69f,.88f,1))
            .Text(FText::FromString(FString::Printf(TEXT("MWR     /     %s     /     %s"),*FleetRegister::CarrierPanel().Label,Title())))]
        +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8,0)
        [SNew(STextBlock).Text_Lambda([this](){return FText::FromString(Status);})]
        +SHorizontalBox::Slot().AutoWidth()
        [SNew(SButton).Text(INVTEXT("Use wallet"))
            .ToolTipText(INVTEXT("Use up to 2,000 credits at the table. Bets and payouts update your pilot wallet."))
            .Visibility_Lambda([this]{return bChosen?EVisibility::Collapsed:EVisibility::Visible;})
            .OnClicked_Lambda([this]{Choose(true);return FReply::Handled();})]
        +SHorizontalBox::Slot().AutoWidth().Padding(6,0)
        [SNew(SButton).Text(INVTEXT("Practice"))
            .Visibility_Lambda([this]{return bChosen?EVisibility::Collapsed:EVisibility::Visible;})
            .OnClicked_Lambda([this]{Choose(false);return FReply::Handled();})]
        +SHorizontalBox::Slot().AutoWidth()
        [SNew(SButton).Text(FText::FromString(TEXT("[ESC]   LEAVE")))
        .OnClicked_Lambda([Weak=TWeakObjectPtr<AOrionCasino>(this)]()
            { if (Weak.IsValid()) Weak->Leave(); return FReply::Handled(); })]]
        +SVerticalBox::Slot().FillHeight(1)
        [SNew(SBorder).Padding(0).BorderImage(FCoreStyle::Get().GetBrush("NoBorder"))
            .IsEnabled_Lambda([this]{return bChosen;})[Content.ToSharedRef()]]];
    Local->ViewportClient->AddViewportWidgetContent(Overlay.ToSharedRef(),1200);
    auto Keys=MakeShared<OrionCasino::FClose>();
    Keys->Station=this;
    ExitKeys=Keys;
    FSlateApplication::Get().RegisterInputPreProcessor(Keys,0);
    Controller.SetInputMode(FInputModeUIOnly());
    Controller.bShowMouseCursor=true;
    if (auto* Character=Cast<ACharacter>(Controller.GetPawn()))
    {
        auto* Mesh=Character->GetMesh();
        if (Mesh && Mesh->GetAnimClass() && Mesh->GetSkeletalMeshAsset())
        {
            Body=Mesh;
            PreviousClass=Mesh->GetAnimClass();
            Mesh->PlayAnimation(OrionCasino::Clip(Game),true);
        }
    }
    return true;
}

void AOrionCasino::Restore()
{
    GetWorldTimerManager().ClearTimer(WalletTimer);
    if (!Settle()) UE_LOG(LogTemp,Error,TEXT("MWR failed final settlement for %s"),Title());
    bWallet=false;
    if (ExitKeys && FSlateApplication::IsInitialized())
        FSlateApplication::Get().UnregisterInputPreProcessor(ExitKeys);
    ExitKeys.Reset();
    if (Body.IsValid() && PreviousClass.IsValid())
        Body->SetAnimInstanceClass(PreviousClass.Get());
    Body.Reset();
    if (Player.IsValid() && bPlaying)
    {
        auto* Local=Player->GetLocalPlayer();
        if (Local && Local->ViewportClient && Overlay)
            Local->ViewportClient->RemoveViewportWidgetContent(Overlay.ToSharedRef());
        Player->SetInputMode(FInputModeGameOnly());
        Player->bShowMouseCursor=bCursor;
    }
    Overlay.Reset();
    if (IsValid(Arcade)) Arcade->Destroy();
    Arcade=nullptr;
    GamePanel=nullptr;
    Player.Reset();
    bPlaying=false;
}

void AOrionCasino::Leave() { if (Settle()) { Restore(); Destroy(); } else CheckBalance(); }
void AOrionCasino::EndPlay(const EEndPlayReason::Type Reason) { Restore(); Super::EndPlay(Reason); }
