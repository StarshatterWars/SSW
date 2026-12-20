#include "OrionTowComponent.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"
namespace
{
#include "OrionTowClips.inl"
}

UOrionTowComponent::UOrionTowComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostPhysics;
    PrimaryComponentTick.TickInterval = 1.f / 30.f;
    SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetCanEverAffectNavigation(false);
    if (!HasAnyFlags(RF_ClassDefaultObject))
        Parts = GetDefault<UOrionTowComponent>()->Parts;
    else
    {
        for (const TCHAR* Label : {TEXT("TugWheel1"),TEXT("TugWheel2"),TEXT("TugWheel3"),TEXT("TugWheel4"),
            TEXT("NoseGearFrame"),TEXT("NoseGearWheel1"),TEXT("LeftGearFrame"),TEXT("LeftGearWheel1"),
            TEXT("RightGearFrame"),TEXT("RightGearWheel1"),TEXT("TugHandler")})
        {
            ConstructorHelpers::FObjectFinder<UStaticMesh> Part(*FString::Printf(TEXT("/Game/Models/Orion/Tow/%s.%s"),Label,Label));
            Parts.Add(Part.Object);
        }
    }
}

void UOrionTowComponent::Couple(USceneComponent* Deck, const TArray<UStaticMeshComponent*>& Gear)
{
    if (Parts.Num()!=11 || MakeArrayView(Parts.GetData(),10).Contains(nullptr))
    {
        DestroyComponent();
        return;
    }
    // Baked pose in TugFrame coordinates. Ride with the cab through withdrawal.
    if (Parts[10] && !Handler.IsValid() && GetNetMode()!=NM_DedicatedServer)
    {
        auto* Driver = NewObject<UStaticMeshComponent>(GetOwner(), NAME_None, RF_Transient);
        Driver->SetMobility(EComponentMobility::Movable);
        Driver->SetStaticMesh(Parts[10]);
        Driver->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Driver->SetCanEverAffectNavigation(false);
        Driver->SetupAttachment(this);
        Driver->RegisterComponent();
        Handler = Driver;
    }
    CarrierFrame = Deck;
    Base = GetRelativeLocation();
    Outward = GetAttachParent()->GetComponentTransform().InverseTransformVector(-GetForwardVector()*GetComponentScale().X);
    SetRelativeLocation(Base + Outward * TowApproach[0]);
    auto Fit = [&](UStaticMeshComponent* Parent, int32 Index, FVector Offset)
    {
        auto* Wheel = NewObject<UStaticMeshComponent>(Parent->GetOwner(), NAME_None, RF_Transient);
        Wheel->SetMobility(EComponentMobility::Movable);
        Wheel->SetStaticMesh(Parts[Index]);
        Wheel->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Wheel->SetCanEverAffectNavigation(false);
        Wheel->SetupAttachment(Parent);
        Wheel->SetRelativeLocation(Offset);
        Wheel->RegisterComponent();
        Wheels.Add(FWheel{Wheel, Deck->GetComponentTransform().InverseTransformPosition(Wheel->GetComponentLocation()),
            Parts[Index]->GetBoundingBox().GetExtent().Z * FMath::Abs(Wheel->GetComponentScale().Z/Deck->GetComponentScale().Z), Index>=4});
    };
    for (int32 i=0;i<4;++i)
        Fit(this,i,FVector(i<2?-132.7:141.2, i%2?-89.8:89.8, i<2?58.44:58.42));
    for (auto* Mesh : Gear)
    {
        const FName Name = Mesh->GetStaticMesh()->GetFName();
        const int32 Index = Name==TEXT("NoseGear")?4:Name==TEXT("LeftGear")?6:Name==TEXT("RightGear")?8:INDEX_NONE;
        if (Index==INDEX_NONE || Mesh->Mobility!=EComponentMobility::Movable) continue;
        UStaticMesh* Original = Mesh->GetStaticMesh();
        if (!Mesh->SetStaticMesh(Parts[Index])) continue;
        Struts.Add(Mesh);
        Originals.Add(Original);
        Fit(Mesh,Index+1,FVector::ZeroVector);
    }
}

void UOrionTowComponent::RestoreGear()
{
    for (int32 i=0;i<Struts.Num();++i)
        if (auto* Mesh=Struts[i].Get()) Mesh->SetStaticMesh(Originals[i]);
    Struts.Reset();
    Originals.Reset();
    Wheels.RemoveAll([](const FWheel& W){
        if (!W.bAircraft) return false;
        if (auto* Mesh=W.Mesh.Get()) Mesh->DestroyComponent();
        return true;
    });
}

void UOrionTowComponent::Release()
{
    RestoreGear();
    auto* Deck=CarrierFrame.Get();
    if (!Deck || !GetOwner() || GetOwner()->IsHidden() || !AttachToComponent(Deck,FAttachmentTransformRules::KeepWorldTransform))
    {
        DestroyComponent();
        return;
    }
    bLeaving=true;
    Age=0.f;
    Base=GetRelativeLocation();
    Outward=Deck->GetComponentTransform().InverseTransformVectorNoScale(-GetForwardVector());
}

void UOrionTowComponent::TickComponent(float Seconds,ELevelTick Type,FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Seconds,Type,Tick);
    Advance(Seconds);
}

void UOrionTowComponent::Advance(float Seconds)
{
    auto* Deck=CarrierFrame.Get();
    if (!Deck || !GetAttachParent()) { DestroyComponent(); return; }
    if (Age<1.f)
    {
        Age=FMath::Min(1.f,Age+Seconds);
        const double* Clip=bLeaving?TowWithdraw:TowApproach;
        const int32 Frame=FMath::Min(29,FMath::FloorToInt(Age*30.f));
        SetRelativeLocation(Base+Outward*FMath::Lerp(Clip[Frame],Clip[Frame+1],double(Age)*30.-Frame));
    }
    const auto& Frame=Deck->GetComponentTransform();
    for (FWheel& W:Wheels)
    {
        auto* Wheel=W.Mesh.Get();
        if (!Wheel || W.Radius<=UE_SMALL_NUMBER) continue;
        const FVector Here=Frame.InverseTransformPosition(Wheel->GetComponentLocation());
        const FVector Axle=W.bAircraft?Wheel->GetForwardVector():Wheel->GetRightVector();
        const FVector Roll=Frame.InverseTransformVectorNoScale(FVector::CrossProduct(Axle,Deck->GetUpVector()));
        const double Radians=FVector::DotProduct(Here-W.Last,Roll)/W.Radius;
        W.Last=Here;
        if (!FMath::IsNearlyZero(Radians))
            Wheel->AddLocalRotation(FQuat(W.bAircraft?FVector::ForwardVector:FVector::RightVector,Radians));
    }
    if (bLeaving && Age>=1.f) DestroyComponent();
}

void UOrionTowComponent::OnComponentDestroyed(bool bHierarchy)
{
    RestoreGear();
    for (auto& W:Wheels)
        if (auto* Mesh=W.Mesh.Get()) Mesh->DestroyComponent();
    Wheels.Reset();
    if (auto* Driver=Handler.Get()) Driver->DestroyComponent();
    Handler.Reset();
    Super::OnComponentDestroyed(bHierarchy);
}
