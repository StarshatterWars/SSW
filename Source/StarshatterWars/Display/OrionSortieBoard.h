#pragma once

#include "CoreMinimal.h"

class UGameInstance;

struct FSortieRow
{
    FString Pilot;
    int32 Kills;
    int32 Sorties;
};

TArray<FSortieRow> ReadOrionSortieBoard(int AlliedIFF, UGameInstance* Instance);

class Ship;
TArray<FString> ReadOrionSectorOOB(Ship& Observer);
