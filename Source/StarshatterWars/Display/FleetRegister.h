#pragma once
#include "CoreMinimal.h"
enum class EIntel : uint8;
enum class EEMPIRE_NAME : uint8;
class UGameInstance;
class UTexture2D;
class CombatUnit;
class Ship;

namespace FleetRegister
{
    EEMPIRE_NAME PilotEmpire(UGameInstance* Game);
    bool Visible(bool OwnEmpire, EIntel Intel);
    FString ClassList(EEMPIRE_NAME Empire, FName Design);
    FName Crest(EEMPIRE_NAME Empire, const FString& Name, const FString& Number, const FString& Design);
    FName Crest(CombatUnit* Unit);
    FName Squadron(EEMPIRE_NAME Empire, int32 Id, const FString& Name, bool Allied);
    struct FCarrierPanel
    {
        FString Label;
        FName Crest;
        FName Insignia;
    };
    FCarrierPanel CarrierPanel(const Ship* Host=nullptr);
    UTexture2D* LoadCrest(FName Key);
}
