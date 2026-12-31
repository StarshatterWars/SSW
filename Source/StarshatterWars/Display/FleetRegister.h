#pragma once
#include "CoreMinimal.h"
enum class EIntel : uint8;
enum class EEMPIRE_NAME : uint8;
class UGameInstance;
class UTexture2D;
class CombatUnit;

namespace FleetRegister
{
    EEMPIRE_NAME PilotEmpire(UGameInstance* Game);
    bool Visible(bool OwnEmpire, EIntel Intel);
    FString ClassList(EEMPIRE_NAME Empire, FName Design);
    FName Crest(EEMPIRE_NAME Empire, const FString& Name, const FString& Number, const FString& Design);
    FName Crest(CombatUnit* Unit);
    FName Squadron(EEMPIRE_NAME Empire, int32 Id, const FString& Name, bool Allied);
    UTexture2D* LoadCrest(FName Key);
}
