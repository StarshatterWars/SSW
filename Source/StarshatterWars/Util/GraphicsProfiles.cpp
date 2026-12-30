#include "GraphicsProfiles.h"
#include "Engine/Engine.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/IConsoleManager.h"
namespace SSWGraphicsProfiles
{
namespace
{
    int32 SurfaceUsers=0;
    bool ClassicEverywhere=false;
    bool ExplicitLumen=false;

    void UpdateLighting()
    {
        // Rebuilding cached shadow draws is expensive. Switch only on a change
        // of lighting model, never when crossing a doorway or switching cameras.
        static const FName Tag(TEXT("SSWClassicLighting"));
        static bool WasClassic=false;
        static bool WasOpen=false;
        const bool Open=SurfaceUsers>0 && !ExplicitLumen;
        const bool ClassicNow=ClassicEverywhere || Open;
        auto Override=[](const TCHAR* Name,int32 Value,bool Enable,bool Limit=false)
        {
            auto* Var=IConsoleManager::Get().FindConsoleVariable(Name);
            if (!Var) return;
            if (!Enable)
                Var->Unset(ECVF_SetByGameOverride,Tag);
            else if ((Var->GetFlags() & ECVF_SetByMask)<ECVF_SetByGameOverride &&
                     (!Limit || Var->GetInt()>Value))
                Var->Set(Value,ECVF_SetByGameOverride,Tag);
        };
        if (ClassicNow!=WasClassic)
        {
            Override(TEXT("r.Lumen.DiffuseIndirect.Allow"),0,ClassicNow);
            Override(TEXT("r.Shadow.Virtual.Enable"),0,ClassicNow);
            Override(TEXT("r.Shadow.CSM.MaxCascades"),3,ClassicNow,true);
            Override(TEXT("r.Shadow.MaxCSMResolution"),2048,ClassicNow,true);
            // Negative AO levels mean automatic. Respect an explicit zero.
            auto* AO=IConsoleManager::Get().FindConsoleVariable(TEXT("r.AmbientOcclusionLevels"));
            if (!ClassicNow || (AO && AO->GetInt()!=0))
                Override(TEXT("r.AmbientOcclusionLevels"),1,ClassicNow);
            WasClassic=ClassicNow;
        }
        if (Open!=WasOpen)
        {
            Override(TEXT("r.AllowOcclusionQueries"),0,Open);
            Override(TEXT("r.GTSyncType"),1,Open);
            WasOpen=Open;
#if WITH_DEV_AUTOMATION_TESTS
            if (FParse::Param(FCommandLine::Get(),TEXT("JanekApronProbe")))
            {
                auto Value=[](const TCHAR* Name)
                {
                    auto* CVar=IConsoleManager::Get().FindConsoleVariable(Name);
                    return CVar ? CVar->GetInt() : -99;
                };
                UE_LOG(LogTemp,Display,TEXT("SurfaceLighting active=%d GI=%d VSM=%d queries=%d sync=%d AO=%d"),
                    int32(Open),Value(TEXT("r.Lumen.DiffuseIndirect.Allow")),Value(TEXT("r.Shadow.Virtual.Enable")),
                    Value(TEXT("r.AllowOcclusionQueries")),Value(TEXT("r.GTSyncType")),Value(TEXT("r.AmbientOcclusionLevels")));
            }
#endif
        }
    }
}
int32 PreferredPreset()
{
    int32 Selected=INDEX_NONE;
    if (FParse::Value(FCommandLine::Get(),TEXT("SSWGraphicsPreset="),Selected)
        && Selected>=0 && Selected<Count) return Selected;
    if (GConfig && GConfig->GetInt(TEXT("Starshatter.Video"),TEXT("GraphicsPreset"),Selected,GGameUserSettingsIni))
        return Selected>=0 && Selected<Count ? Selected : INDEX_NONE;
    return DefaultPreset;
}
void SetSurfaceActive(bool Active)
{
    check(IsInGameThread());
    if (!Active && !ensure(SurfaceUsers>0)) return;
    SurfaceUsers+=Active ? 1 : -1;
    UpdateLighting();
}
const FProfile& Get(int32 Index)
{
    // Immutable numeric policy only; no command-line or UObject access at static init.
    static const FProfile Profiles[] = {
        {TEXT("INTEGRATED GRAPHICS"),{1,2,0,2,0,0,0,0,0},75,30,.45f,true},
        {TEXT("LOW"),{1,2,1,2,1,1,0,0,0},90,60,.65f},
        {TEXT("MEDIUM"),{2,2,2,2,2,2,1,1,1},100,60,.8f},
        {TEXT("HIGH"),{3,3,3,3,3,3,3,3,2},100,0,1},
        {TEXT("ULTRA"),{3,3,3,3,3,3,3,3,3},100,0,1},
        {TEXT("CLASSIC LIGHTING"),{3,3,3,3,3,3,1,1,2},100,0,1,true}
    };
    return Profiles[FMath::Clamp(Index,0,Count-1)];
}
FIntPoint OutputSize(FIntPoint Requested)
{
    return FIntPoint(FMath::Max(1920,Requested.X),FMath::Max(1080,Requested.Y));
}
void ApplyToRuntime(int32 Index)
{
    const auto& Profile=Get(Index);
    if(auto* Settings=GEngine?GEngine->GetGameUserSettings():nullptr)
    {
        Settings->SetViewDistanceQuality(Profile.Quality[0]);Settings->SetAntiAliasingQuality(Profile.Quality[1]);
        Settings->SetShadowQuality(Profile.Quality[2]);Settings->SetTextureQuality(Profile.Quality[3]);
        Settings->SetVisualEffectQuality(Profile.Quality[4]);Settings->SetPostProcessingQuality(Profile.Quality[5]);
        Settings->SetGlobalIlluminationQuality(Profile.Quality[6]);Settings->SetReflectionQuality(Profile.Quality[7]);Settings->SetFoliageQuality(Profile.Quality[8]);
        Settings->SetScreenResolution(OutputSize(Settings->GetScreenResolution()));
        Settings->SetResolutionScaleValueEx(Profile.RenderPercent);Settings->SetFrameRateLimit(Profile.FrameLimit);
        Settings->ApplySettings(false);
    }
    if(auto* AA=IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod")))AA->Set(Index<2?2:4,ECVF_SetByGameSetting);
    ApplyVisualBudget(Profile);
}
void ApplyVisualBudget(int32 Index)
{
    ApplyVisualBudget(Get(Index));
}
void ApplyVisualBudget(const FProfile& Profile)
{
    ClassicEverywhere=Profile.ClassicLighting;
    ExplicitLumen=!ClassicEverywhere && Profile.Quality[6]>=2;
    UpdateLighting();
    const auto Set=[](const TCHAR* Name,float Value)
    {
        // Classic and enclosed rooms can already own a tagged override.
        // Apply the preset only when Unreal accepts game-setting priority.
        auto* Variable=IConsoleManager::Get().FindConsoleVariable(Name);
        if (Variable && (Variable->GetFlags() & ECVF_SetByMask)<=ECVF_SetByGameSetting)
            Variable->Set(Value,ECVF_SetByGameSetting);
    };
    Set(TEXT("r.Lumen.DiffuseIndirect.Allow"),Profile.Quality[6]>=2?1.f:0.f);
    Set(TEXT("r.Lumen.Reflections.Allow"),Profile.Quality[7]>=2?1.f:0.f);
    Set(TEXT("fx.Niagara.QualityLevel"),float(Profile.Quality[4]));
    Set(TEXT("fx.NiagaraGlobalSpawnCountScale"),Profile.ParticleScale);
    Set(TEXT("r.ParticleLODBias"),Profile.Quality[4]==0?2.f:Profile.Quality[4]==1?1.f:0.f);
    Set(TEXT("r.MaterialQualityLevel"),Profile.Quality[4]<2?0.f:1.f);
    // These affect presentation only; no simulation, OOB, collision or sensor pruning.
}
}
