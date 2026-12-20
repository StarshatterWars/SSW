#pragma once

#include "CoreMinimal.h"

class UGameInstance;
class Ship;
class SVerticalBox;
struct FOrionPilotRecord;

struct FSortieRow
{
    FString Pilot;
    FString Callsign;
    FString Rank;
    FString Fighter;
    FString Squadron;
    FString Status;
    int32 Kills = 0;
    int32 Sorties = 0;
    bool bPlayer = false;
};

TArray<FSortieRow> ReadOrionSortieBoard(const Ship& Carrier, UGameInstance* Instance);
TArray<FString> ReadOrionRosterSquadrons();
TSoftClassPtr<class ANpcPilotCharacter> ResolveOrionNpcPilotCharacter(FName Callsign);
FName ResolveOrionNpcPilotCallsignForPresenter(const FString& Presenter);
FText ResolveOrionNpcPilotName(FName Callsign);
FName ResolveOrionNpcSquadron(FName Callsign);
FName ResolveOrionNpcPilotCallsign(const Ship& Fighter, UGameInstance* Instance);

void FillOrionRosterTable(SVerticalBox& Table, TConstArrayView<FSortieRow> Rows, bool bPopup = false);
bool RecordOrionPilotOutcome(UGameInstance& Instance, FName Callsign, const FOrionPilotRecord& Outcome);
void SaveOrionSortieHistory(Ship& Carrier, UGameInstance& Instance);
void RecordOrionFighterLoss(Ship& Fighter, UGameInstance& Instance);
TArray<FString> ReadOrionSectorOOB(Ship& Observer);
