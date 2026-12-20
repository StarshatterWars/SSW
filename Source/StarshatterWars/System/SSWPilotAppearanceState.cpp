#include "SSWPilotAppearanceState.h"

#include "../Actors/OrionArmorVariants.h"
#include "../Util/GameStructs.h"
#include "../Util/OrionPilotAppearance.h"
#include "Misc/ConfigCacheIni.h"

namespace
{
bool IsAppearanceScalar(float Value)
{
    return Value == -1.f || (FMath::IsFinite(Value) && Value >= 0.f && Value <= 1.f);
}

bool IsSupportedPilotBody(FName Preset, FName Sex)
{
    if (Sex != TEXT("M") && Sex != TEXT("F") && !Sex.IsNone())
        return false;
    if (Preset.IsNone())
        return true;

    return (Sex != TEXT("F") && OrionPilotAppearance::BodyPresets(false).Contains(Preset))
        || (Sex != TEXT("M") && OrionPilotAppearance::BodyPresets(true).Contains(Preset));
}

bool IsSupportedPilotOutfit(FName Outfit)
{
    if (Outfit.IsNone() || Outfit==OrionArmorVariants::FlightSuit || OrionArmorVariants::FindPack(Outfit))
        return true;
    for (const TCHAR* Color : OrionArmorVariants::Colors)
        if (Outfit == OrionArmorVariants::IdForColor(Color))
            return true;
    return false;
}
}

FSSWPilotAppearanceState FSSWPilotAppearanceState::FromProfile(const FS_PlayerGameInfo& Profile)
{
    FSSWPilotAppearanceState Result;
    Result.SchemaVersion = 1;
    Result.BodyPreset = Profile.PilotBodyPreset;
    Result.Sex = Profile.PilotSex;
    Result.Height = Profile.PilotBodyHeight;
    Result.Build = Profile.PilotBodyBuild;
    Result.IrisHue = Profile.PilotFaceHair.IrisHue;
    Result.SkinDetail = Profile.PilotFaceHair.SkinDetail;
    Result.HairMelanin = Profile.PilotFaceHair.HairMelanin;
    Result.HairRedness = Profile.PilotFaceHair.HairRedness;
    Result.bShaved = Profile.PilotFaceHair.bShaved;
    Result.bDutyUniform = Profile.bOrionDutyJumpsuit;
    if (!Result.bDutyUniform && (Profile.EquippedArmorVariant==OrionArmorVariants::FlightSuit || Profile.OwnedClothing.Contains(Profile.EquippedArmorVariant)))
        Result.Outfit = Profile.EquippedArmorVariant;
    return Result;
}

bool FSSWPilotAppearanceState::IsValid() const
{
    return SchemaVersion == 1 && IsSupportedPilotBody(BodyPreset, Sex)
        && FMath::IsFinite(Height) && Height >= .96f && Height <= 1.04f
        && FMath::IsFinite(Build) && Build >= .96f && Build <= 1.04f
        && IsAppearanceScalar(IrisHue) && IsAppearanceScalar(SkinDetail)
        && IsAppearanceScalar(HairMelanin) && IsAppearanceScalar(HairRedness)
        && (!bDutyUniform || Outfit.IsNone()) && IsSupportedPilotOutfit(Outfit);
}

bool FSSWPilotAppearanceState::ReadFromConfig(const FConfigFile& Config)
{
    constexpr const TCHAR* PilotAppearanceSection = TEXT("PilotAppearance");
    FSSWPilotAppearanceState Candidate;
    int32 Version = 0;
    if (!Config.GetInt(PilotAppearanceSection, TEXT("SchemaVersion"), Version) || Version != 1)
        return false;
    Candidate.SchemaVersion = 1;

    FString Value;
    if (Config.GetString(PilotAppearanceSection, TEXT("BodyPreset"), Value)) Candidate.BodyPreset = FName(*Value);
    if (Config.GetString(PilotAppearanceSection, TEXT("Sex"), Value)) Candidate.Sex = FName(*Value);
    if (Config.GetString(PilotAppearanceSection, TEXT("Outfit"), Value)) Candidate.Outfit = FName(*Value);
    Config.GetFloat(PilotAppearanceSection, TEXT("Height"), Candidate.Height);
    Config.GetFloat(PilotAppearanceSection, TEXT("Build"), Candidate.Build);
    Config.GetFloat(PilotAppearanceSection, TEXT("IrisHue"), Candidate.IrisHue);
    Config.GetFloat(PilotAppearanceSection, TEXT("SkinDetail"), Candidate.SkinDetail);
    Config.GetFloat(PilotAppearanceSection, TEXT("HairMelanin"), Candidate.HairMelanin);
    Config.GetFloat(PilotAppearanceSection, TEXT("HairRedness"), Candidate.HairRedness);
    Config.GetBool(PilotAppearanceSection, TEXT("Shaved"), Candidate.bShaved);
    Config.GetBool(PilotAppearanceSection, TEXT("DutyUniform"), Candidate.bDutyUniform);
    if (!Candidate.IsValid())
        return false;

    *this = Candidate;
    return true;
}

void FSSWPilotAppearanceState::WriteToConfig(FConfigFile& Config) const
{
    constexpr const TCHAR* PilotAppearanceSection = TEXT("PilotAppearance");
    Config.SetString(PilotAppearanceSection, TEXT("SchemaVersion"), *FString::FromInt(SchemaVersion));
    Config.SetString(PilotAppearanceSection, TEXT("BodyPreset"), *BodyPreset.ToString());
    Config.SetString(PilotAppearanceSection, TEXT("Sex"), *Sex.ToString());
    Config.SetString(PilotAppearanceSection, TEXT("Outfit"), *Outfit.ToString());
    Config.SetFloat(PilotAppearanceSection, TEXT("Height"), Height);
    Config.SetFloat(PilotAppearanceSection, TEXT("Build"), Build);
    Config.SetFloat(PilotAppearanceSection, TEXT("IrisHue"), IrisHue);
    Config.SetFloat(PilotAppearanceSection, TEXT("SkinDetail"), SkinDetail);
    Config.SetFloat(PilotAppearanceSection, TEXT("HairMelanin"), HairMelanin);
    Config.SetFloat(PilotAppearanceSection, TEXT("HairRedness"), HairRedness);
    Config.SetBool(PilotAppearanceSection, TEXT("Shaved"), bShaved);
    Config.SetBool(PilotAppearanceSection, TEXT("DutyUniform"), bDutyUniform);
}
