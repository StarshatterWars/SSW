#include "OrionDeckGuide.h"
#include "OrionLaunchBayComponent.h"
#include "OrionShipActor.h"
#include "OrionMovingWalkway.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"
#include "Styling/CoreStyle.h"
#include "TimerManager.h"

namespace OrionGuide
{
constexpr double Floors[] = {17360,16560,14410,10900,7200,5100,3800,2825,1830,185.825,-234.175,-654.175,-2034.175,-5500};
constexpr int32 Rows = 16;
FVector2D Project(FVector2D P) { return FVector2D(501 + P.X*.47, 350 + P.Y*.47); }
}

class SOrionDirectory final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SOrionDirectory) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&, UOrionDeckGuide* In)
    {
        Guide = In;
        Deck = In->DeckAt(In->LocalFeet());
    }
    virtual bool SupportsKeyboardFocus() const override { return true; }
    FVector2D ComputeDesiredSize(float) const override { return FVector2D(1340,720); }
    FReply OnKeyDown(const FGeometry&, const FKeyEvent& E) override
    {
        if (!Guide.IsValid()) return FReply::Unhandled();
        if (E.GetKey()==EKeys::Escape || E.GetKey()==EKeys::M) Guide->CloseMap();
        else if (E.GetKey()==EKeys::BackSpace) Guide->Cancel();
        else if (E.GetKey()==EKeys::Left || E.GetKey()==EKeys::Right)
            SetDeck(Deck+(E.GetKey()==EKeys::Left?-1:1));
        return FReply::Handled();
    }
    void SetDeck(int32 D)
    {
        Deck = FMath::Clamp(D,1,14);
        First = 0;
        Invalidate(EInvalidateWidgetReason::Paint);
    }
    FReply OnMouseWheel(const FGeometry&,const FPointerEvent& E) override
    {
        if (Guide.IsValid())
        {
            const int32 Max = FMath::Max(0, Guide->Plans[Deck-1].Rooms.Num()-OrionGuide::Rows);
            First=FMath::Clamp(First-FMath::RoundToInt(E.GetWheelDelta()*3.f),0,Max);
            Invalidate(EInvalidateWidgetReason::Paint);
        }
        return FReply::Handled();
    }
    FReply OnMouseButtonDown(const FGeometry& G,const FPointerEvent& E) override
    {
        if (!Guide.IsValid()) return FReply::Unhandled();
        const FVector2D P=(FVector2D(G.AbsoluteToLocal(E.GetScreenSpacePosition()))-Offset)/Scale;
        const auto& Rooms=Guide->Plans[Deck-1].Rooms;
        if (P.Y>=72 && P.Y<120 && P.X>=30 && P.X<1290)
            SetDeck(1+int32((P.X-30)/90));
        else if (P.Y>=650 && P.Y<708 && P.X>1010)
            Guide->Cancel();
        else if (P.Y>=650 && P.Y<708 && P.X<235)
            Guide->CloseMap();
        else if (P.X>=1000 && P.X<1330 && P.Y>=155 && P.Y<635)
        {
            const int32 I=First+int32((P.Y-155)/30);
            if (Rooms.IsValidIndex(I)) Guide->Start(Rooms[I]);
        }
        else
        {
            double Best=15.;
            int32 Pick=INDEX_NONE;
            for (int32 I=0;I<Rooms.Num();++I)
            {
                const double Distance=(P-OrionGuide::Project(Rooms[I].Point)).Size();
                if (Distance<Best) { Best=Distance; Pick=I; }
            }
            if (Pick!=INDEX_NONE) Guide->Start(Rooms[Pick]);
        }
        return FReply::Handled();
    }
    int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,
        int32 L,const FWidgetStyle&,bool) const override
    {
        if (!Guide.IsValid()) return L;
        const FVector2D Size=G.GetLocalSize();
        Scale=FMath::Max(.01,FMath::Min(Size.X/1340.,Size.Y/720.));
        Offset=(Size-ComputeDesiredSize(1)*Scale)*.5;
        const auto At=[&](double X,double Y,double W,double H)
        {
            return G.ToPaintGeometry(FVector2f(W,H),FSlateLayoutTransform(float(Scale),FVector2f(Offset+FVector2D(X,Y)*Scale)));
        };
        const FLinearColor Ink(.61f,.82f,1.f), Gold(1.f,.66f,.14f), Cyan(.02f,1.f,.94f);
        const auto Box=[&](double X,double Y,double W,double H,FLinearColor C,int32 Z=0)
        {
            FSlateDrawElement::MakeBox(Out,L+Z,At(X,Y,W,H),FCoreStyle::Get().GetBrush("WhiteBrush"),ESlateDrawEffect::None,C);
        };
        const auto Text=[&](double X,double Y,FString S,int32 Points,FLinearColor C)
        {
            FSlateDrawElement::MakeText(Out,L+4,At(X,Y,900,40),S,FCoreStyle::GetDefaultFontStyle("Bold",Points),ESlateDrawEffect::None,C);
        };
        Box(0,0,1340,720,FLinearColor(.009f,.021f,.046f,.98f));
        Text(30,18,TEXT("TCS CV6 ORION     /     DECK DIRECTORY"),20,Ink);
        for (int32 I=1;I<=14;++I)
        {
            Box(30+(I-1)*90,72,86,46,I==Deck?FLinearColor(.05f,.28f,.45f):FLinearColor(.025f,.069f,.12f));
            Text(55+(I-1)*90,80,FString::Printf(TEXT("%02d"),I),16,I==Deck?Gold:Ink);
        }
        const auto& Plan=Guide->Plans[Deck-1];
        for (auto& Line:Plan.Hull)
        {
            TArray<FVector2f> V;
            for (const auto& P:Line) V.Emplace(OrionGuide::Project(P));
            if (V.Num()>1) FSlateDrawElement::MakeLines(Out,L+1,At(0,0,1340,720),V,ESlateDrawEffect::None,Ink,true,1.6f);
        }
        const FVector Feet=Guide->LocalFeet();
        Text(32,146,TEXT("AFT"),12,Ink);
        Text(861,146,TEXT("FORWARD"),12,Ink);
        Text(450,146,TEXT("PORT"),12,Ink);
        Text(434,555,TEXT("STARBOARD"),12,Ink);
        for (int32 I=0;I<Plan.Rooms.Num();++I)
        {
            const auto& R=Plan.Rooms[I];
            const auto P=OrionGuide::Project(R.Point);
            const bool bChosen=Guide->Goal && Guide->Goal->Deck==Deck && Guide->Goal->Label==R.Label;
            Box(P.X-3,P.Y-3,6,6,bChosen?Cyan:Gold,2);
            if (I>=First && I<First+OrionGuide::Rows)
            {
                Box(1000,155+(I-First)*30,322,28,FLinearColor(.035f,.07f,.12f));
                Text(1008,159+(I-First)*30,R.Label.Left(37),11,bChosen?Cyan:Ink);
            }
        }
        if (Guide->DeckAt(Feet)==Deck)
        {
            const auto P=OrionGuide::Project(FVector2D(Feet)/100.);
            Box(P.X-5,P.Y-5,10,10,Cyan,3);
            Text(P.X+7,P.Y-25,TEXT("YOU"),12,Cyan);
        }
        Text(1005,125,FString::Printf(TEXT("DESTINATIONS   %d / %d"),First+1,Plan.Rooms.Num()),12,Gold);
        Text(30,594,TEXT("Select a gold marker or scroll the room list. Follow the illuminated arrows."),14,Ink);
        Text(30,668,TEXT("ESC   CLOSE"),14,Ink);
        Text(240,668,Guide->Goal ? FString::Printf(TEXT("D%02d   %s"),Guide->Goal->Deck,*Guide->Goal->Label) : TEXT("M   DECK MAP"),14,Cyan);
        Text(1020,668,TEXT("BACKSPACE   END ROUTE"),13,Gold);
        return L+4;
    }
private:
    TWeakObjectPtr<UOrionDeckGuide> Guide;
    int32 Deck=11, First=0;
    mutable FVector2D Offset=FVector2D::ZeroVector;
    mutable double Scale=1.;
};

bool UOrionDeckGuide::ReadPlans()
{
    if (Plans.Num()==14) return true;
    FString Data;
    TArray<TSharedPtr<FJsonValue>> Root;
    if (!FFileHelper::LoadFileToString(Data,*(FPaths::ProjectContentDir()/TEXT("GameData/FlightDecks/OrionDirectory.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Data),Root) || Root.Num()!=14) return false;
    for (const auto& D:Root)
    {
        auto& Plan=Plans.AddDefaulted_GetRef();
        const int32 Deck=Plans.Num();
        for (const auto& V:D->AsObject()->GetArrayField(TEXT("rooms")))
        {
            const auto& A=V->AsArray();
            Plan.Rooms.Add(FStop{A[0]->AsString(),{A[1]->AsNumber(),A[2]->AsNumber()},Deck});
        }
        for (const auto& V:D->AsObject()->GetArrayField(TEXT("access")))
        {
            const auto& A=V->AsArray();
            FStop S{A[3]->AsString(),{A[1]->AsNumber(),A[2]->AsNumber()},Deck};
            Access.Add(S);
            S.Label+=S.Point.Y<0?TEXT("  P"):TEXT("  S");
            Plan.Rooms.Add(S);
        }
        for (const auto& V:D->AsObject()->GetArrayField(TEXT("outline")))
        {
            auto& Line=Plan.Hull.AddDefaulted_GetRef();
            for (const auto& P:V->AsArray()) Line.Emplace(P->AsArray()[0]->AsNumber(),P->AsArray()[1]->AsNumber());
        }
    }
    return true;
}

FVector UOrionDeckGuide::LocalFeet() const
{
    const auto* Walker=Cast<ACharacter>(GetOwner());
    return Walker && Bay.IsValid()?Bay->GetComponentTransform().InverseTransformPosition(Walker->GetActorLocation()-
        Walker->GetActorUpVector()*Walker->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()):FVector::ZeroVector;
}

int32 UOrionDeckGuide::DeckAt(const FVector& P) const
{
    int32 Best=0;
    double Min=DBL_MAX;
    for (int32 I=0;I<14;++I)
    {
        const double Z=I<2 && P.X<-50000 ? (I==0?20450.:19700.) : OrionGuide::Floors[I];
        if (FMath::Abs(P.Z-Z)<Min) { Best=I+1; Min=FMath::Abs(P.Z-Z); }
    }
    return Best;
}

void UOrionDeckGuide::Toggle()
{
    if (Map) {CloseMap();return;}
    auto* Pawn=Cast<APawn>(GetOwner());
    auto* PC=Pawn?Cast<APlayerController>(Pawn->GetController()):nullptr;
    if (!PC || !PC->GetLocalPlayer() || !PC->GetLocalPlayer()->ViewportClient) return;
    double Best=DBL_MAX;
    for (TActorIterator<AOrionShipActor> It(GetWorld()); It; ++It)
    {
        auto* Candidate=It->FindComponentByClass<UOrionLaunchBayComponent>();
        if (!Candidate) continue;
        const FVector P=Candidate->GetComponentTransform().InverseTransformPosition(Pawn->GetActorLocation());
        if (FMath::Abs(P.X)>100000 || FMath::Abs(P.Y)>39000 || P.Z < -6000 || P.Z>21200) continue;
        if (P.SizeSquared()<Best) {Best=P.SizeSquared();Bay=Candidate;}
    }
    if (!Bay.IsValid() || !ReadPlans()) return;
    Player=PC;
    Map=SNew(SOrionDirectory,this);
    PC->GetLocalPlayer()->ViewportClient->AddViewportWidgetContent(Map.ToSharedRef(),1220);
    bOldCursor=PC->bShowMouseCursor;
    PC->bShowMouseCursor=true;
    PC->SetInputMode(FInputModeUIOnly().SetWidgetToFocus(Map));
}

void UOrionDeckGuide::CloseMap()
{
    auto Old=MoveTemp(Map);
    if (Old && Player.IsValid())
    {
        if (auto* Local=Player->GetLocalPlayer(); Local && Local->ViewportClient)
            Local->ViewportClient->RemoveViewportWidgetContent(Old.ToSharedRef());
        Player->SetInputMode(FInputModeGameOnly());
        Player->bShowMouseCursor=bOldCursor;
    }
}

void UOrionDeckGuide::Cancel()
{
    CloseMap();
    Goal.Reset();
    if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(Timer);
    if (Arrows) {Arrows->DestroyComponent(); Arrows=nullptr;}
}

void UOrionDeckGuide::EndPlay(const EEndPlayReason::Type Reason)
{
    Cancel();
    Super::EndPlay(Reason);
}

UOrionDeckGuide::FStop UOrionDeckGuide::NextStop(int32 Deck,FVector2D Position) const
{
    if (Goal->Deck==Deck) return *Goal;
    // Search transfer points in metres. Walk on one deck, change decks only at a shared shaft.
    const int32 N=Access.Num();
    TArray<double> Costs;
    TArray<bool> Done;
    TArray<int32> First;
    Costs.Init(DBL_MAX,N);
    Done.Init(false,N);
    First.Init(INDEX_NONE,N);
    for (int32 I=0;I<N;++I)
        if (Access[I].Deck==Deck)
        {
            Costs[I]=(Position-Access[I].Point).Size();
            First[I]=I;
        }
    int32 Chosen=INDEX_NONE;
    double Shortest=DBL_MAX;
    for (int32 Pass=0;Pass<N;++Pass)
    {
        int32 J=INDEX_NONE;
        for (int32 I=0;I<N;++I)
            if (!Done[I] && Costs[I]<Shortest && (J==INDEX_NONE || Costs[I]<Costs[J])) J=I;
        if (J==INDEX_NONE) break;
        Done[J]=true;
        const auto& From=Access[J];
        const double End=Costs[J]+(From.Point-Goal->Point).Size();
        if (From.Deck==Goal->Deck && End<Shortest) {Shortest=End;Chosen=First[J];}
        for (int32 I=0;I<N;++I)
        {
            if (Done[I]) continue;
            const auto& To=Access[I];
            const double Dist=(From.Point-To.Point).Size();
            const bool bSame=From.Deck==To.Deck;
            const int32 Delta=FMath::Abs(From.Deck-To.Deck);
            const bool bStairs=Delta==1 && Dist<2. && From.Label.Contains(TEXT("stair")) && To.Label.Contains(TEXT("stair"));
            if (!bSame && !(Dist<.5 && From.Label==To.Label) && !bStairs) continue;
            const double C=Costs[J]+(bSame?Dist:10.+Delta*3.);
            if (C<Costs[I]) {Costs[I]=C;First[I]=First[J];}
        }
    }
    return Chosen==INDEX_NONE ? FStop{TEXT("No mapped transfer"),Position,Deck} : Access[Chosen];
}

void UOrionDeckGuide::Start(const FStop& Stop)
{
    Goal=Stop;
    CloseMap();
    if (!Bay.IsValid()) {Cancel();return;}
    if (!Arrows)
    {
        Arrows=NewObject<UInstancedStaticMeshComponent>(GetOwner());
        Arrows->SetMobility(EComponentMobility::Movable);
        Arrows->SetupAttachment(Bay.Get());
        Arrows->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube")));
        Arrows->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorGuideNormal.M_OrionCorridorGuideNormal")));
        Arrows->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Arrows->SetCanEverAffectNavigation(false);
        Arrows->SetCastShadow(false);
        Arrows->RegisterComponent();
    }
    LastLocation=FVector(1.e8);
    LastInstruction.Reset();
    GetWorld()->GetTimerManager().SetTimer(Timer,this,&UOrionDeckGuide::Update,.25f,true);
    Update();
}

void UOrionDeckGuide::Update()
{
    if (!Goal || !Player.IsValid() || !Bay.IsValid() || Player->GetPawn()!=GetOwner() || !IsValid(Arrows))
    {
        Cancel();
        return;
    }
    const FVector Feet=LocalFeet();
    if (FVector::DistSquared(Feet,LastLocation)<FMath::Square(55.)) return;
    LastLocation=Feet;
    Arrows->ClearInstances();
    const int32 Deck=DeckAt(Feet);
    const FVector2D Here=FVector2D(Feet)/100.;
    const FStop Stop=NextStop(Deck,Here);
    const double Distance=(Here-Stop.Point).Size();
    if (Distance<2.3 && Deck==Goal->Deck)
    {
        Player->ClientMessage(FString::Printf(TEXT("Arrived at %s"),*Goal->Label));
        Cancel();
        return;
    }
    FString Instruction=FString::Printf(TEXT("D%02d   %s"),Goal->Deck,*Goal->Label);
    if (Deck!=Goal->Deck) Instruction=Stop.Label+TEXT("   /   ")+Instruction;
    if (Instruction!=LastInstruction)
    {
        Player->ClientMessage(Instruction);
        LastInstruction=Instruction;
    }
    if (Distance<1.8) return;
    FVector2D Aim=Stop.Point;
    // Recreation galleries join the forward spine through the transverse passage.
    if ((Deck==8 || Deck==9) && (FMath::Abs(Here.Y)>70. || FMath::Abs(Aim.Y)>70.))
    {
        const double Sign=FMath::Sign(FMath::Abs(Here.Y)>70.?Here.Y:Aim.Y);
        if (FMath::Abs(Here.Y)>170. && FMath::Abs(Aim.Y)<170. && Here.X<614.) Aim={617.,Sign*176.7};
        else if (FMath::Abs(Aim.Y)>170. && FMath::Abs(Here.Y)<170.) Aim=Here.X<612.?FVector2D(617.,0.):FVector2D(619.,Sign*176.7);
        else if (FMath::Abs(Here.Y)>70. && FMath::Abs(Aim.Y)<70.) Aim={619.,0.};
    }
    const FVector2D Delta=Aim-Here;
    const FTransform Space=Bay->GetComponentTransform();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionGuideWall),false,GetOwner());
    const auto Trace=[&](FVector A,FVector B,FHitResult& Hit)
    {
        return GetWorld()->LineTraceSingleByChannel(Hit,Space.TransformPosition(A),Space.TransformPosition(B),ECC_Visibility,Query);
    };
    const FVector X(FMath::Sign(Delta.X),0.,0.), Y(0.,FMath::Sign(Delta.Y),0.);
    FVector D=FMath::Abs(Delta.X)>FMath::Abs(Delta.Y)?X:Y;
    const FVector Eye=Feet+FVector(0.,0.,115.);
    FHitResult Hit;
    if (Trace(Eye,Eye+D*265.,Hit))
    {
        const FVector Other=D==X?Y:X;
        if (!Other.IsNearlyZero() && !Trace(Eye,Eye+Other*260.,Hit)) D=Other;
        else
        {
            const FVector Side(-D.Y,D.X,0.);
            if (!Trace(Eye,Eye+Side*260.,Hit)) D=Side;
            else if (!Trace(Eye,Eye-Side*260.,Hit)) D=-Side;
        }
    }
    const FVector Across(-D.Y,D.X,0.);
    const auto Arrow=[&](FVector Center,FVector Forward,FVector Spread)
    {
        for (double Sign : {-1.,1.})
        {
            const FVector Arm=Forward*22.+Spread*Sign*15.;
            Arrows->AddInstance(FTransform(Arm.Rotation(),Center-Arm*.5,FVector(Arm.Size()/100.,.042,.042)));
        }
    };
    for (double Ahead : {135.,420.,705.,990.,1275.})
    {
        if (Ahead>Distance*100.+100.) break;
        const FVector Center=Eye+D*Ahead;
        if (Trace(Eye,Center,Hit)) break;
        if (Trace(Center,Center-FVector(0.,0.,155.),Hit))
        {
            const FVector P=Space.InverseTransformPosition(Hit.ImpactPoint);
            if (FMath::Abs(P.Z-Feet.Z)<26.) Arrow(P+FVector(0.,0.,3.),D,Across);
        }
        for (double Side : {-1.,1.})
        {
            if (!Trace(Center,Center+Across*Side*655.,Hit)) continue;
            const FVector Normal=Space.InverseTransformVectorNoScale(Hit.ImpactNormal);
            if (FMath::Abs(Normal.Dot(Across))<.93) continue;
            Arrow(Space.InverseTransformPosition(Hit.ImpactPoint)+Normal*4.,D,FVector::UpVector);
        }
    }
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionGuideTest,"Starshatter.Orion.DeckDirectory",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOrionGuideTest::RunTest(const FString&)
{
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false);
    for (int32 D=6;D<=11;++D)
    {
        auto* Run=World->SpawnActor<AOrionMovingWalkway>();
        Run->SetDeckNumber(D);
        TestTrue(TEXT("Port lane goes forward"),Run->GetRiderOffset(FVector(0.,-78.,75.),.1f).X>0.);
        TestTrue(TEXT("Starboard lane goes aft"),Run->GetRiderOffset(FVector(0.,78.,75.),.1f).X<0.);
        TestTrue(TEXT("Bypass stays still"),Run->GetRiderOffset(FVector(0.,200.,75.),.1f).IsNearlyZero());
    }
    World->DestroyWorld(false);
    auto* G=NewObject<UOrionDeckGuide>();
    if (!TestTrue(TEXT("Directory loads"),G->ReadPlans())) return false;
    for (int32 D=1;D<=14;++D)
    {
        TestEqual(TEXT("Deck altitude"),G->DeckAt(FVector(0.,0.,OrionGuide::Floors[D-1])),D);
        if (!TestFalse(TEXT("Deck destinations"),G->Plans[D-1].Rooms.IsEmpty())) return false;
        G->Goal=G->Plans[D-1].Rooms[0];
        for (int32 Other=1;Other<=14;++Other)
            TestFalse(TEXT("Transfer available"),G->NextStop(Other,FVector2D::ZeroVector).Label==TEXT("No mapped transfer"));
    }
    return true;
}
#endif
