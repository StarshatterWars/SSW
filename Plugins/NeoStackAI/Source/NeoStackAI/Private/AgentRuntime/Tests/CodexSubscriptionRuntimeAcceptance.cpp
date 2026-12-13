// Copyright 2026 Betide Studio. All Rights Reserved.
// Explicit opt-in: the person running this diagnostic must confirm managed
// Codex is already logged in immediately before running. Ordinary session
// startup follows the normal auth policy and can itself authenticate if that
// precondition is false or changes.
// This diagnostic admits the explicit ChatGPT request only after account evidence.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentService.h"
#include "ACPAgentManager.h"
#include "ACPSettings.h"
#include "ACPSessionManager.h"
#include "AgentRuntime/RegistryAgentSetup.h"
#include "AgentRuntime/AgentRuntimeService.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "AgentRuntime/Tests/OwnedDiagnosticSessionRetirement.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
TSharedPtr<FJsonObject> SubscriptionObject(const FString& Text)
{ TSharedPtr<FJsonObject> Value; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Value); return Value; }
TSharedPtr<FJsonObject> SubscriptionChild(const TSharedPtr<FJsonObject>& Value,const TCHAR* Name)
{ const TSharedPtr<FJsonObject>* Child=nullptr; return Value && Value->TryGetObjectField(Name,Child) ? *Child : nullptr; }
bool SubscriptionString(const TSharedPtr<FJsonObject>& Value,const TCHAR* Field,const TCHAR* Expected)
{ FString Text; return Value && Value->TryGetStringField(Field,Text) && Text.Equals(Expected,ESearchCase::CaseSensitive); }
bool SubscriptionFlag(const TSharedPtr<FJsonObject>& Value,const TCHAR* Field,bool Expected)
{ bool Actual=false; return Value && Value->TryGetBoolField(Field,Actual) && Actual==Expected; }
struct FSubscriptionEvidence
{
 bool ReplyDone=false, ReplyOk=false, Started=false, Succeeded=false, ReadyAfterAuthentication=false, OrderFailure=false;
 FString ExpectedSession;
 TSharedPtr<FJsonObject> Reply;
};
class FCodexSubscriptionAcceptance final : public IAutomationLatentCommand
{
public:
 explicit FCodexSubscriptionAcceptance(FAutomationTestBase* InTest):Test(InTest)
 {
  auto* Settings=UACPSettings::Get(); PriorSelection=Settings->LastUsedAgentName; PriorAgents=Settings->InstalledAgentIds;
  ExpectedAgents=PriorAgents; ExpectedAgents.AddUnique(TEXT("codex-acp")); AddedAgent=!PriorAgents.Contains(TEXT("codex-acp"));
  FString Error;
  if (AddedAgent && !NeoStackAgentSetup::SetRegistryAgentEnabled(TEXT("codex-acp"),true,Error)) { Fail(TEXT("Managed Codex setup failed: ")+Error); return; }
  for (const auto& Config:FACPAgentManager::Get().GetAllAgentConfigs())
   if (Config.RegistryId==TEXT("codex-acp") && Config.Status==EACPAgentStatus::Available) { Agent=Config.AgentName; break; }
  if (Agent.IsEmpty()) { Fail(TEXT("No available managed Codex configuration.")); return; }
  const auto Created=SubscriptionObject(FAgentService::Get().CreateSession(Agent));
  if (!Created || !Created->TryGetStringField(TEXT("sessionId"),Preflight) || Preflight.IsEmpty()) { Fail(TEXT("Ordinary preflight session was not created.")); return; }
  Test->AddInfo(TEXT("Owned ordinary Codex preflight session: ")+Preflight);
  Deadline=FPlatformTime::Seconds()+180.;
 }
 ~FCodexSubscriptionAcceptance() override
 { if (!Cleanup()) Test->AddError(TEXT("Subscription diagnostic ended before owned retirement completed.")); }
 bool Update() override
 {
  if (Finished) return Cleanup();
  if (FPlatformTime::Seconds()>Deadline) { Fail(TEXT("Subscription acceptance deadline expired; authentication success was not inferred.")); return Cleanup(); }
  auto& Bridge=FRuntimeHostSessionBridge::Get();
  if (Stage==0)
  {
   if (Bridge.SessionNeedsAuthentication(Preflight)) { Fail(TEXT("Preflight requires sign-in; no explicit subscription authentication was requested.")); return Cleanup(); }
   const auto State=Bridge.GetSessionState(Preflight);
   if (State.IsSet() && (State.GetValue()==EACPClientState::Error || State.GetValue()==EACPClientState::Disconnected))
   { Fail(TEXT("Ordinary preflight failed; no explicit subscription authentication was requested.")); return Cleanup(); }
   if (!State.IsSet() || (State.GetValue()!=EACPClientState::Ready && State.GetValue()!=EACPClientState::InSession)) return false;
   Client=Bridge.GetCurrentReadyClient(); if (!Client) { Fail(TEXT("No current runtime connection for account preflight.")); return Cleanup(); }
   const auto Params=MakeShared<FJsonObject>(); Params->SetStringField(TEXT("agentId"),TEXT("codex"));
   const auto Owned=Evidence;
   if (!Client->SendRequest(TEXT("runtime.auth_status"),Params,[Owned](bool Ok,TSharedPtr<FJsonObject> Reply)
    { Owned->Reply=MoveTemp(Reply); Owned->ReplyOk=Ok; Owned->ReplyDone=true; },20))
   { Fail(TEXT("Runtime refused read-only account preflight.")); return Cleanup(); }
   Stage=1; Deadline=FPlatformTime::Seconds()+30.; return false;
  }
  if (Stage==1)
  {
   if (!Evidence->ReplyDone) return false;
   const auto Report=SubscriptionChild(Evidence->Reply,TEXT("evidence"));
   const auto Account=SubscriptionChild(Report,TEXT("reported"));
   bool Advertised=false; const TArray<TSharedPtr<FJsonValue>>* Methods=nullptr;
   if (Report && Report->TryGetArrayField(TEXT("methods"),Methods))
    for (const auto& Item:*Methods) if (Item && Item->Type==EJson::Object)
    { const auto Method=Item->AsObject(); Advertised|=SubscriptionString(Method,TEXT("id"),TEXT("chat-gpt")) && SubscriptionString(Method,TEXT("kind"),TEXT("agent")) && SubscriptionFlag(Method,TEXT("executable"),true); }
   if (!Evidence->ReplyOk || Bridge.GetCurrentReadyClient()!=Client || !SubscriptionString(Evidence->Reply,TEXT("agentId"),TEXT("codex"))
    || !SubscriptionString(Report,TEXT("source"),TEXT("current_connection")) || !SubscriptionFlag(Report,TEXT("connectionReady"),true)
    || !SubscriptionString(Report,TEXT("accountState"),TEXT("reported")) || !SubscriptionFlag(Report,TEXT("lastReportRejected"),false)
    || !SubscriptionString(Account,TEXT("kind"),TEXT("account")) || !Advertised)
   { Fail(TEXT("Current Codex connection did not confirm an existing ChatGPT account and executable chat-gpt method; no explicit subscription authentication was requested.")); return Cleanup(); }
   Test->AddInfo(TEXT("Current Codex connection confirms account authentication; no account identity or credential logged."));
   Evidence->Reply.Reset(); Close(Preflight,PreflightClosed,PreflightRetirement); Stage=2; Deadline=FPlatformTime::Seconds()+100.; return false;
  }
  if (Stage==2)
  {
   if (!PreflightRetirement.Poll(*Test)) return false;
   if (!PreflightRetirement.Succeeded()) { Fail(TEXT("Preflight retirement failed; explicit authentication was not started.")); return Cleanup(); }
   if (Bridge.GetCurrentReadyClient()!=Client) { Fail(TEXT("Runtime changed after preflight; no authentication was started.")); return Cleanup(); }
   const auto Owned=Evidence;
   Event=Client->OnSessionEvent.AddLambda([Owned](const FString& Session,TSharedPtr<FJsonObject> Record)
   {
    if (Owned->ExpectedSession.IsEmpty() || !Session.Equals(Owned->ExpectedSession,ESearchCase::CaseSensitive) || !SubscriptionString(Record,TEXT("kind"),TEXT("meta"))) return;
    const auto Payload=SubscriptionChild(Record,TEXT("payload"));
    // OnSessionEvent is dispatched synchronously in wire-record order. Ready
    // has no methodId: observe it before filtering method-bearing auth records.
    if (SubscriptionString(Payload,TEXT("type"),TEXT("acpSessionReady")))
    {
     if (!Owned->Started || !Owned->Succeeded || Owned->ReadyAfterAuthentication) Owned->OrderFailure=true;
     else Owned->ReadyAfterAuthentication=true;
     return;
    }
    const bool Start=SubscriptionString(Payload,TEXT("type"),TEXT("acpAuthenticateStarted"));
    const bool Success=SubscriptionString(Payload,TEXT("type"),TEXT("acpAuthenticateSucceeded"));
    if (!Start && !Success) return;
    if (!SubscriptionString(Payload,TEXT("methodId"),TEXT("chat-gpt")) || Owned->ReadyAfterAuthentication)
    { Owned->OrderFailure=true; return; }
    if (Start)
    {
     if (Owned->Started || Owned->Succeeded) Owned->OrderFailure=true;
     else Owned->Started=true;
    }
    if (Success)
    {
     if (!Owned->Started || Owned->Succeeded) Owned->OrderFailure=true;
     else Owned->Succeeded=true;
    }
   });
   const auto Created=SubscriptionObject(FAgentService::Get().CreateSession(Agent,TEXT("chat-gpt")));
   if (!Created || !Created->TryGetStringField(TEXT("sessionId"),Authenticated) || Authenticated.IsEmpty())
   { Fail(TEXT("Explicit ChatGPT session creation failed.")); return Cleanup(); }
   Test->AddInfo(TEXT("Owned explicit ChatGPT session: ")+Authenticated);
   Evidence->ExpectedSession=Authenticated; Stage=3; Deadline=FPlatformTime::Seconds()+180.; return false;
  }
  if (Bridge.GetCurrentReadyClient()!=Client) { Fail(TEXT("Runtime ownership changed during explicit authentication.")); return Cleanup(); }
  if (Evidence->OrderFailure) { Fail(TEXT("Authentication journal records were duplicated or out of order.")); return Cleanup(); }
  const auto State=Bridge.GetSessionState(Authenticated);
  if (State.IsSet() && (State.GetValue()==EACPClientState::Error || State.GetValue()==EACPClientState::Disconnected))
  { Fail(TEXT("Explicit ChatGPT session failed before ordered authentication evidence and ready.")); return Cleanup(); }
  if (!State.IsSet() || (State.GetValue()!=EACPClientState::Ready && State.GetValue()!=EACPClientState::InSession)) return false;
  if (!Evidence->Started || !Evidence->Succeeded || !Evidence->ReadyAfterAuthentication) { Fail(TEXT("Ready without ordered actual chat-gpt authenticate-started/succeeded evidence is not acceptance.")); return Cleanup(); }
  Test->AddInfo(TEXT("Real owned ChatGPT session reported authenticate-started, authenticate-succeeded, then ready; no prompt was sent."));
  Finished=true; return Cleanup();
 }
private:
 void Fail(const FString& Why) { Test->AddError(Why); Finished=true; }
 void Close(const FString& Id,bool& Requested,NeoStackDiagnostic::FSessionRetirement& Retirement)
 { if (Requested) return; Requested=true; if (!Id.IsEmpty()) FNeoStackAgentRuntimeService::Get().CloseSession(Id); Retirement.Begin(Id); }
 bool Cleanup()
 {
  if (Client) Client->OnSessionEvent.Remove(Event);
  Close(Preflight,PreflightClosed,PreflightRetirement); Close(Authenticated,AuthenticatedClosed,AuthRetirement);
  const bool A=PreflightRetirement.Poll(*Test), B=AuthRetirement.Poll(*Test); if (!A || !B) return false;
  if (Restored) return true; Restored=true;
  auto* Settings=UACPSettings::Get(); FString Error;
  if (!Agent.IsEmpty() && Settings->LastUsedAgentName==Agent && PriorSelection!=Agent)
  { Settings->LastUsedAgentName=PriorSelection; if (!Settings->SavePreferencesChecked(Error)) Test->AddError(TEXT("Last-used selection restoration failed: ")+Error); }
  if (AddedAgent)
  {
   if (!PreflightRetirement.Succeeded() || !AuthRetirement.Succeeded()) Test->AddError(TEXT("Temporary agent remains enabled because retirement failed."));
   else if (Settings->InstalledAgentIds==ExpectedAgents)
   { if (!NeoStackAgentSetup::SetRegistryAgentEnabled(TEXT("codex-acp"),false,Error)) Test->AddError(TEXT("Temporary agent restoration failed: ")+Error); }
   else if (Settings->InstalledAgentIds!=PriorAgents) Test->AddError(TEXT("Concurrent agent selection was preserved instead of overwritten."));
  }
  return true;
 }
 FAutomationTestBase* Test; FString Agent,Preflight,Authenticated,PriorSelection;
 TArray<FString> PriorAgents,ExpectedAgents;
 TSharedPtr<FRuntimeHostClient,ESPMode::ThreadSafe> Client;
 TSharedRef<FSubscriptionEvidence> Evidence=MakeShared<FSubscriptionEvidence>(); FDelegateHandle Event;
 NeoStackDiagnostic::FSessionRetirement PreflightRetirement,AuthRetirement;
 double Deadline=0; int32 Stage=0; bool AddedAgent=false,Finished=false,Restored=false,PreflightClosed=false,AuthenticatedClosed=false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCodexSubscriptionRuntimeAcceptanceTest,"NeoStack.Diagnostics.Codex.SubscriptionAcceptance",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FCodexSubscriptionRuntimeAcceptanceTest::RunTest(const FString&)
{
 if (!FParse::Param(FCommandLine::Get(),TEXT("NSCodexSubscriptionAcceptance")))
 { AddError(TEXT("Requires -NSCodexSubscriptionAcceptance and an already-authenticated managed ChatGPT account.")); return false; }
 if (!FAgentService::Get().IsInitialized() || FACPSessionManager::Get().GetActiveSessionCount()!=0)
 { AddError(TEXT("Use an initialized isolated editor with no open chats.")); return false; }
 ADD_LATENT_AUTOMATION_COMMAND(FCodexSubscriptionAcceptance(this)); return true;
}
#endif
