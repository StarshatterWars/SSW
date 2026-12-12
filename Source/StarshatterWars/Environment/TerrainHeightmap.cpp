#include "TerrainHeightmap.h"

#include "Bitmap.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

bool TerrainHeightmap::Load(const FString& GalaxyRelativePath, Bitmap& Destination)
{
    const FString CatalogRoot = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("GameData/Galaxy"));
    FString Path = CatalogRoot / GalaxyRelativePath;
    if (!FPaths::IsRelative(GalaxyRelativePath) || !FPaths::CollapseRelativeDirectories(Path) ||
        !FPaths::IsUnderDirectory(Path, CatalogRoot) || !FPaths::GetExtension(Path).Equals(TEXT("png"), ESearchCase::IgnoreCase))
        return false;

    TArray64<uint8> Compressed;
    FImage Image;
    if (!FFileHelper::LoadFileToArray(Compressed, *Path, FILEREAD_Silent) ||
        !FImageUtils::DecompressImage(Compressed.GetData(), Compressed.Num(), Image) || Image.Format != ERawImageFormat::G16 || Image.NumSlices != 1 ||
        Image.SizeX < 1 || Image.SizeY < 1 || int64(Image.SizeX) * Image.SizeY > 16 * 1024 * 1024)
        return false;

    // The terrain geometry and collision queries share these CPU samples.
    // Authored PNGs encode each original 8-bit red value exactly as value * 257.
    TArray<FColor> Pixels;
    Pixels.SetNumUninitialized(Image.SizeX * Image.SizeY);
    const TArrayView64<const uint16> Samples = static_cast<const FImage&>(Image).AsG16();
    for (int32 Index = 0; Index < Pixels.Num(); ++Index)
    {
        const uint8 Height = static_cast<uint8>((uint32(Samples[Index]) + 128) / 257);
        Pixels[Index] = FColor(Height, Height, Height);
    }
    Destination.SetCPUImage(Image.SizeX, Image.SizeY, Pixels.GetData(), Bitmap::BMP_SOLID, false);
    return true;
}
