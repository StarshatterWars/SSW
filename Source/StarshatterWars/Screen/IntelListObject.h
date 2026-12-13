// +----------------------------------------------------------------------+
// | UIntelListObject                                                     |
// +----------------------------------------------------------------------+
// | PURPOSE:                                                             |
// |   Data container for intel list entries.                             |
// +----------------------------------------------------------------------+

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "IntelListObject.generated.h"

class CombatEvent;

UCLASS()
class STARSHATTERWARS_API UIntelListObject : public UObject
{
	GENERATED_BODY()

public:
	static bool IsMailArtwork(const FString& Image);

	UPROPERTY() FString NewsTitle;
	UPROPERTY() FString NewsLocation;
	UPROPERTY() FString NewsSource;
	UPROPERTY() FString NewsDate;
	UPROPERTY() FString NewsInfoText;
	UPROPERTY() FString NewsImage;
	UPROPERTY() FString NewsAudio;

	UPROPERTY() FName FactionBriefingId;
	UPROPERTY() bool NewsVisited = false;

	// Link back to source event
	CombatEvent* EventPtr = nullptr;
};
