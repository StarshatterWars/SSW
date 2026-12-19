#include "SSWLadder.h"
#include "PersonnelSlidingDoor.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Character.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

bool FSSWLadderRoute::IsValid() const
{
    const double Rise = Landing.Z - Foot.GetLocation().Z;
    return !Foot.ContainsNaN() && !Landing.ContainsNaN() && !Exit.ContainsNaN() &&
        Rise >= 80. && Rise <= 900. && FMath::Abs(Rake) <= .5 &&
        Foot.GetUnitAxis(EAxis::Z).Z > .99;
}

FVector FSSWLadderRoute::Position(double Phase) const
{
    const FVector Base = Foot.GetLocation();
    const double Rise = (Landing.Z - Base.Z) * FMath::SmoothStep(.07, .65, Phase);
    const FVector OnRails = Base + FVector::UpVector * Rise + Foot.GetUnitAxis(EAxis::X) * (Rise * Rake - 36.);
    return FMath::Lerp(FMath::Lerp(OnRails, Landing, FMath::SmoothStep(.65, .82, Phase)),
        Exit, FMath::SmoothStep(.82, 1., Phase));
}

ASSWMaintenanceLadder::ASSWMaintenanceLadder()
{
    PrimaryActorTick.bCanEverTick = false;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("BottomRung")));
    Rails = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Rails"));
    Rails->SetupAttachment(GetRootComponent());
    Rails->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Rails->SetCanEverAffectNavigation(false);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh(TEXT("/Game/Models/Falcon/GroundHardware/SM_FalconBoardingLadder.SM_FalconBoardingLadder"));
    Rails->SetStaticMesh(Mesh.Object);
}

void ASSWMaintenanceLadder::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    // Until the vertical pack arrives, match the stock raked mesh to the shaft.
    Rails->SetRelativeScale3D(FVector(5., 5., FMath::Clamp(UpperLanding.Z,80.,900.) / 55.5));
    Rails->SetRelativeLocation(FVector(28.,0.,0.));
}

FSSWLadderRoute ASSWMaintenanceLadder::Route() const
{
    const FVector Upper = GetActorTransform().TransformPosition(UpperLanding);
    return {GetActorTransform(), Upper, Upper, (5. * 55.5 * .9 / 6.5) * GetActorScale3D().X / FMath::Max(1.,Upper.Z-GetActorLocation().Z)};
}

FVector ASSWMaintenanceLadder::BottomExit() const
{
    return GetActorLocation() - GetActorForwardVector()*55.;
}

bool ASSWMaintenanceLadder::NearEnd(const ACharacter& Pawn, bool& Down, double& Distance) const
{
    const FVector Feet = Pawn.GetActorLocation() - FVector::UpVector * Pawn.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const FVector Upper = Route().Landing;
    Down = FMath::Abs(Feet.Z-Upper.Z) < FMath::Abs(Feet.Z-GetActorLocation().Z);
    const FVector Delta = (Down ? Upper : BottomExit()) - Feet;
    Distance = Delta.SizeSquared();
    return Distance <= FMath::Square(100.) && FMath::Abs(Delta.Z) < 35. &&
        (Down || FVector::DotProduct(Feet-GetActorLocation(),GetActorForwardVector()) < 0.);
}

bool ASSWMaintenanceLadder::CanTraverse(const ACharacter& Pawn, bool Down, FText& Reason) const
{
    Reason = INVTEXT("Maintenance hatch unavailable");
    const auto Path = Route();
    if (!::IsValid(Hatch) || !Path.IsValid() || !Rails->GetStaticMesh()) return false;
    Reason = Hatch->EntryFeedback(Pawn);
    if (!Reason.IsEmpty()) return false;
    Reason = INVTEXT("Open the maintenance hatch first");
    if (!Hatch->IsOpeningOrOpen()) return false;
    Reason = INVTEXT("Ladder or landing obstructed");
    const auto* Capsule = Pawn.GetCapsuleComponent();
    const double Half = Capsule->GetScaledCapsuleHalfHeight();
    const FVector Up = FVector::UpVector * (Half+2.);
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(MaintenanceLadder),false,&Pawn);
    const FVector Bottom = BottomExit()+Up;
    const FVector Upper = Path.Landing+Up;
    const FVector Lip = Path.Position(.65)+Up;
    auto Clear = [&](FVector A, FVector B)
    {
        return !GetWorld()->SweepTestByChannel(A,B,FQuat::Identity,ECC_Pawn,Capsule->GetCollisionShape(),Query);
    };
    FHitResult Floor;
    const FVector Exit = Down ? Bottom : Upper;
    return Clear(Pawn.GetActorLocation()+FVector::UpVector*2.,Down ? Upper : Bottom) &&
        Clear(Bottom,Lip) && Clear(Lip,Upper) &&
        GetWorld()->LineTraceSingleByChannel(Floor,Exit,Exit-FVector::UpVector*(Half+10.),ECC_Pawn,Query) &&
        Floor.ImpactNormal.Z > .7 && FMath::Abs(Floor.Distance-Half-2.) < 6.;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Animation/AnimSequence.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionKitTest,"SSW.Orion.Ladder.Kit",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FOrionKitTest::RunTest(const FString&)
{
    for (const TCHAR* Dir : { TEXT("Up"), TEXT("Down") })
    for (const TCHAR* Phase : { TEXT("Enter"), TEXT("Loop"), TEXT("Exit") })
    {
        const auto Load = [=](const TCHAR* Rig) {
            const FString Name = FString::Printf(TEXT("%s_OrionLadder_%s_%s"),Rig,Dir,Phase);
            return LoadObject<UAnimSequence>(nullptr,*(TEXT("/Game/OrionWardrobe/Animation/Ladder/")+Name+TEXT(".")+Name));
        };
        auto* Driver=Load(TEXT("MM"));
        auto* Pilot=Load(TEXT("MH"));
        if (!TestNotNull(TEXT("Driver"),Driver) || !TestNotNull(TEXT("Pilot"),Pilot)) return false;
        TestTrue(TEXT("Matched timing"),FMath::IsNearlyEqual(Driver->GetPlayLength(),Pilot->GetPlayLength()));
        for (const FName Curve : {FName(TEXT("OrionLadderRise")),FName(TEXT("OrionLadderReach"))})
        {
            if (Curve==TEXT("OrionLadderReach") && FCString::Strcmp(Phase,TEXT("Loop"))==0) continue;
            TestTrue(TEXT("Curve begins at zero"),FMath::IsNearlyZero(Driver->EvaluateCurveData(Curve,FAnimExtractContext(0.)),.01f));
            TestTrue(TEXT("Curve ends at one"),FMath::IsNearlyEqual(Driver->EvaluateCurveData(Curve,FAnimExtractContext(double(Driver->GetPlayLength()))),1.f,.01f));
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWLadderPathTest,"SSW.Orion.Ladder.Route",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSSWLadderPathTest::RunTest(const FString&)
{
    for (double Yaw : {0.,90.,180.,270.})
    for (double Height : {150.,350.,600.})
    for (double Rake : {0.,.9/6.5})
    {
        const FTransform Base(FRotator(0.,Yaw,0.),FVector(1600.,-800.,50.));
        const FVector Top = Base.TransformPosition(FVector(Height*Rake+60.,0.,Height));
        FSSWLadderRoute Route{Base,Top,Top,Rake};
        TestTrue(TEXT("Valid mount"), Route.IsValid());
        TestTrue(TEXT("Shaft ends on upper landing"), Route.Position(1.).Equals(Top,.01));
        for (int32 I=0; I<=65; ++I)
        {
            const FVector Local = Base.InverseTransformPosition(Route.Position(I*.01));
            TestTrue(TEXT("Stay on approach side"), FMath::IsNearlyEqual(Local.X-Local.Z*Rake,-36.,.01));
        }
        Route.Exit = Top + FVector(50.,20.,-30.);
        TestTrue(TEXT("Aircraft ends at seat"),Route.Position(1.).Equals(Route.Exit,.01));
        Route.Landing = Base.GetLocation();
        TestFalse(TEXT("Reject flat route"),Route.IsValid());
    }
    return true;
}
#endif
