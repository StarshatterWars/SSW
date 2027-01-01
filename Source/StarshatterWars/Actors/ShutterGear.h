#pragma once
#include "CoreMinimal.h"
#include "ShutterGear.generated.h"

class USoundWave;
class UAudioComponent;
class USceneComponent;

enum class EShutterCue : uint8 { Silent, Open, Close, OpenStop, ClosedStop };

struct FShutterMotionAudio
{
    double Last = 0.;
    int32 Direction = 0;
    TWeakObjectPtr<UAudioComponent> Voice;

    EShutterCue Advance(double Opening)
    {
        const double Next = FMath::Clamp(Opening, 0., 1.);
        if (Next == Last) return EShutterCue::Silent;
        const int32 Sign = Next > Last ? 1 : -1;
        Last = Next;
        if (Next == 0. || Next == 1.)
        {
            Direction = 0;
            return Next == 1. ? EShutterCue::OpenStop : EShutterCue::ClosedStop;
        }
        if (Sign == Direction) return EShutterCue::Silent;
        Direction = Sign;
        return Sign > 0 ? EShutterCue::Open : EShutterCue::Close;
    }
};

USTRUCT()
struct FShutterGear
{
    GENERATED_BODY()
    void LoadInConstructor();
    void Move(int32 Lane, double Opening, USceneComponent& Frame, const FVector& LocalCenter);
private:
    UPROPERTY() TObjectPtr<USoundWave> Open;
    UPROPERTY() TObjectPtr<USoundWave> Close;
    UPROPERTY() TObjectPtr<USoundWave> OpenStop;
    UPROPERTY() TObjectPtr<USoundWave> ClosedStop;
    TMap<int32, FShutterMotionAudio> Lanes;
};
