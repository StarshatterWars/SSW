// Copyright 2026 Betide Studio. All Rights Reserved.

#include "NSAIEpicToolsetsSettings.h"

UNSAIEpicToolsetsSettings::UNSAIEpicToolsetsSettings()
{
	CategoryName = TEXT("Plugins");
	SectionName = TEXT("NeoStack Epic Toolsets");
	SkillWriteFolders = { TEXT("/Game/Skills") };
	SandboxNamePrefix = TEXT("neostack-");
}

TArray<FString> UNSAIEpicToolsetsSettings::GetNormalisedSkillWriteFolders() const
{
	TArray<FString> Result;
	for (FString Folder : SkillWriteFolders)
	{
		Folder.TrimStartAndEndInline();
		Folder.ReplaceInline(TEXT("\\"), TEXT("/"));
		if (Folder.IsEmpty())
		{
			continue;
		}
		if (!Folder.StartsWith(TEXT("/")))
		{
			Folder = TEXT("/") + Folder;
		}
		while (Folder.Len() > 1 && Folder.EndsWith(TEXT("/")))
		{
			Folder.LeftChopInline(1);
		}
		Result.AddUnique(Folder);
	}
	return Result;
}

bool UNSAIEpicToolsetsSettings::IsSkillFolderAllowed(const FString& InFolder) const
{
	FString Folder = InFolder;
	Folder.TrimStartAndEndInline();
	Folder.ReplaceInline(TEXT("\\"), TEXT("/"));
	while (Folder.Len() > 1 && Folder.EndsWith(TEXT("/")))
	{
		Folder.LeftChopInline(1);
	}
	if (Folder.IsEmpty() || !Folder.StartsWith(TEXT("/")))
	{
		return false;
	}
	for (const FString& Allowed : GetNormalisedSkillWriteFolders())
	{
		if (Folder.Equals(Allowed, ESearchCase::IgnoreCase)
			|| Folder.StartsWith(Allowed + TEXT("/"), ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}
