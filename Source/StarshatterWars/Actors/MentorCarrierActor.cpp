#include "MentorCarrierActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "FlightDeck.h"
#include "Ship.h"
#include "UObject/ConstructorHelpers.h"

AVarkeshCarrierActor::AVarkeshCarrierActor()
{
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Hull(TEXT("/Game/Models/Varkesh/SM_Varkesh.SM_Varkesh"));
    HullMesh->SetStaticMesh(Hull.Object);
    FitDoors(true);
}
