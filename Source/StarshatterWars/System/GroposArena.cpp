#include "GroposArena.h"
#include "Engine/Canvas.h"
#include "GameFramework/PlayerState.h"
#include "Net/UnrealNetwork.h"
#include "SSWSessionSubsystem.h"
#include "TimerManager.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace Gropos
{
    // Tactical display coordinates. Positive Y runs toward the lower lane.
    constexpr double Lanes[] = {160., 300., 440.};
    constexpr double Width = 1000., Height = 600.;
    FVector2D Base(uint8 Team) { return {Team ? 930. : 70., 300.}; }
    double Scale(double W, double H) { return FMath::Min(W/Width, H/Height); }
    FVector2D Origin(double W, double H) { return (FVector2D(W,H)-FVector2D(Width,Height)*Scale(W,H))*.5; }
    FGroposUnit& Add(TArray<FGroposUnit>& Units, EGroposKind Kind, uint8 Team, FVector2D Point)
    {
        auto& Unit = Units.AddDefaulted_GetRef();
        Unit.Kind = Kind;
        Unit.Team = Team;
        Unit.Goal = Unit.Position = Point;
        Unit.Health = Unit.Maximum();
        return Unit;
    }
}

int32 FGroposUnit::Maximum() const
{
    switch (Kind)
    {
    case EGroposKind::Core: return 850;
    case EGroposKind::Relay: return 400;
    case EGroposKind::Drone: return 45;
    default: return 150;
    }
}

void AGroposState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGroposState, Units);
    DOREPLIFETIME(AGroposState, Winner);
}

AGroposArena::AGroposArena()
{
    bStartPlayersAsSpectators = true;
    DefaultPawnClass = nullptr;
    GameStateClass = AGroposState::StaticClass();
    PlayerControllerClass = AGroposController::StaticClass();
    HUDClass = AGroposHUD::StaticClass();
}

void AGroposArena::PostLogin(APlayerController* NewPlayer)
{
    Super::PostLogin(NewPlayer);
    auto& State = *GetGameState<AGroposState>();
    int32 Balance = 0;
    for (const auto& U : State.Units)
        if (U.Kind == EGroposKind::Marine) Balance += U.Team ? -1 : 1;
    const uint8 Team = Balance > 0 ? 1 : 0;
    auto& Marine = Gropos::Add(State.Units, EGroposKind::Marine, Team, Gropos::Base(Team));
    Marine.Pilot = NewPlayer->PlayerState->GetPlayerId();
}

void AGroposArena::Logout(AController* Exiting)
{
    if (auto* State = GetGameState<AGroposState>(); State && Exiting && Exiting->PlayerState)
        State->Units.RemoveAll([Id=Exiting->PlayerState->GetPlayerId()](const FGroposUnit& U)
            { return U.Kind == EGroposKind::Marine && U.Pilot == Id; });
    Super::Logout(Exiting);
}

void AGroposArena::BeginPlay()
{
    Super::BeginPlay();
    auto& State = *GetGameState<AGroposState>();
    for (uint8 Team = 0; Team < 2; ++Team)
    {
        Gropos::Add(State.Units, EGroposKind::Core, Team, Gropos::Base(Team));
        for (double Y : Gropos::Lanes)
            Gropos::Add(State.Units, EGroposKind::Relay, Team, {Team ? 760. : 240., Y});
    }
    GetWorldTimerManager().SetTimer(StepTimer, this, &AGroposArena::Step, .1f, true);
}

static void AdvanceGropos(TArray<FGroposUnit>& Units, int32& StepNumber, int32& Winner)
{
    if (StepNumber++ % 100 == 0 && Units.Num() <= 58)
        for (uint8 Team = 0; Team < 2; ++Team)
            for (double Y : Gropos::Lanes)
                Gropos::Add(Units, EGroposKind::Drone, Team, {Team ? 870. : 130., Y}).Goal = {Team ? 240. : 760., Y};

    int32 Relays[2]{};
    for (auto& U : Units)
        if (U.Kind == EGroposKind::Relay && U.Health > 0) ++Relays[U.Team];

    // Apply fire simultaneously so iteration order cannot decide a firefight.
    TArray<int32, TInlineAllocator<80>> Damage;
    Damage.Init(0, Units.Num());
    for (auto& U : Units)
    {
        const bool Marine = U.Kind == EGroposKind::Marine;
        if (U.Health <= 0)
        {
            if (Marine && --U.Respawn <= 0)
            {
                U.Health = U.Maximum();
                U.Position = U.Goal = Gropos::Base(U.Team);
            }
            continue;
        }
        if (U.Kind == EGroposKind::Core) continue;
        if (U.Cooldown > 0) --U.Cooldown;
        const bool Drone = U.Kind == EGroposKind::Drone;
        double Best = FMath::Square(Drone ? 66. : Marine ? 112. : 125.);
        int32 Target = INDEX_NONE;
        for (int32 I = 0; I < Units.Num(); ++I)
        {
            const auto& V = Units[I];
            if (V.Team == U.Team || V.Health <= 0 || (V.Kind == EGroposKind::Core && Relays[V.Team] == 3)) continue;
            const double D = (V.Position-U.Position).SizeSquared();
            if (D < Best) { Best = D; Target = I; }
        }
        if (Target != INDEX_NONE && !U.Cooldown)
        {
            Damage[Target] += Marine ? 16 : Drone ? 7 : 12;
            U.Cooldown = Marine ? 4 : 7;
        }
        if (Marine || (Drone && Target == INDEX_NONE))
        {
            if (Drone && U.Position.Equals(U.Goal,1.)) U.Goal = Gropos::Base(1-U.Team);
            const auto Delta = U.Goal-U.Position;
            U.Position += Delta.GetSafeNormal()*FMath::Min(Delta.Size(), Marine ? 9. : 4.);
        }
    }
    for (int32 I = 0; I < Units.Num(); ++I)
    {
        auto& U = Units[I];
        if (U.Health <= 0 || (U.Health -= Damage[I]) > 0) continue;
        U.Health = 0;
        U.Respawn = 60;
        if (U.Kind == EGroposKind::Core)
            Winner = Winner == INDEX_NONE ? 1-U.Team : 2;
    }
    Units.RemoveAll([](const FGroposUnit& U){return U.Kind == EGroposKind::Drone && !U.Health;});
}

void AGroposArena::Step()
{
    auto& State = *GetGameState<AGroposState>();
    if (State.PlayerArray.Num() < 2) return;
    AdvanceGropos(State.Units, StepNumber, State.Winner);
    if (State.Winner != INDEX_NONE) GetWorldTimerManager().ClearTimer(StepTimer);
}

void AGroposController::BeginPlay()
{
    Super::BeginPlay();
    if (IsLocalController())
    {
        SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false));
        bShowMouseCursor = true;
    }
}

void AGroposController::PlayerTick(float DeltaSeconds)
{
    Super::PlayerTick(DeltaSeconds);
    if (!IsLocalController()) return;
    if (WasInputKeyJustPressed(EKeys::Escape))
    {
        if (auto* Sessions = GetGameInstance()->GetSubsystem<USSWSessionSubsystem>())
            Sessions->LeaveSession();
        return;
    }
    float X,Y;
    if (!WasInputKeyJustPressed(EKeys::LeftMouseButton) || !GetMousePosition(X,Y)) return;
    int32 W,H;
    GetViewportSize(W,H);
    if (W > 0 && H > 0) MoveMarine((FVector2D(X,Y)-Gropos::Origin(W,H))/Gropos::Scale(W,H));
}

void AGroposController::MoveMarine_Implementation(FVector2D Point)
{
    auto* State = GetWorld()->GetGameState<AGroposState>();
    if (!State || !PlayerState || Point.ContainsNaN() || State->Winner != INDEX_NONE ||
        Point.X < 30 || Point.X > 970 || Point.Y < 85 || Point.Y > 515) return;
    for (auto& U : State->Units)
        if (U.Kind == EGroposKind::Marine && U.Pilot == PlayerState->GetPlayerId() && U.Health > 0)
            U.Goal = Point;
}

void AGroposHUD::DrawHUD()
{
    Super::DrawHUD();
    const auto* State = GetWorld()->GetGameState<AGroposState>();
    if (!Canvas || !State || !PlayerOwner || !PlayerOwner->PlayerState) return;
    const float S = Gropos::Scale(Canvas->SizeX, Canvas->SizeY);
    const auto O = Gropos::Origin(Canvas->SizeX, Canvas->SizeY);
    const FLinearColor Ice(.16f,.72f,1.f), Ember(1.f,.23f,.08f), Muted(.39f,.56f,.68f);
    DrawRect(FLinearColor(.004f,.012f,.024f),0,0,Canvas->SizeX,Canvas->SizeY);
    auto Text = [&](const FString& Line, double X, double Y, FLinearColor Color, float Size)
    {
        DrawText(Line,Color,O.X+S*X,O.Y+S*Y,nullptr,Size*S);
    };
    Text(TEXT("GROPOS    /    RELAY SIEGE"),32,22,Ice,1.6f);
    Text(TEXT("JANEK     //     LAN"),824,27,Muted,1.f);
    for (int32 I=0; I<=20; ++I)
        DrawLine(O.X+(30+47*I)*S,O.Y+85*S,O.X+(30+47*I)*S,O.Y+515*S,FLinearColor(.013f,.035f,.06f),S);
    for (double Y : Gropos::Lanes)
    {
        DrawRect(FLinearColor(.014f,.048f,.078f),O.X+130*S,O.Y+(Y-25)*S,740*S,50*S);
        for (double X : {70.,930.})
            DrawLine(O.X+X*S,O.Y+300*S,O.X+(X<500?240:760)*S,O.Y+Y*S,FLinearColor(.04f,.1f,.16f),2*S);
    }
    FString Status = State->PlayerArray.Num()<2 ? TEXT("Waiting for another marine") : TEXT("Break one enemy relay, then destroy their core");
    for (const auto& U : State->Units)
    {
        const bool Mine = U.Kind == EGroposKind::Marine && U.Pilot == PlayerOwner->PlayerState->GetPlayerId();
        if (U.Health <= 0)
        {
            if (Mine) Status = TEXT("Redeploying...");
            continue;
        }
        const float X = O.X+U.Position.X*S, Y = O.Y+U.Position.Y*S;
        const float R = S*(U.Kind==EGroposKind::Core ? 21 : U.Kind==EGroposKind::Relay ? 14 : U.Kind==EGroposKind::Marine ? 9 : 5);
        const auto Tint = U.Team ? Ember : Ice;
        if (Mine) DrawRect(FLinearColor::White,X-R-3*S,Y-R-3*S,2*R+6*S,2*R+6*S);
        DrawRect(Tint,X-R,Y-R,2*R,2*R);
        DrawRect(FLinearColor::Black,X-R,Y-R-8*S,2*R,3*S);
        DrawRect(Tint,X-R,Y-R-8*S,2*R*U.Health/U.Maximum(),3*S);
        if (Mine) Text(TEXT("YOU"),U.Position.X-11,U.Position.Y+14,FLinearColor::White,.85f);
        if (U.Kind==EGroposKind::Core) Text(TEXT("CORE"),U.Position.X-16,328,Tint,1.f);
    }
    if (State->Winner != INDEX_NONE)
        Status = State->Winner==2 ? TEXT("Draw") : State->Winner ? TEXT("Orange team wins") : TEXT("Blue team wins");
    Text(Status,32,532,FLinearColor::White,1.15f);
    Text(TEXT("Click to move    /    Automatic fire in range    /    Escort your drones    /    Esc to leave"),32,563,Muted,.95f);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroposSiegeTest, "Starshatter.Phase8.Gropos.RelaySiege",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGroposSiegeTest::RunTest(const FString&)
{
    TArray<FGroposUnit> Units;
    int32 TickIndex = 0, Winner = INDEX_NONE;
    Gropos::Add(Units, EGroposKind::Core, 1, Gropos::Base(1)).Health = 10;
    for (double Y : Gropos::Lanes) Gropos::Add(Units, EGroposKind::Relay, 1, {760.,Y});
    Gropos::Add(Units, EGroposKind::Marine, 0, {925.,300.});
    AdvanceGropos(Units, TickIndex, Winner);
    TestEqual(TEXT("Three drones per side"), Units.Num(), 11);
    TestEqual(TEXT("Intact relays protect core"), Units[0].Health, 10);
    TestEqual(TEXT("Marine fired at the defending drone"), Units[9].Health, 45 - 16);
    Units[1].Health = 0;
    for (int32 I = 0; I < 3; ++I) AdvanceGropos(Units, TickIndex, Winner);
    TestEqual(TEXT("No extra shot during cooldown"), Units[0].Health, 10);
    AdvanceGropos(Units, TickIndex, Winner);
    TestEqual(TEXT("Exposed core destroyed on next shot"), Winner, 0);
    Units.Reset();
    Winner = INDEX_NONE;
    Gropos::Add(Units, EGroposKind::Marine, 0, {500.,300.}).Health = 1;
    Gropos::Add(Units, EGroposKind::Marine, 1, {510.,300.}).Health = 1;
    AdvanceGropos(Units, TickIndex, Winner);
    TestTrue(TEXT("Fire resolves simultaneously"), Units[0].Health == 0 && Units[1].Health == 0);
    for (int32 I=0; I<60; ++I) AdvanceGropos(Units, TickIndex, Winner);
    TestTrue(TEXT("Redeploy at home core"), Units[0].Health == Units[0].Maximum() && Units[0].Position == Gropos::Base(0));
    return true;
}
#endif
