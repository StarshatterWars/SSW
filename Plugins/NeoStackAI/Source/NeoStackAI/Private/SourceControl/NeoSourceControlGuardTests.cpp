#include "SourceControl/NeoSourceControlGuard.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoSourceControlMemoryPackageTest,
	"NeoStack.SourceControl.MemoryPackageRefusal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoSourceControlMemoryPackageTest::RunTest(const FString& Parameters)
{
	// /Memory is a valid long package root, but has no filesystem mapping.
	// LongPackageNameToFilename fatally errors on these streamed PIE packages.
	const FString Name = TEXT("/Memory/UEDPIE_0_TestMap_InstanceOf_/Game/__ExternalActors__/TestMap/Camera");
	const auto Result = FNeoSourceControlGuard::PreparePackageNameForEdit(Name);
	TestFalse(TEXT("Memory package is refused"), Result.bSuccess);
	TestEqual(TEXT("Specific refusal"), Result.ErrorCode, FString(TEXT("package_has_no_disk_path")));
	TestTrue(TEXT("No invented filename"), Result.Filename.IsEmpty());
	TestEqual(TEXT("Original package retained"), Result.PackageName, Name);
	UPackage* RuntimePackage = CreatePackage(*FString::Printf(
		TEXT("/Memory/NeoStackSourceControl_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	RuntimePackage->SetPackageFlags(PKG_PlayInEditor);
	const auto RuntimeResult = FNeoSourceControlGuard::PreparePackageForEdit(RuntimePackage);
	TestTrue(TEXT("Actual PIE package supports runtime edits"), RuntimeResult.bSuccess);
	TestEqual(TEXT("Runtime action"), RuntimeResult.Action, FString(TEXT("pie_runtime_package")));
	TestTrue(TEXT("PIE never fabricates disk filename"), RuntimeResult.Filename.IsEmpty());
	TestFalse(TEXT("Guard leaves runtime package clean"), RuntimePackage->IsDirty());
	RuntimePackage->ClearPackageFlags(PKG_PlayInEditor);
	const auto UnflaggedResult = FNeoSourceControlGuard::PreparePackageForEdit(RuntimePackage);
	TestFalse(TEXT("Memory prefix alone cannot bypass gate"), UnflaggedResult.bSuccess);
	return true;
}
#endif
