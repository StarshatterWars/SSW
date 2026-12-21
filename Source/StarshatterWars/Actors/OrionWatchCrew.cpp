#include "OrionDutyCrew.h"
#include "OrionDuty.h"
#include "DragonShipActor.h"
#include "Ship.h"
#include "SimElement.h"
#include "CombatGroup.h"
#include "OrionOfficerQuarters.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Misc/PackageName.h"

namespace OrionDutyCrew
{
    static const TCHAR* ClipName(EActivity Task, bool Alternate)
    {
        if (Alternate)
        {
            if (Task==EActivity::Inspect) return TEXT("General_Worker/AS_Worker_Idle_Alert");
            if (Task==EActivity::Monitor) return TEXT("General_Worker/AS_Worker_Idle");
            if (Task==EActivity::Track) return TEXT("Computer/AS_Click_Loop");
        }
        switch (Task)
        {
        case EActivity::Read: return TEXT("Computer/AS_ReadCodes_Loop");
        case EActivity::Track: return TEXT("Computer/AS_Drag_Loop");
        case EActivity::Inspect: return TEXT("Maintenance/keypad/AS_Keypad_Clicks");
        case EActivity::Monitor: return TEXT("General_Worker/AS_Worker_Idle_Alert");
        default: return TEXT("Computer/AS_PressKeys_Loop");
        }
    }

    static FSoftObjectPath Motion(EActivity Task, bool Alternate)
    {
        if (Task==EActivity::Cook)
            return Alternate ? FSoftObjectPath(TEXT("/Game/Cooking_Animation/Animations/Stove/AS_Cooking_Adjust_Stove_Heat.AS_Cooking_Adjust_Stove_Heat")) :
                FSoftObjectPath(TEXT("/Game/Cooking_Animation/Animations/Stove/AS_Cooking_Check_Flame_Loop.AS_Cooking_Check_Flame_Loop"));
        if (Task==EActivity::Wash)
            return FSoftObjectPath(TEXT("/Game/Cooking_Animation/Animations/Washing/AS_Wash_Vegetables_Loop.AS_Wash_Vegetables_Loop"));
        if (Task==EActivity::Eat)
            return FSoftObjectPath(TEXT("/Game/ThirdPerson/Animations/Orion/Mess/AS_EatingOnparty3.AS_EatingOnparty3"));
        if (Task==EActivity::Socialize)
            return FSoftObjectPath(TEXT("/Game/ThirdPerson/Animations/Orion/Pilots/MM_Orion_SittingTalking.MM_Orion_SittingTalking"));
        const FString Path = FString(TEXT("/Game/Space_Crew_Animation/Animations/")) + ClipName(Task,Alternate);
        return FSoftObjectPath(Path+TEXT(".")+FPackageName::GetShortName(Path));
    }

    static void Play(FPost& Post, UAnimSequence& Clip, double Now)
    {
        const bool Single = (Post.Activity==EActivity::Inspect && !Post.bAlternate) ||
            (Post.Activity==EActivity::Cook && Post.bAlternate);
        Post.Driver->PlayAnimation(&Clip,!Single);
        if (Single)
            Post.ChangeAt=Now+Clip.GetPlayLength();
        else
        {
            const float Phase = FMath::Fmod(float(Now+FMath::Abs(Post.Anchor.X)*.013),Clip.GetPlayLength());
            Post.Driver->SetPosition(Phase,false);
            Post.ChangeAt=Now+FMath::Max(1.,FMath::CeilToDouble(8./Clip.GetPlayLength()))*Clip.GetPlayLength()-Phase;
        }
    }

    void FPost::Release()
    {
        if (auto* Mesh = Driver.Get())
            if (AActor* Person = Mesh->GetOwner(); IsValid(Person)) Person->Destroy();
        Driver.Reset();
        Assets.Reset();
        bAlternate=false;
    }

    // Hyper leisure sit/socialize: claim paired seats for this streamed room,
    // stagger conversation turns, then release the presentation on stream-out.
    void RegisterMess(AOrionOfficerQuarters& Room, const FTransform& Mount, TArray<FPost>& Posts)
    {
        if (!Room.DutySeats.IsEmpty() || Room.GetNetMode()==NM_DedicatedServer) return;
        TArray<FVector> Chairs;
        for (const auto& Prop : Room.Furnishings)
            if (Prop.Mesh && Prop.Mesh->GetFName()==TEXT("SM_OrionMessSeat"))
                Chairs.Add(Prop.Transform.TransformPosition(Prop.Mesh->GetBounds().Origin));
        Chairs.Sort([](const FVector& A, const FVector& B)
            { return A.X==B.X ? A.Y<B.Y : A.X<B.X; });
        for (int32 Side : {-1,1})
        {
            for (const FVector& A : Chairs)
            {
                if (A.X*Side<50.) continue;
                const auto* Other=Chairs.FindByPredicate([&](const FVector& B)
                    { return FMath::Abs(A.X-B.X)<1. && FMath::Abs(B.Y-A.Y-172.)<1.; });
                if (!Other) continue;
                for (int32 Index=0; Index<2; ++Index)
                {
                    const FVector Seat=Index ? *Other : A;
                    FPost& Post=Posts.AddDefaulted_GetRef();
                    Post.Room=&Room;
                    Post.Anchor=Mount.GetLocation();
                    const bool Eating=(Side<0)==(Index==0);
                    Post.Activity=Eating ? EActivity::Eat : EActivity::Socialize;
                    Post.SeatIndex=Room.DutySeats.Num();
                    // Measured Manny pelvis offset in the seated meal clip (-7,-18,53).
                    const double Facing=Index ? -1. : 1.;
                    const FVector Local=Eating ? FVector(Seat.X+7.*Facing,Seat.Y+18.*Facing,1.)
                        : FVector(Seat.X,Seat.Y,-7.);
                    Post.Pose=FTransform(FRotator(0,Index ? -90 : 90,0),Local);
                    Post.ShipOffset=Mount.TransformVector(Local);
                    Room.DutySeats.Add(Seat);
                }
                break;
            }
        }
        // FitOrionInteriors places both galley stations along the +Y wall.
        // Use transformed bounds so the mesh pivot never sets the working distance.
        for (const auto& Prop : Room.Furnishings)
        {
            if (!Prop.Mesh) continue;
            const FName Model = Prop.Mesh->GetFName();
            const bool Cook = Model==TEXT("SM_OrionGalleyRange");
            if (!Cook && Model!=TEXT("SM_OrionGalleySink")) continue;
            const auto Bounds = Prop.Mesh->GetBounds().TransformBy(Prop.Transform);
            FVector Feet(Bounds.Origin.X, Bounds.Origin.Y-Bounds.BoxExtent.Y-37., 0.);
            if (!Cook)
            {
                // Spout sits off-centre. The wash loop grips 62 cm ahead and 2 cm left.
                Feet.X+=Bounds.BoxExtent.X*.367+2.;
                Feet.Y=Bounds.Origin.Y+Bounds.BoxExtent.Y*.21-62.;
            }
            FPost& Post = Posts.AddDefaulted_GetRef();
            Post.Room=&Room;
            Post.Anchor=Mount.GetLocation();
            Post.Activity=Cook ? EActivity::Cook : EActivity::Wash;
            Post.Pose=FTransform(FRotator(0.,90.,0.),Feet);
            Post.ShipOffset=Mount.TransformVector(Feet);
        }
    }

    // Stream only the setting used by this diner. Components are owned by
    // the presentation actor for cleanup but mounted in the table frame.
    static const FSoftObjectPath MealItems[] = {
        FSoftObjectPath(TEXT("/Game/SciFiOrionMarsLivingQuarters/Meshes/KitchenMeshes/SM_FoodTray.SM_FoodTray")),
        FSoftObjectPath(TEXT("/Game/SciFiOrionMarsLivingQuarters/Meshes/KitchenMeshes/SM_Fork.SM_Fork")),
        FSoftObjectPath(TEXT("/Game/Hyper/ResourcePack/Food/Bread/Mesh/SM_Bread.SM_Bread")),
        FSoftObjectPath(TEXT("/Game/Hyper/ResourcePack/Food/Meat/Mesh/SM_Meat_Steak_Grilled.SM_Meat_Steak_Grilled")),
        FSoftObjectPath(TEXT("/Game/Hyper/ResourcePack/Food/Apple_Food/Mesh/SM_Apple.SM_Apple")),
        FSoftObjectPath(TEXT("/Game/Hyper/ResourcePack/Food/Orange/Mesh/SM_Orange.SM_Orange"))
    };

    static void AttachWashFruit(USkeletalMeshComponent& Driver)
    {
        auto* Apple=Cast<UStaticMesh>(MealItems[4].ResolveObject());
        if (!Apple || Driver.GetBoneIndex(TEXT("hand_r"))==INDEX_NONE) return;
        const auto Bounds=Apple->GetBounds();
        if (Bounds.BoxExtent.GetMax()<.001) return;
        const double Scale=4.75/Bounds.BoxExtent.GetMax();
        // Midpoint of both grips in right hand space, sampled over the wash loop.
        const FVector Grip(-11.3,5.95,.77);
        auto* Fruit=NewObject<UStaticMeshComponent>(Driver.GetOwner());
        Fruit->SetupAttachment(&Driver,TEXT("hand_r"));
        Fruit->SetStaticMesh(Apple);
        Fruit->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Fruit->SetGenerateOverlapEvents(false);
        Fruit->SetCanEverAffectNavigation(false);
        Fruit->SetCastShadow(false);
        Fruit->SetRelativeScale3D(FVector(Scale));
        Fruit->SetRelativeLocation(Grip-Bounds.Origin*Scale);
        Fruit->RegisterComponent();
    }

    static void Serve(FPost& Post, AOrionOfficerQuarters& Room, AActor& Person)
    {
        if (!Room.DutySeats.IsValidIndex(Post.SeatIndex)) return;
        const FVector Seat=Room.DutySeats[Post.SeatIndex];
        const double Side=Post.Pose.GetUnitAxis(EAxis::X).Y;
        FVector Place(Seat.X,Seat.Y+Side*66.,0.);
        for (const auto& Prop : Room.Furnishings)
        {
            if (!Prop.Mesh) continue;
            const FName Model=Prop.Mesh->GetFName();
            if (Model!=TEXT("SM_OrionMessTable") && Model!=TEXT("SM_OrionEnlistedTable")) continue;
            const auto Top=Prop.Mesh->GetBoundingBox().TransformBy(Prop.Transform);
            if (!Top.IsInsideXY(Place)) continue;
            Place.Z=Top.Max.Z+.15;
            const auto SetItem=[&](int32 Item, FVector Offset, double Width, double Depth, double Height)
            {
                auto* ModelAsset=Cast<UStaticMesh>(MealItems[Item].ResolveObject());
                if (!ModelAsset) return false;
                const FBox B=ModelAsset->GetBoundingBox();
                const FVector Size=B.GetSize();
                if (Size.GetMin()<.001) return false;
                const bool Turn=(Width>Depth)!=(Size.X>Size.Y);
                const FVector Scale=FVector(Turn ? Depth : Width,Turn ? Width : Depth,Height)/Size;
                const FRotator Rotation(0.,(Turn ? 90. : 0.)+(Side<0. ? 180. : 0.),0.);
                const FVector Base(B.GetCenter().X,B.GetCenter().Y,B.Min.Z);
                auto* Part=NewObject<UStaticMeshComponent>(&Person);
                Part->SetupAttachment(Room.GetRootComponent());
                Part->SetStaticMesh(ModelAsset);
                Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Part->SetGenerateOverlapEvents(false);
                Part->SetCanEverAffectNavigation(false);
                Part->SetCastShadow(false);
                Part->SetRelativeTransform(FTransform(Rotation,Place+Offset-Rotation.RotateVector(Scale*Base),Scale));
                Part->RegisterComponent();
                return true;
            };
            if (!SetItem(0,FVector::ZeroVector,43.,29.,1.5)) return;
            SetItem(1,FVector(-17.*Side,0.,1.5),2.5,19.,.9);
            SetItem(2,FVector(10.*Side,5.*Side,1.5),11.,7.,5.);
            SetItem(3,FVector(-5.*Side,0.,1.5),15.,11.,2.);
            SetItem(4+Post.SeatIndex%2,FVector(10.*Side,-6.*Side,1.5),7.,7.,7.);
            return;
        }
    }

    static void Conversation(FPost& Post, double Now)
    {
        const double Duration=Post.SeatIndex<2 ? 9. : 13.;
        const double Turn=FMath::FloorToDouble(Now/Duration);
        Post.bAlternate=(int64(Turn)+Post.SeatIndex)%2!=0;
        Post.Driver->SetPlayRate(Post.bAlternate ? (Post.Activity==EActivity::Eat ? .68f : .35f) : 1.f);
        Post.ChangeAt=(Turn+1.)*Duration;
    }

    EBridgeKit BridgeKitFor(const AShipActor* Carrier)
    {
        // Use the station's ship, even when a visiting player belongs to a different empire.
        const auto* ShipData = Carrier ? Carrier->GetRuntimeShip() : nullptr;
        if (ShipData && ShipData->GetElement())
            if (const auto* Group = ShipData->GetElement()->GetCombatGroup())
                return Group->GetEmpire() == EEMPIRE_NAME::Marakan ? EBridgeKit::Marakan : EBridgeKit::Alliance;
        return Carrier && Carrier->IsA<ADragonShipActor>() ? EBridgeKit::Marakan : EBridgeKit::Alliance;
    }

    void RegisterPost(AOrionOfficerQuarters& Room, const FVector& Anchor, TArray<FPost>& Posts, const AShipActor* Carrier)
    {
        // Only the streamed command decks. Never infer a job from an ordinary cabin chair.
        if (Anchor.Z < 10899. || Anchor.Z > 19701.) return;
        FPost Post;
        Post.Room = &Room;
        Post.Anchor = Anchor;
        const auto Find = [&Room](FName Name)
        {
            return Room.Furnishings.FindByPredicate([Name](const FOrionQuarterProp& Prop)
                { return Prop.Mesh && Prop.Mesh->GetFName() == Name; });
        };
        const double Side = Anchor.Y > 0. ? 1. : -1.;
        // Watch duty belongs to the staffed bank, independent of storage furniture.
        const auto Near = [](double A, double B) { return FMath::Abs(A-B) < 1.; };
        const bool bWatchBank =
            (Near(Anchor.Z,19700.) && Near(FMath::Abs(Anchor.Y),2200.) &&
                (Near(Anchor.X,-70900.) || Near(Anchor.X,-69300.))) ||
            (Near(Anchor.Z,14545.) && Near(FMath::Abs(Anchor.Y),1100.) &&
                (Near(Anchor.X,2200.) || Near(Anchor.X,5600.)));
        if (Anchor.Equals(FVector(-55800,2000,10900), 1.) && Find(TEXT("Fenris_Engineering_Prop_ServerRack05_001")))
        {
            // Work at the end of the bank. The keypad reach is 49 cm at 127 cm height.
            Post.Pose = FTransform(FRotator(0,90,0), FVector(-310,30,0));
            Post.Activity = EActivity::Inspect;
        }
        else if (bWatchBank && Find(TEXT("Fenris_Bridge_Prop_Seat01_01")) &&
                 Find(TEXT("SM_OfficeDesk_V2")) && Find(TEXT("Fenris_Bridge_Prop_Monitor03_Screen_001")))
        {
            const auto* Seat = Find(TEXT("Fenris_Bridge_Prop_Seat01_01"));
            const FVector Forward = Seat->Transform.GetUnitAxis(EAxis::Y);
            const FVector Centre = Seat->Transform.TransformPosition(Seat->Mesh->GetBounds().Origin);
            // Keep the hips on the cushion. Controls are 58 cm forward of the seat centre.
            Post.Pose = FTransform(Forward.Rotation(), FVector(Centre.X,Centre.Y,0) + Forward*12.);
            Post.BridgeKit = BridgeKitFor(Carrier);
            Post.Activity = Anchor.Z > 19000. ? EActivity::Type :
                (Side > 0. ? EActivity::Read : EActivity::Track);
        }
        else if (FMath::Abs(Anchor.Z-10900.) < 1. && FMath::Abs(Anchor.X+35200.) < 1. &&
                 Find(TEXT("SM_OrionServiceRack")) && Find(TEXT("SM_OrionVerticalDisplay")))
        {
            Post.Pose = FTransform(FRotator(0,90*Side,0), FVector(0,-108*Side,0));
            Post.Activity = EActivity::Monitor;
        }
        else return;
        Posts.Add(MoveTemp(Post));
    }

    void UpdatePosts(TArray<FPost>& Posts, TConstArrayView<FVector> Walkers, double Now)
    {
        // Called by the existing interior refresh. Preload on approach, keep a
        // wider departure threshold and avoid spawning multiple MetaHumans at once.
        bool bSpawned = false;
        for (int32 I=Posts.Num()-1; I>=0; --I)
        {
            FPost& Post = Posts[I];
            auto* Room = Post.Room.Get();
            if (!Room)
            {
                Post.Release();
                Posts.RemoveAtSwap(I,1,EAllowShrinking::No);
                continue;
            }
            double Distance = MAX_dbl;
            const bool Dining=Post.SeatIndex!=INDEX_NONE;
            const bool Galley=Post.Activity==EActivity::Cook || Post.Activity==EActivity::Wash;
            const FVector Feet = Post.Anchor + (Dining || Galley ? Post.ShipOffset : Post.Pose.GetLocation());
            for (const FVector& Walker : Walkers)
                if (FMath::Abs(Walker.Z-Feet.Z) < 320.)
                    Distance = FMath::Min(Distance,FVector::DistSquared2D(Walker,Feet));
            if (Room->IsHidden() || Distance > FMath::Square(2000.))
            {
                Post.Release();
                continue;
            }
            if (auto* Driver = Post.Driver.Get())
            {
                const bool bVisible = Driver->GetOwner()->WasRecentlyRendered(.8f);
                if (Driver->IsComponentTickEnabled()!=bVisible) Driver->SetComponentTickEnabled(bVisible);
                if (Dining)
                {
                    if (bVisible && Now>=Post.ChangeAt) Conversation(Post,Now);
                }
                else if (bVisible && Now>=Post.ChangeAt && Post.Activity!=EActivity::Type && Post.Activity!=EActivity::Read && Post.Activity!=EActivity::Wash)
                {
                    auto* Next=Cast<UAnimSequence>(Motion(Post.Activity,!Post.bAlternate).ResolveObject());
                    if (Next && Next->GetPlayLength()>0.f && Next->GetSkeleton()==Driver->GetSkeletalMeshAsset()->GetSkeleton())
                    {
                        Post.bAlternate=!Post.bAlternate;
                        Play(Post,*Next,Now);
                    }
                    else Post.ChangeAt=Now+30.;
                }
                continue;
            }
            if (Now < Post.RetryAt) continue;
            static const TCHAR* const Diners[]={TEXT("Isaiah"),TEXT("Aera"),TEXT("Omari"),TEXT("Jelena"),
                TEXT("Zuri"),TEXT("Mateo"),TEXT("Asha"),TEXT("Lani")};
            const TCHAR* Name = Galley ? (Post.Activity==EActivity::Cook ? TEXT("Lani") : TEXT("Mateo")) : Dining ? Diners[Post.SeatIndex+(Post.Anchor.Y>0 ? 4 : 0)] : Post.Activity==EActivity::Inspect ? TEXT("Omari") :
                (Post.Anchor.Y>0 ? TEXT("Aera") : TEXT("Isaiah"));
            TOptional<FCommandOutfit> Command;
            if (Post.BridgeKit != EBridgeKit::None)
                Command.Emplace(Post.BridgeKit, FCString::Strcmp(Name, TEXT("Aera")) == 0);
            if (!Post.Assets)
            {
                const FString BP = FString::Printf(TEXT("/Game/OrionWardrobe/Assembled/MH_OrionPilot_%s/BP_MH_OrionPilot_%s"),Name,Name);
                TArray<FSoftObjectPath> Paths = {
                    Motion(Post.Activity,false),
                    FSoftObjectPath(BP+TEXT(".")+FPackageName::GetShortName(BP)+TEXT("_C")),
                    Galley ? FSoftObjectPath(TEXT("/Game/Cooking_Animation/Demo/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple")) :
                    Dining ? FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple")) :
                    FSoftObjectPath(TEXT("/Game/Space_Crew_Animation/Demo/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"))
                };
                Paths.AddUnique(Motion(Post.Activity,true));
                if (Post.Activity==EActivity::Wash) Paths.Add(MealItems[4]);
                if (Dining)
                {
                    for (int32 Item=0;Item<4;++Item) Paths.Add(MealItems[Item]);
                    Paths.Add(MealItems[4+Post.SeatIndex%2]);
                }
                if (Command)
                {
                    Paths.Add(Command->Suit);
                    Paths.Add(Command->Boots);
                    Paths.Add(Command->Material);
                    if (Command->Pins.IsValid()) Paths.Add(Command->Pins);
                    if (Command->Plate.IsValid()) Paths.Add(Command->Plate);
                }
                Post.Assets = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths);
                if (!Post.Assets) Post.RetryAt=Now+30.;
                continue;
            }
            if (bSpawned || Distance>FMath::Square(1450.) || !Post.Assets->HasLoadCompleted()) continue;
            auto* Clip = Cast<UAnimSequence>(Motion(Post.Activity,false).ResolveObject());
            auto* Mesh = Clip && Clip->GetPlayLength()>0.f ? Staff(*Room->GetRootComponent(),Post.Pose,Name,Galley ? TEXT("Cooking_Animation") : Dining ? nullptr : TEXT("Space_Crew_Animation"), {}, Command ? &Command.GetValue() : nullptr) : nullptr;
            bSpawned=true;
            if (!Mesh || !Mesh->GetSkeletalMeshAsset() || Clip->GetSkeleton()!=Mesh->GetSkeletalMeshAsset()->GetSkeleton())
            {
                if (Mesh) Mesh->GetOwner()->Destroy();
                Post.Assets.Reset();
                Post.RetryAt=Now+30.;
                continue;
            }
            Post.Driver=Mesh;
            if (auto* Duty=Mesh->GetOwner()->FindComponentByClass<UOrionDuty>())
            {
                Duty->Department=Galley ? TEXT("Service") : Dining ? TEXT("Crew") : Post.Activity==EActivity::Inspect ? TEXT("Engineering") : TEXT("Command");
                Duty->Rank=FCommandOutfit::WatchRank;
            }
            Post.bAlternate=false;
            Play(Post,*Clip,Now);
            if (Post.Activity==EActivity::Wash) AttachWashFruit(*Mesh);
            if (Dining)
            {
                Serve(Post,*Room,*Mesh->GetOwner());
                Mesh->SetPosition(Clip->GetPlayLength()*(.1f+.21f*Post.SeatIndex),false);
                Conversation(Post,Now);
            }
        }
    }
}
