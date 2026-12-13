#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "OrionKeypadLockComponent.h"
#include "OrionDoorIdentificationPanel.h"
#include "ScopedTestWorldContext.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionKeypadLockTest, "Starshatter.Presentation.Orion.KeypadLock",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionKeypadLockTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Panel = World->SpawnActor<AOrionDoorIdentificationPanel>();
    auto* Lock = Panel->FindComponentByClass<UOrionKeypadLockComponent>();
    if (!TestNotNull(TEXT("Identification panel owns a native lock"), Lock))
        return false;

    int32 Grants = 0;
    auto Grant = [&] { ++Grants; return true; };
    TestFalse(TEXT("No tick required"), Lock->PrimaryComponentTick.bCanEverTick);
    Lock->SetEntry(TEXT("0000"));
    TestFalse(TEXT("Unassigned panels cannot grant access"), Lock->TryUnlock(Grant));
    TestFalse(TEXT("Short codes rejected"), Lock->Configure(TEXT("01-2")));
    TestFalse(TEXT("Long codes rejected"), Lock->Configure(TEXT("01-234")));
    TestTrue(TEXT("Leading zero preserved"), Lock->Configure(TEXT("P01-23")));
    TestFalse(TEXT("No negative input"), Lock->AppendDigit(-1));
    TestFalse(TEXT("Only individual digits"), Lock->AppendDigit(10));
    Lock->SetEntry(TEXT("01"));
    TestFalse(TEXT("Incomplete input"), Lock->TryUnlock(Grant));
    Lock->AppendDigit(2);
    Lock->AppendDigit(4);
    TestFalse(TEXT("Wrong code"), Lock->TryUnlock(Grant));
    TestEqual(TEXT("Receiver untouched"), Grants, 0);
    for (int32 Digit : {0, 1, 2, 3})
        Lock->AppendDigit(Digit);
    TestTrue(TEXT("Receiver can consume a single grant"), Lock->TryUnlock([&]
    {
        TestFalse(TEXT("Unlocked while handling grant"), Lock->IsLocked());
        TestFalse(TEXT("Cannot enter more digits during callback"), Lock->AppendDigit(1));
        TestFalse(TEXT("Nested calls refused"), Lock->TryUnlock(Grant));
        return Grant();
    }));
    TestTrue(TEXT("Automatic relock"), Lock->IsLocked());
    TestFalse(TEXT("Grant cannot replay"), Lock->TryUnlock(Grant));
    TestEqual(TEXT("Exactly one interaction"), Grants, 1);
    Lock->SetEntry(TEXT("0123"));
    TestFalse(TEXT("Receiver refusal propagates"), Lock->TryUnlock([] { return false; }));
    TestTrue(TEXT("Relocked after refusal"), Lock->IsLocked());
    Lock->SetEntry(TEXT("0123"));
    Lock->Configure(TEXT("4567"));
    TestTrue(TEXT("Reassignment clears entry"), Lock->GetEntry().IsEmpty());
    return true;
}
#endif
