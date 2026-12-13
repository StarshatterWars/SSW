// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "ACPSessionManager.h"
#include "Misc/AutomationTest.h"
#include "HAL/PlatformTime.h"

namespace NeoStackDiagnostic
{
// Game-thread-only receipt. The manager callback owns only value state, never
// a latent command or AutomationTest pointer that can die during cancellation.
class FSessionRetirement
{
 struct FReceipt { bool Done=false, Success=false; FString Error; };
 TSharedPtr<FReceipt> Receipt;
 FString Session;
 double Deadline=0;
 bool Reported=false;
public:
 void Begin(const FString& Id)
 {
  if (Receipt) return;
  Session=Id; Receipt=MakeShared<FReceipt>(); Deadline=FPlatformTime::Seconds()+90.;
  if (Id.IsEmpty() || !FACPSessionManager::Get().GetActiveSession(Id)) { Receipt->Done=true; Receipt->Success=true; return; }
  FString Error; const auto OwnedReceipt=Receipt;
  if (!FACPSessionManager::Get().RequestCloseSession(Id,[OwnedReceipt](bool Success,const FString& Message)
   { OwnedReceipt->Success=Success; OwnedReceipt->Error=Message; OwnedReceipt->Done=true; },Error))
  { Receipt->Done=true; Receipt->Success=false; Receipt->Error=Error; }
 }
 // True means the wait ended, not that retirement succeeded. Failure is always
 // reported explicitly; a timeout cannot turn a retained owner into success.
 bool Poll(FAutomationTestBase& Test)
 {
  if (!Receipt) return false;
  if (!Receipt->Done && FPlatformTime::Seconds()<Deadline) return false;
  if (!Reported)
  {
   Reported=true;
   if (!Receipt->Done) Test.AddError(TEXT("Timed out awaiting durable diagnostic session retirement: ")+Session);
   else if (!Receipt->Success) Test.AddError(TEXT("Diagnostic session retirement failed: ")+Session+TEXT(": ")+Receipt->Error);
   else if (!Session.IsEmpty() && FACPSessionManager::Get().GetActiveSession(Session))
   { Receipt->Success=false; Test.AddError(TEXT("Close acknowledged but diagnostic session remains active: ")+Session); }
  }
  return true;
 }
 bool Succeeded() const { return Receipt && Receipt->Done && Receipt->Success; }
};
}
#endif
