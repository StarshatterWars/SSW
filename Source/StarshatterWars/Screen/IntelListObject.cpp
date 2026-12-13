// /*  Project nGenEx	Fractal Dev Games	Copyright (C) 2024. All Rights Reserved.	SUBSYSTEM:    SSW	FILE:         Game.cpp	AUTHOR:       Carlos Bott*/


#include "IntelListObject.h"
#include "Misc/Paths.h"

bool UIntelListObject::IsMailArtwork(const FString& Image)
{
    return FPaths::GetBaseFilename(Image.Replace(TEXT("\\"), TEXT("/")))
        .Equals(TEXT("m0-mail-icon"), ESearchCase::IgnoreCase);
}




