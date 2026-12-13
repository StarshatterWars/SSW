#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFileEnumerationTest,"Starshatter.Audit.F22.FileEnumeration",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFileEnumerationTest::RunTest(const FString& Parameters)
{
    const FString Root=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Automation/P2Music"));
    const FString A=Root/TEXT("Flight-loop.ogg"),B=Root/TEXT("Sub/Combat-loop.ogg"),C=Root/TEXT("ignore.txt");
    IFileManager::Get().MakeDirectory(*(Root/TEXT("Sub")),true);
    FFileHelper::SaveStringToFile(TEXT("fixture"),*A);FFileHelper::SaveStringToFile(TEXT("fixture"),*B);FFileHelper::SaveStringToFile(TEXT("fixture"),*C);
    ON_SCOPE_EXIT {IFileManager::Get().Delete(*A);IFileManager::Get().Delete(*B);IFileManager::Get().Delete(*C);};
    TArray<FString> Files;
    IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*.ogg"), true, false);
    Files.Sort();
    TestEqual(TEXT("Recursive filter discovers root and nested tracks"), Files.Num(), 2);
    TestTrue(TEXT("Paths resolve to both authored locations"), Files.Contains(A) && Files.Contains(B));
    Files.Reset();
    IFileManager::Get().FindFiles(Files, *(Root / TEXT("*.ogg")), true, false);
    TestEqual(TEXT("Nonrecursive filter excludes child folder"), Files.Num(), 1);
    return true;
}
#endif
