#include "AwardCeremonyVoice.h"

#include "AudioRouting.h"
#include "GameStructs.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Sound/SoundBase.h"

namespace
{
    using AwardCeremonyVoice::FRecording;

    FString Key(const FString& Faction, bool bRank, int32 Id)
    {
        return FString::Printf(TEXT("%s/%s/%d"), *Faction, bRank ? TEXT("rank") : TEXT("medal"), Id);
    }

    const TMap<FString, FRecording>& Recordings()
    {
        static const TMap<FString, FRecording> Entries = []
        {
            TMap<FString, FRecording> Out;
            FString Text;
            TSharedPtr<FJsonObject> Root;
            if (!FFileHelper::LoadFileToString(Text, *(FPaths::ProjectContentDir() / TEXT("GameData/Awards/ceremony_voices.json"))) ||
                !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root)
                return Out;

            const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
            if (!Root->TryGetArrayField(TEXT("recordings"), Rows))
                return Out;

            for (const auto& Entry : *Rows)
            {
                const auto Row = Entry->AsObject();
                FString Faction, Type, Caption, Sound;
                int32 Id = INDEX_NONE;
                if (!Row || !Row->TryGetStringField(TEXT("faction"), Faction) ||
                    !Row->TryGetStringField(TEXT("type"), Type) ||
                    !Row->TryGetNumberField(TEXT("id"), Id) || Id < 0 ||
                    !Row->TryGetStringField(TEXT("text"), Caption) || Caption.IsEmpty() ||
                    !Row->TryGetStringField(TEXT("sound"), Sound) || !Sound.StartsWith(TEXT("/Game/Audio/Awards/")) ||
                    (Type != TEXT("rank") && Type != TEXT("medal")))
                    continue;

                Out.Add(Key(Faction, Type == TEXT("rank"), Id),
                    FRecording{MoveTemp(Caption), TSoftObjectPtr<USoundBase>(FSoftObjectPath(Sound))});
            }
            return Out;
        }();
        return Entries;
    }
}

const AwardCeremonyVoice::FRecording* AwardCeremonyVoice::Find(EEMPIRE_NAME Empire, bool bRank, int32 Id)
{
    if (Empire == EEMPIRE_NAME::Terellian)
        return Recordings().Find(Key(TEXT("Alliance"), bRank, Id));
    if (Empire == EEMPIRE_NAME::Marakan)
        return Recordings().Find(Key(TEXT("Marakan"), bRank, Id));
    return nullptr;
}

UAudioComponent* AwardCeremonyVoice::Play(UObject* Context, EEMPIRE_NAME Empire, bool bRank, int32 Id)
{
    const FRecording* Recording = Find(Empire, bRank, Id);
    if (!Recording)
        return nullptr;
    USoundBase* Sound = Recording->Sound.LoadSynchronous();
    if (!Sound || Sound->GetDuration() <= 0.f)
        return nullptr;
    UAudioComponent* Audio = SSWAudioRouting::Play2D(Context, Sound, EStarshatterAudioChannel::Voice);
    if (Audio)
        UE_LOG(LogTemp, Display, TEXT("[AwardCeremony] Playing %s"), *Recording->Sound.ToString());
    return Audio;
}
