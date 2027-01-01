
#include "RadioVox.h"
#include "RadioBanks.h"
#include "PilotRadioCalls.h"
#include "Misc/PackageName.h"
#include "Sim.h"
#include "Ship.h"
#include "Engine/GameInstance.h"
#include "StarshatterPlayerSubsystem.h"
#include "OrionSortieBoard.h"
#include "AudioRouting.h"
#include "RadioView.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundBase.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/World.h"
#include "Containers/Ticker.h"
#include "UObject/WeakObjectPtr.h"

namespace
{
    TWeakObjectPtr<UObject> RadioWorldContext;
    FString PhraseKey(const FString& Phrase)
    {
        FString Key;
        for (TCHAR C : Phrase.ToLower()) Key.AppendChar(FChar::IsAlnum(C) ? C : TCHAR('_'));
        return Key;
    }
    // Resolve the speaker first. A Sound Cue can vary readings within that bank.
    USoundBase* PilotSound(const FString& Package)
    {
        const auto Load = [](const FString& Path) -> USoundBase*
        {
            if (!FPackageName::DoesPackageExist(Path)) return nullptr;
            const FString Object = Path + TEXT(".") + FPackageName::GetShortName(Path);
            return LoadObject<USoundBase>(nullptr, *Object);
        };
        if (USoundBase* Cue = Load(Package + TEXT("_Cue"))) return Cue;
        return Load(Package);
    }

    const TMap<FString,FString>& PhrasePaths()
    {
        // Literal pointers are constant-initialized data, not thousands of
        // FString constructors expanded into this function by the compiler.
        struct FPhrasePathEntry
        {
            const TCHAR* Key;
            const TCHAR* Path;
        };
        static const FPhrasePathEntry Entries[] = {
#include "RadioAudioAssets.inl"
#include "RadioAdditionalAssets.inl"
        };
        static const TMap<FString, FString> Paths = []()
        {
            TMap<FString, FString> Result;
            Result.Reserve(UE_ARRAY_COUNT(Entries));
            for (const FPhrasePathEntry& Entry : Entries)
                Result.Add(FString(Entry.Key), FString(Entry.Path));
            return Result;
        }();
        return Paths;
    }
}

class RadioVoxController
{
public:
    List<RadioVox> Queue;
    FTSTicker::FDelegateHandle TickHandle;
    RadioVoxController()
    {
        TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
        {
            UWorld* World = RadioWorldContext.IsValid() ? RadioWorldContext->GetWorld() : nullptr;
            if (!World || World->IsPaused()) return true;
            if (Queue.size() && !Queue.first()->Update()) delete Queue.removeIndex(0);
            return true;
        }), 0.02f);
    }
    ~RadioVoxController() { FTSTicker::GetCoreTicker().RemoveTicker(TickHandle); Queue.destroy(); }
    bool Add(RadioVox* Vox)
    {
        if (!Vox || Vox->PhraseAssets.IsEmpty() || Queue.size() >= 16) return false;
        Queue.append(Vox); return true;
    }
};
static RadioVoxController* RadioAudioController = nullptr;

void RadioVox::Initialize(UObject* WorldContext)
{
    if (WorldContext) RadioWorldContext = WorldContext;
    if (!RadioAudioController) RadioAudioController = new RadioVoxController;
}
void RadioVox::Close()
{
    delete RadioAudioController; RadioAudioController = nullptr; RadioWorldContext.Reset();
}
void RadioVox::DiscardMessages() { if (RadioAudioController) RadioAudioController->Queue.destroy(); }
static int ResolvePilotBank(const Ship* Sender, int Fallback, unsigned Ready)
{
    if (!Sender || !RadioWorldContext.IsValid() || Sender->IsStarship()) return Fallback;
    UWorld* World = RadioWorldContext->GetWorld();
    UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
    if (!Instance || !IsInGameThread()) return Fallback;
    const auto* Players = Instance->GetSubsystem<UStarshatterPlayerSubsystem>();
    FString Preset;
    if (Sim::GetSim() && Sender == Sim::GetSim()->GetPlayerShip())
    {
        if (!Players || !Players->HasLoaded()) return Fallback;
        const FName Body = Players->GetPlayerInfo().PilotBodyPreset;
        Preset = Body.IsNone() ? FString(TEXT("Pilot")) : Body.ToString();
    }
    else
    {
        const FName Callsign = ResolveOrionNpcPilotCallsign(*Sender,Instance);
        if (Callsign.IsNone()) return Fallback;
        Preset=ResolveOrionNpcPilotCharacter(Callsign).ToSoftObjectPath().GetAssetName();
        if (!Preset.RemoveFromStart(TEXT("BP_MH_OrionPilot_"))) return Fallback;
        Preset.RemoveFromEnd(TEXT("_C"));
    }
    static const TCHAR* const Presets[] = {TEXT("Zuri"),TEXT("Aera"),TEXT("Isaiah"),TEXT("Omari"),TEXT("Mateo"),TEXT("Jelena"),TEXT("Lani"),TEXT("Asha"),TEXT("Jorge"),TEXT("Pilot"),TEXT("Kelvin"),TEXT("Sook-ja"),TEXT("Sunita"),TEXT("Trey"),TEXT("Bruce"),TEXT("Vivian")};
    for (int32 I=0; I<UE_ARRAY_COUNT(Presets); ++I)
        if ((Ready & (1u<<(I+1))) && Preset.Equals(Presets[I], ESearchCase::IgnoreCase))
            return I+1;
    return Fallback;
}

int SSWRadioBanks::VoiceFor(const Ship* Sender, int Fallback)
{
    return ResolvePilotBank(Sender, Fallback, Imported);
}

void RadioVox::PilotCall(const Ship* Pilot, int Call)
{
    if (!IsInGameThread() || !Pilot || !Sim::GetSim() || Pilot != Sim::GetSim()->GetPlayerShip()
        || Pilot->IsDead() || Pilot->IsDying() || Pilot->GetEMCON() < 2
        || Call < 0 || Call >= PilotRadio::Count) return;

    const auto& Line = PilotRadio::Calls[Call];
    const int Bank = ResolvePilotBank(Pilot, SSWRadioBanks::Select(Pilot->GetIdentity(), false, Pilot->GetElementIndex()), ~0u);
    const FString Key(ANSI_TO_TCHAR(Line.Key));
    const FString Package = FString::Printf(TEXT("/Game/Audio/Vox/Pilots/%d/%s"), Bank, *Key);
    if (RadioAudioController)
    {
        if (auto* Sound = PilotSound(Package))
        {
            auto Voice = MakeUnique<RadioVox>(Bank, TCHAR_TO_UTF8(*FString::FromInt(Bank)), Line.Caption);
            Voice->SetHUDSource(1);
            Voice->PhraseAssets.Emplace(Sound);
            if (Voice->Start()) { (void)Voice.Release(); return; }
        }
    }
    RadioView::Message(Line.Caption, 1);
}

RadioVox::RadioVox(int n, const char* p, const char* m) : path(p), message(m), index(0), channel(n) {}
RadioVox::~RadioVox()
{
    if (PlayingAudio.IsValid()) { PlayingAudio->Stop(); PlayingAudio->DestroyComponent(); }
    PlayingAudio.Reset(); PhraseAssets.Empty();
}
bool RadioVox::AddPhrase(const char* Key)
{
    if (!Key || !*Key) return false;
    FString Name = PhraseKey(ANSI_TO_TCHAR(Key));
    // Legacy command text and the imported recording occasionally differ.
    if (Name == TEXT("bracket")) Name = TEXT("bracket_target");
    if (Name == TEXT("wave_off___runway_is_closed")) Name = TEXT("wave_off_-_runway_is_closed");
    const FString Lookup = FString(ANSI_TO_TCHAR(path.data())) + TEXT("|") + Name;
    auto Append = [this](const FString* AssetPath)
    {
        if (!AssetPath) return false;
        USoundBase* Sound = AssetPath->StartsWith(TEXT("/Game/Audio/Vox/Pilots/"))
            ? PilotSound(FPackageName::ObjectPathToPackageName(*AssetPath))
            : LoadObject<USoundBase>(nullptr, **AssetPath);
        if (!Sound) return false;
        PhraseAssets.Emplace(Sound);
        return true;
    };
    if (FCStringAnsi::Strcmp(path.data(),"ATIS")==0)
    {
        const FString Package=TEXT("/Game/Audio/ATIS/")+Name;
        if(!FPackageName::DoesPackageExist(Package)) return false;
        const FString Asset=Package+TEXT(".")+Name;
        return Append(&Asset);
    }
    // Prefer a complete take. Assemble new calls from one speaker only.
    if (const FString* Whole = PhrasePaths().Find(Lookup)) return Append(Whole);
    const FString Bank = FString(ANSI_TO_TCHAR(path.data())) + TEXT("|");
    const bool Intro = Name.RemoveFromStart(TEXT("this_is_"));
    FString Suffix;
    if (!PhrasePaths().Contains(Bank + Name))
    {
        int32 Split;
        if (Name.FindLastChar(TEXT('_'),Split))
        {
            const FString Tail = Name.Mid(Split+1);
            if (Tail == TEXT("leader") || Tail == TEXT("flight") || Tail.IsNumeric())
            {
                Suffix=Tail;
                Name.LeftInline(Split);
            }
        }
    }
    const FString* First = PhrasePaths().Find(Bank + Name);
    const FString* Second = nullptr;
    if (!First)
    {
        // Generated merchant names pair a prefix with a suffix, either may be multiword.
        for (int32 I=1; I+1<Name.Len(); ++I)
        {
            if (Name[I]!=TEXT('_')) continue;
            First=PhrasePaths().Find(Bank+Name.Left(I));
            Second=PhrasePaths().Find(Bank+Name.Mid(I+1));
            if (First && Second) break;
            First=nullptr;
        }
        if (!First || !Second) return false;
    }
    const int32 Before = PhraseAssets.Num();
    if ((!Intro || Append(PhrasePaths().Find(Bank + TEXT("this_is")))) &&
        Append(First) && (!Second || Append(Second)) &&
        (Suffix.IsEmpty() || Append(PhrasePaths().Find(Bank + Suffix)))) return true;
    PhraseAssets.SetNum(Before,EAllowShrinking::No);
    return false;
}
bool RadioVox::Start() { return RadioAudioController && RadioWorldContext.IsValid() && RadioAudioController->Add(this); }
bool RadioVox::Update()
{
    if (message.length()) { RadioView::Message(message.data(), HUDSource); message = ""; }
    if (PlayingAudio.IsValid())
    {
        if (PlayingAudio->IsPlaying()) return true;
        PlayingAudio->DestroyComponent(); PlayingAudio.Reset();
    }
    while (index < PhraseAssets.Num())
    {
        USoundBase* Sound = PhraseAssets[index++].Get();
        if (!Sound || !RadioWorldContext.IsValid()) continue;
        UAudioComponent* Audio = UGameplayStatics::CreateSound2D(RadioWorldContext.Get(), Sound,
            1.f, 1.f, 0.f, nullptr, false, false);
        if (!Audio) continue;
        SSWAudioRouting::Route(Audio,EStarshatterAudioChannel::Voice);
        Audio->bIsUISound = false;
        Audio->Play();
        PlayingAudio.Reset(Audio);
        return true;
    }
    return false;
}
