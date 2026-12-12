#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "TerrainHeightmap.h"

#include "Bitmap.h"
#include "HAL/FileManager.h"
#include "LegacyBitmapLoader.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerrainHeightmapParityTest, "Starshatter.Data.Terrain.NativeHeightmapParity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTerrainHeightmapParityTest::RunTest(const FString& Parameters)
{
    const FString Root = FPaths::ProjectContentDir() / TEXT("GameData/Galaxy");
    TArray<FString> Maps;
    IFileManager::Get().FindFilesRecursive(Maps, *Root, TEXT("terrain*.pcx"), true, false);
    Maps.RemoveAll([](const FString& Path)
    {
        const FString Leaf = FPaths::GetCleanFilename(Path);
        return Leaf != TEXT("terrain.pcx") && Leaf != TEXT("terrain_apron.pcx");
    });
    TestEqual(TEXT("All nine authored patches and aprons have sources"), Maps.Num(), 18);

    for (const FString& Source : Maps)
    {
        const bool bApron = FPaths::GetBaseFilename(Source).Equals(TEXT("terrain_apron"), ESearchCase::IgnoreCase);
        const FString Destination = TEXT("Heightmaps/") +
            FPaths::GetCleanFilename(FPaths::GetPath(Source)) + (bApron ? TEXT("_Apron.png") : TEXT(".png"));
        Bitmap Image;
        if (!TestTrue(Destination, TerrainHeightmap::Load(Destination, Image)))
            continue;

        int32 Width = 0;
        int32 Height = 0;
        TArray<FColor> Legacy;
        if (!TestTrue(Source, LegacyBitmapLoader::Load(Source, Width, Height, Legacy)) ||
            !TestEqual(Destination + TEXT(" width"), Image.Width(), Width) ||
            !TestEqual(Destination + TEXT(" height"), Image.Height(), Height))
            continue;

        int32 Differences = 0;
        for (int32 Index = 0; Index < Legacy.Num(); ++Index)
            Differences += Legacy[Index].R != Image.HiPixels()[Index].R;
        TestEqual(Destination + TEXT(" height sample mismatches"), Differences, 0);
        TestNull(TEXT("CPU heightmaps do not allocate a texture"), Image.GetTexture());
    }
    return true;
}
#endif
