#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "../Actors/OrionCasino.h"
#include "../Actors/NPCTongitsActor.h"
#include "../Game/OrionTongits.h"
#include "../AIAgent/TransactionAI.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionCasinoTest, "Starshatter.Orion.Casino",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionCasinoTest::RunTest(const FString&)
{
    const AOrionCasino* Games[]={GetDefault<AOrionBlackjack>(),GetDefault<AOrionVideoPoker>(),GetDefault<AOrionBingo>(),
        GetDefault<AOrionDiceSlots>(),GetDefault<AOrionSlots>(),GetDefault<AOrionRingPoker>()};
    for (auto* Station : Games) TestTrue(Station->Title(),Station->CheckAssets());
    TestTrue(TEXT("Flush beats straight"), AOrionRingPoker::HandValue({0,2,6,7,10})>AOrionRingPoker::HandValue({0,1,2,3,17}));
    TestTrue(TEXT("Wheel is below six high"), AOrionRingPoker::HandValue({12,0,1,2,16})<AOrionRingPoker::HandValue({0,1,2,3,17}));
    TestTrue(TEXT("Best full house"), AOrionRingPoker::HandValue({1,14,27,2,15,28,9})>AOrionRingPoker::HandValue({1,14,27,2,15}));
    FEconomyState Ledger;
    Ledger.Wallets.Add(FEconomyLedger::Pilot(),25);
    for (auto* Station : Games)
    {
        const FName GameName(Station->Title());
        const auto Bet=FGuid::NewGuid(),Pay=FGuid::NewGuid();
        const int64 Start=TransactionAI::Balance(Ledger);
        auto Save=[](){return true;};
        TestFalse(TEXT("No overdraft"),FOrionMWRWallet::Apply(Ledger,GameName,-Start-1,FGuid::NewGuid(),Save));
        TestTrue(TEXT("Debit"),FOrionMWRWallet::Apply(Ledger,GameName,-5,Bet,Save));
        TestTrue(TEXT("Debit replay"),FOrionMWRWallet::Apply(Ledger,GameName,-5,Bet,Save));
        TestFalse(TEXT("Failed save"),FOrionMWRWallet::Apply(Ledger,GameName,15,Pay,[](){return false;}));
        TestEqual(TEXT("Rolled back"),TransactionAI::Balance(Ledger),Start-5);
        TestTrue(TEXT("Payout"),FOrionMWRWallet::Apply(Ledger,GameName,15,Pay,Save));
        TestTrue(TEXT("Payout replay"),FOrionMWRWallet::Apply(Ledger,GameName,15,Pay,Save));
        TestEqual(TEXT("Only one payout"),TransactionAI::Balance(Ledger),Start+10);
    }
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false);
    auto* First=World->SpawnActor<ANPCTongitsActor>();
    auto* Second=World->SpawnActor<ANPCTongitsActor>();
    TestFalse(TEXT("Cannot claim human seat"),First->Join(0));
    TestTrue(TEXT("Two local seats"),First->Join(1) && Second->Join(2));
    FRandomStream Random(191);
    for (int32 Round=0; Round<24; ++Round)
    {
        FOrionTongits Game;
        Game.Deal(Random);
        using EPhase=FOrionTongits::EPhase;
        for (int32 Step=0; Step<120 && Game.Phase!=EPhase::Finished; ++Step)
        {
            if (Game.Seat==0)
            {
                TestFalse(TEXT("Crew cannot take human turn"),First->TakeTurn(Game));
                if (Game.Phase==EPhase::Challenge) Game.AnswerDraw(false);
                else
                {
                    if (Game.Phase==EPhase::Draw) Game.DrawStock();
                    Game.Discard(Game.Hands[0].Last());
                }
            }
            else if (!TestTrue(TEXT("Crew moves"),(Game.Seat==1?First:Second)->TakeTurn(Game))) break;
        }
        TestTrue(TEXT("Hand resolved"), Game.Phase==EPhase::Finished);
    }
    FOrionTongits T;
    T.Deal(Random);
    T.Seat=0;
    T.Hands[0]={0,13,26,39,1,2,3};
    TestTrue(TEXT("Secret opening"),T.Secret(TArray<uint8>{0,13,26,39}));
    TestTrue(TEXT("No final discard required"),T.CallTongits());
    TestEqual(TEXT("Aces, secret, sunog and Tongits"),T.Net[0],20);
    TestEqual(TEXT("First hand pot"),T.SidePot,6);
    T.Deal(Random);
    TestEqual(TEXT("Winner deals"),T.Seat,0);
    T.Hands[0]={3,4,5};
    TestTrue(TEXT("Second consecutive win"),T.CallTongits());
    TestEqual(TEXT("Two-win pot collected"),T.SidePot,0);
    TestEqual(TEXT("Winner net with pot"),T.Net[0],18);
    T.Deal(Random);
    for (int32 I=0; I<3; ++I)
    {
        T.Seat=I;
        T.Hands[I]={uint8(1+13*I),uint8(2+13*I),uint8(3+13*I),uint8(8+13*I)};
        TestTrue(TEXT("Open"),T.Meld(TArray<uint8>{uint8(1+13*I),uint8(2+13*I),uint8(3+13*I)}));
    }
    T.Seat=0;
    T.Phase=FOrionTongits::EPhase::Draw;
    TestTrue(TEXT("Draw with challengers"),T.CallDraw() && T.AnswerDraw(true) && T.AnswerDraw(true));
    TestEqual(TEXT("First challenger wins tie"),T.Winner,1);
    TestEqual(TEXT("Contested draw base"),T.Net[1],4);
    World->DestroyWorld(false);
    return true;
}
#endif

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "UnrealClient.h"
#include "../Actors/OrionLaunchBayComponent.h"
#include "../Actors/OrionOfficerQuarters.h"
#include "Engine/StaticMesh.h"
#include "Engine/PointLight.h"
#include "Components/PointLightComponent.h"
#include "Camera/CameraActor.h"
#include "GameFramework/DefaultPawn.h"
#include "../Actors/PinballMachineActor.h"
#include "../Game/OrionTongitsPanel.h"
#include "Engine/GameViewportClient.h"
#include "TimerManager.h"

// Use in an isolated -game Entry world with a local controller.
static FAutoConsoleCommandWithWorld OrionMWRReview(TEXT("Orion.MWRReview"),
    TEXT("Open, capture and close each single-player MWR panel in Entry."),
    FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
    {
        if (!World || !World->IsGameWorld() || !World->GetMapName().EndsWith(TEXT("Entry"))) return;
        struct FReview
        {
            FTimerHandle Timer;
            TWeakObjectPtr<AOrionCasino> Station;
            TSharedPtr<SWidget> Cards;
            TWeakObjectPtr<APinballMachineActor> Pinball;
            int32 Phase=0;
        };
        auto State=MakeShared<FReview>();
        World->GetTimerManager().SetTimer(State->Timer,FTimerDelegate::CreateWeakLambda(World,[World,State]()
        {
            auto* PC=World->GetFirstPlayerController();
            UClass* Classes[]={AOrionBlackjack::StaticClass(),AOrionVideoPoker::StaticClass(),AOrionBingo::StaticClass(),
                AOrionDiceSlots::StaticClass(),AOrionSlots::StaticClass(),AOrionRingPoker::StaticClass()};
            const int32 N=State->Phase/3;
            if (!PC || N>UE_ARRAY_COUNT(Classes)+5)
            {
                World->GetTimerManager().ClearTimer(State->Timer);
                UE_LOG(LogTemp,Display,TEXT("MWR review complete %d"),N);
                if (PC) PC->ConsoleCommand(TEXT("quit"));
                return;
            }
            switch(State->Phase++%3)
            {
            case 0: {
                if (N>=9)
                {
                    if (N==9)
                    {
                        if (!PC->GetPawn()) PC->Possess(World->SpawnActor<ADefaultPawn>());
                        if (APawn* Pawn=PC->GetPawn()) Pawn->SetActorLocation(FVector(0,0,100));
                        auto* Section=LoadObject<UOrionRoomSection>(nullptr,TEXT("/Game/Models/Orion/LaunchBay/InteriorSections/DA_OrionRooms_P9_P1_P7"));
                        if (Section) for (const auto& Room:Section->Rooms)
                        {
                            if (!Room.Furnishings.ContainsByPredicate([](const FOrionQuarterProp& Prop)
                                {return Prop.Mesh && Prop.Mesh->GetFName()==TEXT("SM_GameTable");})) continue;
                            auto* Review=World->SpawnActorDeferred<AOrionOfficerQuarters>(Room.RoomClass,FTransform::Identity,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
                            if (Review)
                            {
                                Review->Furnishings=Room.Furnishings;
                                Review->FinishSpawning(FTransform::Identity);
                            }
                            break;
                        }
                    }
                    const FVector Eye=N==10 ? FVector(-1070,260,167) : FVector(1075,12,151);
                    const FVector Aim=N==10 ? FVector(-1330,480,111) : FVector(1090,354,95);
                    if (auto* Light=World->SpawnActor<APointLight>(Eye+FVector(0,0,100),FRotator::ZeroRotator))
                    {
                        auto* Bulb=CastChecked<UPointLightComponent>(Light->GetLightComponent());
                        Bulb->SetMobility(EComponentMobility::Movable);
                        Bulb->SetIntensity(3200.f);
                    }
                    if (auto* Camera=World->SpawnActor<ACameraActor>(Eye,(Aim-Eye).Rotation())) PC->SetViewTarget(Camera);
                    break;
                }
                if (N==8)
                {
                    State->Pinball=World->SpawnActor<APinballMachineActor>();
                    if (State->Pinball.IsValid()) State->Pinball->Open(PC);
                    break;
                }
                if (N==6 || N==7)
                {
                    State->Cards=N==6 ? MakeOrionTongitsPanel(FSimpleDelegate()) : MakeOrionMWRHandbook(FSimpleDelegate());
                    World->GetGameViewport()->AddViewportWidgetContent(State->Cards.ToSharedRef(),1200);
                    UE_LOG(LogTemp,Display,TEXT("MWR panel 6 open 1"));
                    break;
                }
                State->Station=World->SpawnActor<AOrionCasino>(Classes[N]);
                const bool bOpened=State->Station.IsValid() && State->Station->Open(*PC);
                UE_LOG(LogTemp,Warning,TEXT("MWR panel %d open %d"),N,bOpened);
                break;
            } case 1:
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/FString::Printf(TEXT("MWR%d.png"),N)),true,false);
                break;
            default:
                if (N==8 && State->Pinball.IsValid()) State->Pinball->Close();
                if (State->Cards)
                {
                    World->GetGameViewport()->RemoveViewportWidgetContent(State->Cards.ToSharedRef());
                    State->Cards.Reset();
                }
                if (State->Station.IsValid()) State->Station->Leave();
                break;
            }
        }),1.5f,true);
    }));
#endif
