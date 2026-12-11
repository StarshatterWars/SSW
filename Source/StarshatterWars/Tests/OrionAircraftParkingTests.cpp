#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Hangar.h"
#include "Misc/AutomationTest.h"
#include "ShipDesign.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionAircraftParkingInventoryTest,
    "Starshatter.Presentation.Orion.ParkingInventory",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionAircraftParkingInventoryTest::RunTest(const FString&)
{
    ShipDesign Fighter;
    Hangar Inventory;
    if (!TestTrue(TEXT("Create a live squadron"), Inventory.CreateSquadron("Test", nullptr, &Fighter, 3, 1, nullptr, 1, 1)))
        return false;

    const HangarSlot* Reserve = Inventory.GetSlot(0, 0);
    const HangarSlot* Maintenance = Inventory.GetSlot(0, 1);
    const HangarSlot* Lost = Inventory.GetSlot(0, 2);
    TestTrue(TEXT("Stored fighter occupies its assigned berth"), Inventory.IsParked(Reserve));
    TestTrue(TEXT("Maintenance inventory still occupies a berth"), Inventory.IsParked(Maintenance));
    TestFalse(TEXT("A lost fighter leaves its berth empty"), Inventory.IsParked(Lost));
    TestFalse(TEXT("An unknown slot cannot produce an aircraft"), Inventory.IsParked(nullptr));
    TestTrue(TEXT("Transfer the real reserve airframe"), Inventory.TransferStoredReserve(0, 0));
    TestFalse(TEXT("Transferred aircraft does not remain on Orion"), Inventory.IsParked(Reserve));
    TestTrue(TEXT("Restore the reserve airframe to its original slot"), Inventory.TransferStoredReserve(0, 0, true));
    TestTrue(TEXT("Restored reserve becomes visible again"), Inventory.IsParked(Reserve));
    return true;
}

#endif
