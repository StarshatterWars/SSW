#include "OrionPoseDatabaseCommandlet.h"

#if WITH_EDITOR
#include "Animation/AnimSequence.h"
#include "Misc/PackageName.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace
{
constexpr TCHAR SchemaPackage[] = TEXT("/Game/Orion/Movement/PSS_OrionLocomotion");
constexpr TCHAR DatabasePackage[] = TEXT("/Game/Orion/Movement/PSD_OrionLocomotion");

bool SaveOrionPoseAsset(UObject& Asset)
{
    UPackage* Package = Asset.GetOutermost();
    const FString Filename = FPackageName::LongPackageNameToFilename(Package->GetName(),
        FPackageName::GetAssetPackageExtension());
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    return UPackage::SavePackage(Package, &Asset, *Filename, Args);
}
}
#endif

int32 UOrionPoseDatabaseCommandlet::Main(const FString&)
{
#if WITH_EDITOR
    if (FPackageName::DoesPackageExist(SchemaPackage) || FPackageName::DoesPackageExist(DatabasePackage))
    {
        UE_LOG(LogTemp, Error, TEXT("Orion Pose Search assets already exist. The commandlet preserves authored assets."));
        return 1;
    }

    constexpr const TCHAR* ClipNames[] = {
        TEXT("Walk_Fwd"), TEXT("Walk_Right"), TEXT("Walk_Bwd"), TEXT("Walk_Left"),
        TEXT("Jog_Fwd"), TEXT("Jog_Right"), TEXT("Jog_Bwd"), TEXT("Jog_Left"),
        TEXT("Walk_Fwd_Start"), TEXT("Walk_Fwd_Stop"), TEXT("Jog_Fwd_Start"), TEXT("Jog_Fwd_Stop")
    };

    TArray<UAnimSequence*> Clips;
    USkeleton* Skeleton = nullptr;
    for (const TCHAR* Name : ClipNames)
    {
        const FString Path = FString::Printf(
            TEXT("/Game/Characters/Heroes/Mannequin/Animations/Locomotion/Unarmed/MM_Unarmed_%s.MM_Unarmed_%s"),
            Name, Name);
        UAnimSequence* Clip = LoadObject<UAnimSequence>(nullptr, *Path);
        if (!Clip || !Clip->GetSkeleton() || (Skeleton && Skeleton != Clip->GetSkeleton()))
        {
            UE_LOG(LogTemp, Error, TEXT("Missing or incompatible Orion locomotion clip: %s"), *Path);
            return 1;
        }
        Skeleton = Clip->GetSkeleton();
        Clips.Add(Clip);
    }

    const EObjectFlags Flags = RF_Public | RF_Standalone;
    UPoseSearchSchema* Schema = NewObject<UPoseSearchSchema>(CreatePackage(SchemaPackage),
        TEXT("PSS_OrionLocomotion"), Flags);
    Schema->AddSkeleton(Skeleton);
    Schema->AddDefaultChannels();

    UPoseSearchDatabase* Database = NewObject<UPoseSearchDatabase>(CreatePackage(DatabasePackage),
        TEXT("PSD_OrionLocomotion"), Flags);
    Database->Schema = Schema;
    for (UAnimSequence* Clip : Clips)
    {
        FPoseSearchDatabaseAnimationAsset Entry;
        Entry.AnimAsset = Clip;
        Database->AddAnimationAsset(Entry);
    }

    if (!SaveOrionPoseAsset(*Schema) || !SaveOrionPoseAsset(*Database))
    {
        UE_LOG(LogTemp, Error, TEXT("Could not save Orion Pose Search assets"));
        return 1;
    }

    UE_LOG(LogTemp, Display, TEXT("Created Orion locomotion Pose Search database with %d animation clips"),
        Database->GetNumAnimationAssets());
    return 0;
#else
    return 1;
#endif
}
