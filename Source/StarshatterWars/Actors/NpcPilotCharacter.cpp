#include "NpcPilotCharacter.h"

ANpcPilotCharacter::ANpcPilotCharacter()
{
    AutoPossessPlayer = EAutoReceiveInput::Disabled;
    AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
}
