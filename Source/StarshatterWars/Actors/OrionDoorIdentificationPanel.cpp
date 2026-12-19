#include "OrionDoorIdentificationPanel.h"
#include "PersonnelSlidingDoor.h"
#include "OrionKeypadLockComponent.h"
#include "../StarshatterWarsCharacter.h"

#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "UObject/ConstructorHelpers.h"

AOrionDoorIdentificationPanel::AOrionDoorIdentificationPanel()
{
    KeypadLock = CreateDefaultSubobject<UOrionKeypadLockComponent>(TEXT("KeypadLock"));
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Mount")));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> WallPanel(TEXT(
        "/Game/Models/Orion/LaunchBay/Briefing/SM_OrionBriefingWallPanel.SM_OrionBriefingWallPanel"));
    Housing = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SculptedHousing"));
    Housing->SetupAttachment(GetRootComponent());
    Housing->SetStaticMesh(WallPanel.Object);
    Housing->SetRelativeScale3D(FVector(.18, .40, .14));
    Housing->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Housing->SetCanEverAffectNavigation(false);

    static ConstructorHelpers::FObjectFinder<UStaticMesh> Plane(TEXT("/Engine/BasicShapes/Plane.Plane"));
    Emblem = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SquadronEmblem"));
    Emblem->SetupAttachment(GetRootComponent());
    Emblem->SetStaticMesh(Plane.Object);
    Emblem->SetRelativeTransform(FTransform(FRotator(0, 0, -90), FVector(0, 3.2, 28), FVector(.115)));
    Emblem->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Emblem->SetCanEverAffectNavigation(false);

    const auto MakeLine = [this](FName Id, float Height, float Size, FColor Color)
    {
        auto* Text = CreateDefaultSubobject<UTextRenderComponent>(Id);
        Text->SetupAttachment(GetRootComponent());
        Text->SetRelativeLocation(FVector(0, 4.5, Height));
        Text->SetRelativeRotation(FRotator(0, 90, 0));
        Text->SetHorizontalAlignment(EHTA_Center);
        Text->SetVerticalAlignment(EVRTA_TextCenter);
        Text->SetWorldSize(Size);
        Text->SetTextRenderColor(Color);
        Text->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        return Text;
    };

    Primary = MakeLine(TEXT("Name"), 17.f, 3.2f, FColor(36, 179, 240));
    Secondary = MakeLine(TEXT("Details"), 11.f, 2.4f, FColor(76, 136, 238));
    BerthNumber = MakeLine(TEXT("BerthNumber"), 11.f, 2.25f, FColor(173, 205, 233));
    BerthNumber->SetVisibility(false);
    Readout = MakeLine(TEXT("Code"), 32.f, 5.f, FColor(124, 231, 247));

    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> KeyMaterial(TEXT(
        "/Game/Models/Orion/LaunchBay/Briefing/M_BriefingWallVent.M_BriefingWallVent"));
    for (int32 Digit = 0; Digit < 10; ++Digit)
    {
        const double X = (Digit % 5 - 2) * 6.2;
        const float Z = Digit < 5 ? 24.5f : 16.5f;
        auto* Key = CreateDefaultSubobject<UStaticMeshComponent>(*FString::Printf(TEXT("Key_%d"), Digit));
        Key->SetupAttachment(GetRootComponent());
        Key->SetStaticMesh(Cube.Object);
        Key->SetMaterial(0, KeyMaterial.Object);
        Key->SetRelativeLocation(FVector(X, 3, Z));
        Key->SetRelativeScale3D(FVector(.052, .019, .056));
        Key->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Key->SetCanEverAffectNavigation(false);
        Keys.Add(Key);

        auto* Label = MakeLine(*FString::Printf(TEXT("Digit_%d"), Digit), Z, 3.1f, FColor(220, 230, 240));
        Label->SetRelativeLocation(FVector(X, 4.5, Z));
        Label->SetText(FText::AsNumber(Digit));
        KeyLabels.Add(Label);
    }
}

void AOrionDoorIdentificationPanel::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    Housing->SetRelativeScale3D(bAccessReadout ? FVector(.26, .40, .17) : FVector(.18, .40, .14));
    Primary->SetText(PrimaryLine);
    Secondary->SetText(SecondaryLine);
    Emblem->SetMaterial(0, SquadronPatchMaterial);
    Emblem->SetVisibility(!bAccessReadout && SquadronPatchMaterial != nullptr);
    Readout->SetVisibility(bAccessReadout);
    Primary->SetVisibility(!bAccessReadout);
    Secondary->SetVisibility(!bAccessReadout);
    for (int32 Index = 0; Index < Keys.Num(); ++Index)
    {
        Keys[Index]->SetVisibility(bAccessReadout);
        KeyLabels[Index]->SetVisibility(bAccessReadout);
    }
    SetEnteredDigits(FString());
}

void AOrionDoorIdentificationPanel::BeginPlay()
{
    Super::BeginPlay();
    Primary->SetTextRenderColor(FColor(36, 179, 240));
    Secondary->SetTextRenderColor(FColor(76, 136, 238));
}

void AOrionDoorIdentificationPanel::SetBerthIdentity(const FText& Name, const FText& Callsign, const FText& Number)
{
    if (PrimaryLine.EqualTo(Name) && SecondaryLine.EqualTo(Callsign) && BerthNumber->Text.EqualTo(Number))
        return;

    PrimaryLine = Name;
    SecondaryLine = Callsign;
    BerthNumber->SetText(Number);
    BerthNumber->SetVisibility(!Number.IsEmpty());
    Primary->SetRelativeLocation(FVector(0, 4.5, 25));
    Secondary->SetRelativeLocation(FVector(0, 4.5, 18));
    Primary->SetText(Name);
    Secondary->SetText(Callsign);



    for (const auto& Line : {TPair<UTextRenderComponent*, float>(Primary, 3.2f), {Secondary, 2.4f}})
    {
        Line.Key->SetWorldSize(Line.Value);
        const double Width = Line.Key->GetTextLocalSize().Y;
        if (Width > 24.0)
            Line.Key->SetWorldSize(Line.Value * 24.0 / Width);
    }

    ApplyDarkHousing(false);
}

void AOrionDoorIdentificationPanel::ApplyDarkHousing(bool bGlowSideStrips)
{
    const auto Apply = [this](FName Slot, UMaterialInterface* Material)
    {
        const int32 Index = Housing->GetMaterialIndex(Slot);
        if (Index != INDEX_NONE && Material)
            Housing->SetMaterial(Index, Material);
    };
    static const TSoftObjectPtr<UMaterialInterface> Body(FSoftObjectPath(
        TEXT("/Game/Models/Orion/LaunchBay/Briefing/M_OrionKeypadDarkHousing.M_OrionKeypadDarkHousing")));
    static const TSoftObjectPtr<UMaterialInterface> Face(FSoftObjectPath(
        TEXT("/Game/Models/Orion/LaunchBay/Briefing/M_OrionKeypadGraphite.M_OrionKeypadGraphite")));
    UMaterialInterface* BodyMaterial = Body.LoadSynchronous();
    for (FName Slot : {FName(TEXT("Frame")), FName(TEXT("Trim")), FName(TEXT("Vent")), FName(TEXT("SideStrip"))})
        Apply(Slot, BodyMaterial);
    Apply(TEXT("Liner"), Face.LoadSynchronous());
    if (bGlowSideStrips)
    {
        static const TSoftObjectPtr<UMaterialInterface> Glow(FSoftObjectPath(TEXT(
            "/Game/Models/Orion/LaunchBay/Briefing/M_BriefingWallIndicator.M_BriefingWallIndicator")));
        Apply(TEXT("SideStrip"), Glow.LoadSynchronous());
        for (UStaticMeshComponent* Key : Keys)
            Key->SetMaterial(0, BodyMaterial);
    }
}

bool AOrionDoorIdentificationPanel::ConfigureSidearmSafe(const FString& Number)
{
    if (!KeypadLock->Configure(Number))
        return false;
    bAccessReadout = true;
    RefreshReadout();
    bSidearmSafe = true;
    ControlledDoor.Reset();
    ApplyDarkHousing(true);
    return true;
}

bool AOrionDoorIdentificationPanel::ConfigureBerthAccess(APersonnelSlidingDoor& Door, const FString& Number)
{
    if (!KeypadLock->Configure(Number))
        return false;
    bAccessReadout = true;
    RefreshReadout();
    bSidearmSafe = false;
    ControlledDoor = &Door;
    ApplyDarkHousing(true);
    Door.ConfigureBerthAccess(*this);
    return true;
}

void AOrionDoorIdentificationPanel::SetEnteredDigits(const FString& Digits)
{
    KeypadLock->SetEntry(Digits);
    RefreshReadout();
}

void AOrionDoorIdentificationPanel::RefreshReadout()
{
    FString Display = KeypadLock->GetEntry();
    Display.AppendChars(TEXT("----"), 4 - Display.Len());
    Readout->SetText(FText::AsCultureInvariant(Display));
    Readout->SetTextRenderColor(FColor(124, 231, 247));
}

void AOrionDoorIdentificationPanel::PressDigit(int32 Digit)
{
    EnterDigit(Digit, nullptr);
}

void AOrionDoorIdentificationPanel::EnterDigit(int32 Digit, APawn* Pawn)
{
    if (!bAccessReadout || !KeyLabels.IsValidIndex(Digit))
        return;

    if (!KeypadLock->AppendDigit(Digit))
        return;
    RefreshReadout();
    for (int32 Index = 0; Index < KeyLabels.Num(); ++Index)
        KeyLabels[Index]->SetTextRenderColor(Index == Digit ? FColor(124, 231, 247) : FColor(220, 230, 240));
    if (KeypadLock->GetEntry().Len() != 4)
        return;

    // Preserve the completed display and existing Blueprint signal after consumption.
    const FString Submitted = KeypadLock->GetEntry();
    if (KeypadLock->IsConfigured())
    {
        const bool bAccepted = KeypadLock->TryUnlock([this, Pawn]()
        {
            if (bSidearmSafe)
            {
                auto* Pilot = Cast<AStarshatterWarsCharacter>(Pawn);
                return IsValid(Pilot) && Pilot->TransferOrionSidearmAtSafe();
            }
            if (auto* Door = ControlledDoor.Get())
            {
                Door->AllowBerthEntry();
                return Door->HasAuthorizedBerthEntry();
            }
            return false;
        });
        Readout->SetTextRenderColor(bAccepted ? FColor(125, 250, 170) : FColor(255, 105, 105));
    }
    OnCodeEntered.Broadcast(Submitted);
}

bool AOrionDoorIdentificationPanel::TryPressAimedKey(APawn& Pawn, const APlayerController& Player, bool bExecute)
{
    if (!bAccessReadout || FVector::DistSquared(Pawn.GetActorLocation(), GetActorLocation()) > FMath::Square(195.0))
        return false;

    FVector Eye;
    FRotator Aim;
    Player.GetPlayerViewPoint(Eye, Aim);
    const FTransform Panel = GetActorTransform();
    const FVector LocalEye = Panel.InverseTransformPosition(Eye);
    const FVector LocalAim = Panel.InverseTransformVector(Aim.Vector());
    if (LocalEye.Y <= 4.5 || LocalAim.Y >= -UE_SMALL_NUMBER)
        return false;

    const FVector Contact = LocalEye + LocalAim * ((4.5 - LocalEye.Y) / LocalAim.Y);
    for (int32 Digit = 0; Digit < Keys.Num(); ++Digit)
    {
        const FVector Key = Keys[Digit]->GetRelativeLocation();
        if (FMath::Abs(Contact.X - Key.X) > 2.6 || FMath::Abs(Contact.Z - Key.Z) > 2.8)
            continue;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionDoorKey), true, &Pawn);
        if (GetWorld()->LineTraceTestByChannel(Eye, Panel.TransformPosition(Contact), ECC_Visibility, Query))
            return false;
        if (!bExecute)
            return true;
        // Berth doors and the sidearm safe share this physical keypad.
        if (auto* Pilot = Cast<AStarshatterWarsCharacter>(&Pawn))
            Pilot->PlayOrionPanelReachAt(Panel.TransformPosition(Contact));
        EnterDigit(Digit, &Pawn);
        return true;
    }
    return false;
}