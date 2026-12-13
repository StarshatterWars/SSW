// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatToolNavigation.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatToolNavigation"

namespace NeoStackNativeChat
{
namespace ToolNavigationPrivate
{
bool Exact(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
bool Identity(const FString& Id, bool bEmpty = false)
{
 if (Id.Len() > 512 || (!bEmpty && Id.IsEmpty())) return false;
 for (int32 Index=0; Index<Id.Len(); ++Index)
 {
  const uint32 C=uint32(Id[Index]); if (C < 32 || C == 127) return false;
  if (sizeof(TCHAR)==2 && C>=0xd800 && C<=0xdbff)
  { if (++Index>=Id.Len() || uint32(Id[Index])<0xdc00 || uint32(Id[Index])>0xdfff) return false; }
  else if (sizeof(TCHAR)==2 && C>=0xdc00 && C<=0xdfff) return false;
 }
 return true;
}
FString Label(const FString& Value, int32 Limit)
{
 FString Result = Value.Left(Limit);
 if (!Result.IsEmpty() && uint32(Result[Result.Len()-1]) >= 0xd800 && uint32(Result[Result.Len()-1]) <= 0xdbff) Result.LeftChopInline(1);
 Result.ReplaceInline(TEXT("\r"), TEXT(" ")); Result.ReplaceInline(TEXT("\n"), TEXT(" "));
 return Result;
}
int32 Find(const FNativeToolNavigationData& Data, const FString& Id)
{
 return Data.Tools.IndexOfByPredicate([&](const FNativeRecordedTool& Node) { return Exact(Node.Id, Id); });
}
}
FNativeToolNavigationData BuildNativeToolNavigation(const TArray<FTranscriptDocument::FPart>& Parts, int32 RootPart)
{
 using namespace ToolNavigationPrivate;
 FNativeToolNavigationData Result;
 if (Parts.Num() > NativeToolNavigationPartLimit)
 { Result.Notice = LOCTEXT("NavigationNotice0", "Child navigation is unavailable for this large message. Expand its recorded tools in the transcript."); return Result; }
 if (!Parts.IsValidIndex(RootPart)) { Result.Notice = LOCTEXT("NavigationNotice1", "This recorded tool is no longer available."); return Result; }
 bool bLimited = false, bInvalid = false;
 for (int32 Index = 0; Index < Parts.Num(); ++Index)
 {
  const auto& Part = Parts[Index];
  if (Part.Type != EACPContentBlockType::ToolCall && Part.Type != EACPContentBlockType::ToolResult) continue;
  if (!Identity(Part.ToolId) || !Identity(Part.ParentToolId, true)) { bInvalid = true; continue; }
  int32 NodeIndex = Find(Result, Part.ToolId);
  if (NodeIndex == INDEX_NONE)
  {
   if (Result.Tools.Num() == NativeToolNavigationNodeLimit) { bLimited = true; continue; }
   NodeIndex = Result.Tools.AddDefaulted(); Result.Tools[NodeIndex].Id = Part.ToolId;
  }
  auto& Node = Result.Tools[NodeIndex];
  if (Index == RootPart) Result.Root = NodeIndex;
  if (Part.Type == EACPContentBlockType::ToolCall)
  {
   if (Node.CallPart != INDEX_NONE) Node.Refusal = LOCTEXT("NavigationNotice2", "Duplicate recorded tool ID; navigation is unavailable.");
   else { Node.CallPart = Index; Node.ParentId = Part.ParentToolId; Node.Name = Label(Part.ToolName, 128); }
  }
  else
  {
   if (Node.ResultPart != INDEX_NONE) Node.Refusal = LOCTEXT("NavigationNotice3", "Multiple recorded results have this ID; navigation is unavailable.");
   else Node.ResultPart = Index;
  }
 }
 // Result pairing and graph checks are bounded by the admitted 64-node catalog.
 // A missing parent is not invented. Cycles and ambiguous ancestors are refused.
 for (auto& Node : Result.Tools)
 {
  if (Node.ResultPart != INDEX_NONE)
  {
   const auto& Output = Parts[Node.ResultPart];
   if (Node.CallPart == INDEX_NONE) { Node.ParentId = Output.ParentToolId; Node.Name = Label(Output.ToolName, 128); }
   else if (!Output.ParentToolId.IsEmpty() && !Exact(Output.ParentToolId, Node.ParentId)) Node.Refusal = LOCTEXT("NavigationNotice4", "Recorded parent identities disagree; navigation is unavailable.");
   Node.Status = Label(Output.ToolStatus, 64); Node.bSuccess = Output.bSuccess;
  }
  else if (Node.CallPart != INDEX_NONE) Node.Status = Label(Parts[Node.CallPart].ToolStatus, 64);
 }
 for (int32 Index = 0; Index < Result.Tools.Num(); ++Index)
 {
  TSet<int32> Seen; int32 At = Index;
  while (At != INDEX_NONE)
  {
   if (Seen.Contains(At)) { Result.Tools[Index].Refusal = LOCTEXT("NavigationNotice5", "Cyclic recorded parent relationship; navigation is unavailable."); break; }
   Seen.Add(At);
   const auto& Node = Result.Tools[At];
   if (!Node.Refusal.IsEmpty()) { Result.Tools[Index].Refusal = Node.Refusal; break; }
   At = Node.ParentId.IsEmpty() ? INDEX_NONE : Find(Result, Node.ParentId);
  }
 }
 if (bLimited) Result.Notice = LOCTEXT("NavigationNotice6", "Child navigation includes the first 64 recorded tools. Expand other tools in the transcript.");
 if (bInvalid) { const FText Invalid = LOCTEXT("UnsafeIdentities", "Some recorded identities cannot be navigated safely."); Result.Notice = Result.Notice.IsEmpty() ? Invalid : FText::Join(FText::AsCultureInvariant(TEXT("\n")), FFormatOrderedArguments{Result.Notice, Invalid}); }
 if (!Result.Tools.IsValidIndex(Result.Root)) Result.Notice = LOCTEXT("NavigationNotice7", "This tool cannot be identified in the bounded recorded snapshot. Expand it in the transcript.");
 return Result;
}
TArray<int32> NativeRecordedChildren(const FNativeToolNavigationData& Data, int32 Parent)
{
 using namespace ToolNavigationPrivate;
 TArray<int32> Result;
 if (!Data.Tools.IsValidIndex(Parent)) return Result;
 for (int32 Index = 0; Index < Data.Tools.Num(); ++Index)
  if (Data.Tools[Index].CallPart != INDEX_NONE && Exact(Data.Tools[Index].ParentId, Data.Tools[Parent].Id)) Result.Add(Index);
 return Result;
}
FNativeToolNavigationContext::FNativeToolNavigationContext(FNativeToolNavigationData InData) : Data(MoveTemp(InData)), Current(Data.Root) {}
bool FNativeToolNavigationContext::Admitted()
{
 const auto KeepAlive = AsShared(); const auto Predicate = IsCurrent;
 if (bStopped || bChecking) return false;
 TGuardValue<bool> Guard(bChecking, true);
 return !bStopped && Predicate && Predicate() && !bStopped;
}
bool FNativeToolNavigationContext::ReadIndex(int32 Index, FNativeToolDetailSnapshot& Out)
{
 using namespace ToolNavigationPrivate;
 const auto KeepAlive = AsShared(); const uint64 Before = Serial;
 if (bReading) return false;
 TGuardValue<bool> Guard(bReading, true);
 if (!Data.Tools.IsValidIndex(Index) || !Data.Tools[Index].Refusal.IsEmpty() || !Admitted() || Serial != Before) return false;
 const auto Reader = Read; const auto Target = Data.Tools[Index]; FNativeToolDetailSnapshot Candidate;
 if (!Reader || !Reader(Target, Candidate) || !Admitted() || Serial != Before) return false;
 if (!Exact(Candidate.Id, Target.Id)) return false;
 Candidate.ChildCount = NativeRecordedChildren(Data, Index).Num(); Out = MoveTemp(Candidate); return true;
}
bool FNativeToolNavigationContext::ReadCurrent(FNativeToolDetailSnapshot& Out) { return ReadIndex(Current, Out); }
bool FNativeToolNavigationContext::Visit(int32 ChildIndex, FNativeToolDetailSnapshot& Out)
{
 const auto KeepAlive = AsShared();
 if (ChildIndex == Current || Trail.Contains(ChildIndex) || Trail.Num() >= NativeToolNavigationNodeLimit || !Children().Contains(ChildIndex)) return false;
 const int32 Previous = Current;
 if (!ReadIndex(ChildIndex, Out)) return false;
 Trail.Add(Previous); Current = ChildIndex; Page = 0; ++Serial; return true;
}
bool FNativeToolNavigationContext::Back(FNativeToolDetailSnapshot& Out)
{
 const auto KeepAlive = AsShared();
 if (!CanBack()) return false;
 const int32 Previous = Trail.Last();
 if (!ReadIndex(Previous, Out)) return false;
 Trail.Pop(EAllowShrinking::No); Current = Previous; Page = 0; ++Serial; return true;
}
bool FNativeToolNavigationContext::ChangePage(int32 Direction)
{
 const auto KeepAlive = AsShared();
 const uint64 Before = Serial;
 if (bReading || (Direction != -1 && Direction != 1) || !Admitted() || Serial != Before) return false;
 const int32 Last = FMath::Max(0, (Children().Num()-1) / NativeToolNavigationPageSize);
 const int32 Next = FMath::Clamp(Page + Direction, 0, Last);
 if (Next == Page) return false;
 Page = Next; ++Serial; return true;
}
void FNativeToolNavigationContext::Stop() { const auto KeepAlive = AsShared(); bStopped = true; ++Serial; IsCurrent = {}; Read = {}; }
}

#undef LOCTEXT_NAMESPACE
