// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatContextPicker.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"

#define LOCTEXT_NAMESPACE "NeoStack.ContextPickerPaths"

namespace NeoStackNativeChat
{
bool FNativeContextCapture::Same(const FNativeContextCapture& Other) const
{
	return Session.Equals(Other.Session, ESearchCase::CaseSensitive) && View == Other.View && Draft == Other.Draft
		&& Line == Other.Line && Begin == Other.Begin && Caret == Other.Caret && Query.Equals(Other.Query, ESearchCase::CaseSensitive);
}
bool FindNativeContextMention(const FString& Line, const FNativeContextCompletedMention& Completed, FNativeContextCapture& InOut)
{
	InOut.Query.Reset();
	if (InOut.Session.IsEmpty() || Line.Len() > ContextDraftLimit || InOut.Caret < 1 || InOut.Caret > Line.Len()) return false;
	const int32 First = FMath::Max(0, InOut.Caret - ContextQueryLimit - 1);
	for (int32 Index = InOut.Caret - 1; Index >= First; --Index)
	{
		if (Line[Index] != TEXT('@')) continue;
		if (Index > 0 && !FChar::IsWhitespace(Line[Index - 1])) return false; // email/address text
		if (Completed.Session.Equals(InOut.Session, ESearchCase::CaseSensitive) && Completed.View == InOut.View
			&& Completed.Line == InOut.Line && Completed.Begin == Index && !Completed.Text.IsEmpty()
			&& Line.Mid(Index, Completed.Text.Len()).Equals(Completed.Text, ESearchCase::CaseSensitive)) return false;
		const FString Query = Line.Mid(Index + 1, InOut.Caret - Index - 1);
		if (Query.Len() > ContextQueryLimit || Query.EndsWith(TEXT("  "))) return false;
		for (TCHAR Character : Query) if (Character < TEXT(' ') || Character == 0x7f) return false;
		InOut.Begin = Index; InOut.Query = Query; return true;
	}
	return false;
}
bool IsNativeContextPath(const FString& Path)
{
	if (Path.IsEmpty() || Path.Len() > ContextPathLimit || !(Path.Equals(TEXT("/Game"), ESearchCase::CaseSensitive) || Path.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive)
		|| Path.Equals(TEXT("Source"), ESearchCase::CaseSensitive) || Path.StartsWith(TEXT("Source/"), ESearchCase::CaseSensitive))) return false;
	for (TCHAR Character : Path)
		if (Character < TEXT(' ') || Character == 0x7f || Character == TEXT('\\') || Character == TEXT(':') || Character == TEXT('@')) return false;
	TArray<FString> Parts; Path.ParseIntoArray(Parts, TEXT("/"), false);
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
		if (Parts[Index] == TEXT(".") || Parts[Index] == TEXT("..") || (Parts[Index].IsEmpty() && Index != 0)) return false;
	return true;
}
FString NativeContextInsertion(const FNativeContextItem& Item)
{
	if (!IsNativeContextPath(Item.Path) || (Item.Kind != ENativeContextKind::Folder && Item.Kind != ENativeContextKind::Asset && Item.Kind != ENativeContextKind::File)) return {};
	return TEXT("@") + Item.Path + (Item.Kind == ENativeContextKind::Folder ? TEXT("/") : TEXT(" "));
}

namespace
{
FString DiskPath(const FString& Project, const FString& Virtual)
{
	return Virtual.StartsWith(TEXT("/Game"), ESearchCase::CaseSensitive)
		? Project / TEXT("Content") + Virtual.Mid(5) : Project / Virtual;
}
bool SafeDirectory(IPlatformFile& Files, const FString& Project, const FString& Virtual)
{
	if (!IsNativeContextPath(Virtual)) return false;
	FString Current = Project;
	const FString Relative = Virtual.StartsWith(TEXT("/Game"), ESearchCase::CaseSensitive) ? TEXT("Content") + Virtual.Mid(5) : Virtual;
	TArray<FString> Parts; Relative.ParseIntoArray(Parts, TEXT("/"), true);
	for (const FString& Part : Parts)
	{
		Current /= Part;
		if (Files.IsSymlink(*Current) == ESymlinkResult::Symlink || !Files.DirectoryExists(*Current)) return false;
	}
	return true;
}
bool EligibleFile(const FString& Path, bool Asset)
{
	const FString Ext = FPaths::GetExtension(Path).ToLower();
	return Asset ? Ext == TEXT("uasset") || Ext == TEXT("umap")
		: Ext == TEXT("h") || Ext == TEXT("hpp") || Ext == TEXT("c") || Ext == TEXT("cpp") || Ext == TEXT("cs") || Ext == TEXT("build") || Ext == TEXT("target");
}
}
FNativeContextPathSource::FNativeContextPathSource(FString InProject, FNativeContextLimits InLimits)
	: Project(MoveTemp(InProject)), Limits(InLimits)
{
	FPaths::NormalizeDirectoryName(Project);
	if (FPaths::IsRelative(Project) || Project.Len() > 2048) Project.Reset();
	Limits.Entries = FMath::Clamp(Limits.Entries, 1, 16384); Limits.Items = FMath::Clamp(Limits.Items, 1, 4096);
	Limits.Directories = FMath::Clamp(Limits.Directories, 1, 512); Limits.Characters = FMath::Clamp(Limits.Characters, 32, 1024 * 1024);
	Limits.Seconds = FMath::Clamp(Limits.Seconds, 0.001, 0.25);
}
void FNativeContextPathSource::Reset()
{
	Catalog = {}; Browse = {}; BrowseDirectory.Reset(); bCatalogReady = bBrowseReady = false;
}
FNativeContextResults FNativeContextPathSource::Scan(const FString& Directory, bool Recursive, TFunctionRef<bool()> Cancelled) const
{
	FNativeContextResults Result;
	if (Project.IsEmpty()) { Result.Notice = LOCTEXT("PathNotice1cc2132f3c", "The current project path is unavailable."); return Result; }
	auto& Files = FPlatformFileManager::Get().GetPlatformFile();
	TArray<FString> Pending;
	if (Directory.IsEmpty()) { Pending.Add(TEXT("/Game")); Pending.Add(TEXT("Source")); }
	else if (IsNativeContextPath(Directory)) Pending.Add(Directory);
	else { Result.Notice = LOCTEXT("PathNoticefb86b5bdda", "Browse /Game/ or Source/ inside this project."); return Result; }
	int32 Directories = 0, Characters = 0;
	const double Deadline = FPlatformTime::Seconds() + (Recursive ? Limits.Seconds : FMath::Min(0.04, Limits.Seconds));
	const int32 EntryLimit = Recursive ? Limits.Entries : FMath::Min(1024, Limits.Entries);
	auto Limited = [&] { Result.bLimited = true; return false; };
	while (!Pending.IsEmpty() && !Cancelled() && !Result.bLimited)
	{
		if (Directories >= Limits.Directories || FPlatformTime::Seconds() >= Deadline) { Limited(); break; }
		const FString Virtual = Pending.Pop(EAllowShrinking::No); ++Directories;
		if (!SafeDirectory(Files, Project, Virtual))
		{
			if (!Directory.IsEmpty()) Result.Notice = LOCTEXT("PathNotice6b2f750b78", "This folder is missing, unreadable or linked outside the browsable tree.");
			continue;
		}
		const FString Disk = DiskPath(Project, Virtual);
		const bool Complete = Files.IterateDirectoryStat(*Disk, [&](const TCHAR* Name, const FFileStatData& Stat)
		{
			if (Cancelled()) return false;
			if (Result.EntryVisits >= EntryLimit || FPlatformTime::Seconds() >= Deadline) return Limited();
			++Result.EntryVisits;
			if (!Stat.bIsValid || FCString::Strlen(Name) > Project.Len() + ContextPathLimit + 16 || Files.IsSymlink(Name) == ESymlinkResult::Symlink) return true;
			const FString Leaf = FPaths::GetCleanFilename(Name);
			if (Leaf.StartsWith(TEXT(".")) || Leaf == TEXT("Intermediate") || Leaf == TEXT("Binaries") || Leaf == TEXT("Saved")) return true;
			FString Path = Virtual / Leaf;
			if (!IsNativeContextPath(Path)) return true;
			const bool Asset = Virtual.StartsWith(TEXT("/Game"), ESearchCase::CaseSensitive);
			if (!Stat.bIsDirectory && !EligibleFile(Path, Asset)) return true;
			if (!Stat.bIsDirectory && Asset)
			{
				Path = FPaths::ChangeExtension(Path, TEXT(""));
				if (!FPackageName::IsValidLongPackageName(Path, false)) return true;
			}
			const int32 Copies = Stat.bIsDirectory && Recursive ? 2 : 1;
			if (Result.Items.Num() >= Limits.Items || int64(Characters) + int64(Path.Len()) * Copies > Limits.Characters) return Limited();
			Characters += Path.Len() * Copies;
			Result.Items.Add({Path, Stat.bIsDirectory ? ENativeContextKind::Folder : Asset ? ENativeContextKind::Asset : ENativeContextKind::File});
			if (Stat.bIsDirectory && Recursive)
			{
				if (Pending.Num() + Directories >= Limits.Directories) return Limited();
				Pending.Add(MoveTemp(Path));
			}
			return true;
		});
		if (!Complete && !Cancelled() && !Result.bLimited) Result.Notice = LOCTEXT("PathNotice18bc7811be", "Some project paths could not be read. Browse a specific folder or use Refresh paths.");
	}
	if (Cancelled()) return {};
	Result.Items.Sort([](const FNativeContextItem& A, const FNativeContextItem& B)
	{
		if ((A.Kind == ENativeContextKind::Folder) != (B.Kind == ENativeContextKind::Folder)) return A.Kind == ENativeContextKind::Folder;
		return A.Path.Compare(B.Path, ESearchCase::CaseSensitive) < 0;
	});
	return Result;
}
FNativeContextResults FNativeContextPathSource::Query(const FString& Query, TFunctionRef<bool()> Cancelled)
{
	FNativeContextResults Result;
	if (Query.Len() > ContextQueryLimit || Cancelled()) return Result;
	if (Query.IsEmpty())
	{
		Result.Items = {{TEXT("/Game"), ENativeContextKind::Folder}, {TEXT("Source"), ENativeContextKind::Folder}};
		return Result;
	}
	const bool IsBrowse = Query.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) || Query.StartsWith(TEXT("Source/"), ESearchCase::CaseSensitive);
	FString Filter = Query;
	const FNativeContextResults* Source = nullptr;
	if (IsBrowse)
	{
		int32 Slash = INDEX_NONE; Query.FindLastChar(TEXT('/'), Slash);
		const FString Directory = Query.Left(Slash); Filter = Query.Mid(Slash + 1);
		if (!IsNativeContextPath(Directory)) { Result.Notice = LOCTEXT("PathNoticefb86b5bdda", "Browse /Game/ or Source/ inside this project."); return Result; }
		if (!bBrowseReady || !BrowseDirectory.Equals(Directory, ESearchCase::CaseSensitive))
		{
			auto Next = Scan(Directory, false, Cancelled);
			if (Cancelled()) return {};
			Result.EntryVisits = Next.EntryVisits;
			Browse = MoveTemp(Next); BrowseDirectory = Directory; bBrowseReady = true;
		}
		Source = &Browse;
	}
	else
	{
		if (!bCatalogReady)
		{
			auto Next = Scan({}, true, Cancelled);
			if (Cancelled()) return {};
			Result.EntryVisits = Next.EntryVisits;
			Catalog = MoveTemp(Next); bCatalogReady = true; ++Builds;
		}
		Source = &Catalog;
	}
	Result.bLimited = Source->bLimited; Result.Notice = Source->Notice;
	for (const auto& Item : Source->Items)
	{
		if (Cancelled()) return {};
		const FString& Haystack = Item.Path;
		const int32 SearchFrom = IsBrowse ? BrowseDirectory.Len() + 1 : 0;
		if (!Filter.IsEmpty() && Haystack.Find(Filter, ESearchCase::IgnoreCase, ESearchDir::FromStart, SearchFrom) == INDEX_NONE) continue;
		if (Result.Items.Num() == ContextResultLimit) { Result.bLimited = true; break; }
		Result.Items.Add(Item);
	}
	if (Result.bLimited && Result.Notice.IsEmpty()) Result.Notice = LOCTEXT("PathNotice5e342826e5", "Showing a bounded set of paths. Type a name or browse /Game/ or Source/ to narrow it.");
	return Result;
}
}

#undef LOCTEXT_NAMESPACE
