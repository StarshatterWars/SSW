#include "OrionHatchActor.h"

#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "OrionLaunchBayComponent.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
struct FHatchTravel
{
    double Center;
    double Travel;
};

constexpr FHatchTravel HatchTravel[] = {{0.0, 153.5}, {60.2, 123.5}, {75.2, 153.5}};
constexpr FColor DeckColors[] = {
    FColor(170, 133, 218), FColor(109, 154, 215), FColor(123, 184, 134),
    FColor(215, 189, 100), FColor(221, 152, 94), FColor(207, 113, 109), FColor(166, 131, 99)
};
}

AOrionHatchActor::AOrionHatchActor()
{
    HatchFrame = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("HatchFrame"));
    HullCollar = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("HullCollar"));
    PositionSignBoxes = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PositionSignBoxes"));
    for (UStaticMeshComponent* Part : {HatchFrame.Get(), HullCollar.Get(), PositionSignBoxes.Get()})
    {
        Part->SetupAttachment(GetRootComponent());
        Part->SetGenerateOverlapEvents(false);
    }
    PositionSignBoxes->SetCollisionEnabled(ECollisionEnabled::NoCollision);

    static ConstructorHelpers::FObjectFinder<UStaticMesh> SingleFrame(TEXT("/Game/Models/Orion/Hatches/SM_OrionHatch_Single_Frame"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> DoubleFrame(TEXT("/Game/Models/Orion/Hatches/SM_OrionHatch_Double_Frame"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> BulkheadFrame(TEXT("/Game/Models/Orion/Hatches/SM_OrionHatch_Bulkhead_Frame"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> SingleLeaf(TEXT("/Game/Models/Orion/Hatches/SM_OrionHatch_Single_Leaf"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> DoubleRight(TEXT("/Game/Models/Orion/Hatches/SM_OrionHatch_Double_LeafR"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> BulkheadRight(TEXT("/Game/Models/Orion/Hatches/SM_OrionHatch_Bulkhead_LeafR"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> DoubleLeft(TEXT("/Game/Models/Orion/Hatches/SM_OrionHatch_Double_LeafL"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> BulkheadLeft(TEXT("/Game/Models/Orion/Hatches/SM_OrionHatch_Bulkhead_LeafL"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Collar(TEXT("/Game/Models/Orion/Hatches/SM_OrionHatch_Bulkhead_HullCollar"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Signs(TEXT("/Game/Models/Orion/Hatches/SM_OrionHatch_Bulkhead_PositionSignBoxes"));
    Frames = {SingleFrame.Object, DoubleFrame.Object, BulkheadFrame.Object};
    RightLeaves = {SingleLeaf.Object, DoubleRight.Object, BulkheadRight.Object};
    LeftLeaves = {nullptr, DoubleLeft.Object, BulkheadLeft.Object};
    HullCollar->SetStaticMesh(Collar.Object);
    PositionSignBoxes->SetStaticMesh(Signs.Object);

    FrontCode = CreateDefaultSubobject<UTextRenderComponent>(TEXT("FrontPositionCode"));
    RearCode = CreateDefaultSubobject<UTextRenderComponent>(TEXT("RearPositionCode"));
    for (UTextRenderComponent* Sign : {FrontCode.Get(), RearCode.Get()})
    {
        Sign->SetupAttachment(GetRootComponent());
        Sign->SetHorizontalAlignment(EHTA_Center);
        Sign->SetVerticalAlignment(EVRTA_TextCenter);
        Sign->SetWorldSize(4.f);
        Sign->SetTextRenderColor(FColor(104, 213, 235));
    }
    // Blender's FBX Y changes sign on import. Text renders toward local +X.
    FrontCode->SetRelativeLocationAndRotation(FVector(69, 24.3, 252.6), FRotator(0, 90, 0));
    RearCode->SetRelativeLocationAndRotation(FVector(-69, -24.3, 252.6), FRotator(0, -90, 0));
}

AOrionHatchActor* AOrionHatchActor::InstallAtOpening(AActor& Owner, const FTransform& CenterMount,
    const FVector& ShipLocalCenter, EOrionHatchType Type, double ClearWidth, double ClearHeight,
    bool bNormallyOpen)
{
    const FVector2D Openings[] = {{150, 210}, {240, 220}, {300, 240}};
    constexpr double DeckFloors[][2] = {
        {20450, 1}, {19700, 2}, {17360, 1}, {16560, 2}, {14410, 3}, {10900, 4}, {7200, 5},
        {5100, 6}, {3800, 7}, {2825, 8}, {1830, 9}, {185.825, 10}, {-234.175, 11},
        {-654.175, 12}, {-2034.175, 13}, {-5500, 14}
    };
    constexpr double FrameCenters[] = {55000, 45000, 32900, 22000, 7300, -3900, -17000, -32500, -48000, -65000};
    const FVector2D Opening = Openings[static_cast<int32>(Type)];
    FTransform Mount = CenterMount;
    // The legacy mount is 105 cm above the sill. The hatch kit is pivoted on the sill.
    Mount.SetLocation(CenterMount.TransformPosition(FVector(0, 0, -105)));
    Mount.SetScale3D(CenterMount.GetScale3D() * FVector(ClearWidth / Opening.X, 1, ClearHeight / Opening.Y));
    auto* Hatch = Owner.GetWorld()->SpawnActorDeferred<AOrionHatchActor>(
        StaticClass(), Mount, &Owner, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Hatch)
        return nullptr;

    const double FloorZ = ShipLocalCenter.Z - 105;
    const double* Deck = &DeckFloors[0][0];
    for (const auto& Floor : DeckFloors)
        if (FMath::Abs(Floor[0] - FloorZ) < FMath::Abs(Deck[0] - FloorZ))
            Deck = Floor;
    int32 Frame = 0;
    for (int32 Index = 1; Index < UE_ARRAY_COUNT(FrameCenters); ++Index)
        if (FMath::Abs(FrameCenters[Index] - ShipLocalCenter.X) < FMath::Abs(FrameCenters[Frame] - ShipLocalCenter.X))
            Frame = Index;
    const TCHAR Side = FMath::Abs(ShipLocalCenter.Y) < 100 ? 'C' : ShipLocalCenter.Y < 0 ? 'P' : 'S';

    Hatch->HatchType = Type;
    Hatch->DeckNumber = static_cast<int32>(Deck[1]);
    Hatch->PositionCode = FText::FromString(FString::Printf(TEXT("%02d-%02d-%c"), Hatch->DeckNumber, Frame + 1, Side));
    Hatch->bStartOpen = bNormallyOpen;
    Hatch->bOpenOnApproach = !bNormallyOpen;
    Hatch->FinishSpawning(Mount);
    const double SpineWallOffset = FMath::Abs(ShipLocalCenter.Y);
    if (Hatch->DeckNumber == 11 && Type != EOrionHatchType::Bulkhead &&
        SpineWallOffset >= 240. && SpineWallOffset <= 400.)
    {
        if (auto* Approach = Cast<UBoxComponent>(Hatch->GetRootComponent()))
        {
            FVector Extent = Approach->GetUnscaledBoxExtent();
            Extent.Y = FMath::Min(Extent.Y, 135.);
            Approach->SetBoxExtent(Extent);
        }
    }
    return Hatch;
}

void AOrionHatchActor::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    ApplyHatch();
}

void AOrionHatchActor::BeginPlay()
{
    ApplyHatch();
    Super::BeginPlay();
    for (AActor* Parent = GetAttachParentActor(); Parent; Parent = Parent->GetAttachParentActor())
    {
        if (const auto* Carrier = Parent->FindComponentByClass<UOrionLaunchBayComponent>())
        {
            SetHatchAlert(Carrier->GetEffectiveCorridorAlert());
            break;
        }
    }
}

void AOrionHatchActor::ApplyHatch()
{
    const int32 Index = static_cast<int32>(HatchType);
    if (!Frames.IsValidIndex(Index))
        return;

    const bool bBulkhead = HatchType == EOrionHatchType::Bulkhead;
    HatchFrame->SetStaticMesh(Frames[Index]);
    HatchFrame->SetCollisionProfileName(TEXT("BlockAllDynamic"));
    HullCollar->SetVisibility(bBulkhead);
    HullCollar->SetCollisionEnabled(bBulkhead ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
    PositionSignBoxes->SetVisibility(bBulkhead);
    FrontCode->SetVisibility(bBulkhead);
    RearCode->SetVisibility(bBulkhead);
    const FHatchTravel& Motion = HatchTravel[Index];
    ConfigureHatchMotion(RightLeaves[Index], LeftLeaves[Index], Motion.Center, Motion.Travel);
    SetPositionCode(PositionCode);
}

void AOrionHatchActor::SetPositionCode(const FText& Code)
{
    PositionCode = Code;
    FrontCode->SetText(PositionCode);
    RearCode->SetText(PositionCode);
    FString DeckText;
    FString Location;
    const int32 Deck = DeckNumber > 0 ? DeckNumber
        : (Code.ToString().Split(TEXT("-"), &DeckText, &Location) && DeckText.IsNumeric()
            ? FCString::Atoi(*DeckText) : 0);
    const FLinearColor Color = Deck >= 1 && Deck <= 14
        ? FLinearColor::FromSRGBColor(DeckColors[(Deck - 1) / 2]) : FLinearColor(.15f, .30f, .43f);
    static const FName Parameter(TEXT("DeckHighlight"));
    HatchFrame->SetVectorParameterValueOnMaterials(Parameter, FVector(Color.R, Color.G, Color.B));
    SetHatchLeafVectorParameter(Parameter, FVector(Color.R, Color.G, Color.B));
}

void AOrionHatchActor::SetHatchAlert(EOrionCorridorAlert Alert)
{
    FVector Color(1.7, 2.15, 2.6);
    if (Alert == EOrionCorridorAlert::Yellow)
        Color = FVector(2.6, 1.5, .14);
    else if (Alert == EOrionCorridorAlert::Red)
        Color = FVector(2.6, .10, .075);
    static const FName Parameter(TEXT("HatchLampColor"));
    HatchFrame->SetVectorParameterValueOnMaterials(Parameter, Color);
    SetHatchLeafVectorParameter(Parameter, Color);
}
