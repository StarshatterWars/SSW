#pragma once
#include "CoreMinimal.h"

class Ship;
class Sim;
class SimRegion;
class UAudioComponent;
class USoundBase;

// Lifetime is the local mission presentation, never the simulation worker.
class FStationPA : public TSharedFromThis<FStationPA>
{
public:
    static bool HasSharedCalls();
    static void Update(TSharedPtr<FStationPA>& Current, UWorld& World, Ship* Host,
        bool bGround, bool bWalking, bool bBriefing);
    static TArray<FString> Transit(const FString& Origin, const FString& Destination,
        bool bFromGround, bool bToGround);
    ~FStationPA();

private:
    void Start(UWorld& World, Sim& Simulation, Ship& Carrier, FName Setting);
    void Transfer(const Ship& Subject, const SimRegion& From, const SimRegion& To);
    void Schedule(float Delay);
    void Speak();
    void Load(const FString& Cue, bool bBed);

    TWeakObjectPtr<UWorld> Context;
    TWeakObjectPtr<UAudioComponent> Ambience;
    TWeakObjectPtr<UAudioComponent> Voice;
    FDelegateHandle TransferHandle;
    FTimerHandle Timer;
    FName SettingId;
    FString Bank, CarrierKey;
    const Ship* HostIdentity = nullptr;
    Sim* Source = nullptr;
    TArray<FString> Pending;
    TArray<int32> Order;
    int32 Last = 0;
    uint32 VoiceGeneration = 0;
    bool bBusy = false;
};
