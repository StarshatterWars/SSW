#ifndef WITH_NSAI_COMPOSURE_INTEGRATION
#define WITH_NSAI_COMPOSURE_INTEGRATION 0
#endif
#if WITH_NSAI_COMPOSURE_INTEGRATION
// Copyright 2025-2026 Betide Studio. All Rights Reserved.
//
// composure_* verbs over the Composure plugin ("Legacy Composure" in 5.7+).
//
// Engine surfaces (Engine/Plugins/Compositing/Composure/Source):
//   ComposureLayersEditor/Public/CompElementEditorModule.h:13-22   ICompElementEditorModule::GetCompElementManager
//   ComposureLayersEditor/Public/ICompElementManager.h:27-185       CreateElement :40, TryGetElement :57, AddAllCompElementsTo :64,
//                                                                    DeleteElementAndChildren :72, RenameElement :88, AttachCompElement :97,
//                                                                    RefreshElementsList :152, RequestRedraw :158, IsDrawing :166, OnCreateNewElement :173
//   Composure/Classes/CompositingElement.h:75-378                   ACompositingElement (passes :323-378, resolution :315-318, opacity :227-234,
//                                                                    camera :302-305, RenderCompElement :272, RequestNamedRenderTarget :290)
//   Composure/Classes/CompositingElements/CompositingElementPasses.h:19-51   UCompositingElementPass (PassName, IsPassEnabled/SetPassEnabled)
//   Composure/Classes/ComposureBlueprintLibrary.h:23-24             CreatePlayerCompositingTarget (PIE only in practice)
//   Composure/Classes/ComposurePlayerCompositingTarget.h:45-57      SetPlayerCameraManager / SetRenderTarget
//
// The manager is reached with FModuleManager::LoadModulePtr; every verb degrades to a structured
// "unsupported" error when ComposureLayersEditor is not loaded (commandlets, plugin disabled).
// FCompElementManager::CreateElement (CompElementManager.cpp:75-113) spawns with
// ESpawnActorNameMode::Requested and opens no transaction, so the verbs own the FScopedTransaction.

#include "ComposureExtensionBinding.h"

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaPropertyTable.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/LuaEnumReflection.h"
#include "Lua/LuaStr.h"
#include "Lua/LuaOwnedTransaction.h"
#include <sol/sol.hpp>

#include "Misc/EngineVersionComparison.h"
#include "Modules/ModuleManager.h"
#include "Editor.h"
#include "ScopedTransaction.h"
#include "Engine/World.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Camera/CameraActor.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

#include "CompElementEditorModule.h"
#include "ICompElementManager.h"
#include "CompositingElement.h"
#include "CompositingElements/CompositingElementPasses.h"
#include "CompositingElements/CompositingElementInputs.h"
#include "CompositingElements/CompositingElementTransforms.h"
#include "CompositingElements/CompositingElementOutputs.h"
#include "ComposureBlueprintLibrary.h"
#include "ComposurePlayerCompositingTarget.h"

#define LOCTEXT_NAMESPACE "NeoStackComposure"

// ─── Documentation ───

static TArray<FLuaFunctionDoc> ComposureDocs = {
	{ TEXT("composure_support()"), TEXT("Capability probe: is the legacy Composure plugin and its ComposureLayersEditor element manager available"), TEXT("{ok, available, plugin_enabled, engine_version, reason, manager_loaded}") },
	{ TEXT("composure_list_elements()"), TEXT("All compositing elements the element manager knows about (ICompElementManager::AddAllCompElementsTo)"), TEXT("{items={element_info...}, count, available}") },
	{ TEXT("composure_create_element(name, class?, opts?)"), TEXT("Spawn a compositing element actor (default class CompositingElement; also CompositingCaptureBase or any non-abstract subclass). opts={parent=string, resolution={x=,y=}, opacity=number, camera=actor_path}. Duplicate names are refused"), TEXT("element handle or {ok=false,error}") },
	{ TEXT("composure_get_element(name)"), TEXT("Handle for an existing element by comp-shot name"), TEXT("element handle or nil") },
	{ TEXT("composure_delete_element(name)"), TEXT("Delete an element and all of its children (ICompElementManager::DeleteElementAndChildren with bIsCalledFromEditor=false) in one transaction"), TEXT("true or {ok=false,error}") },
	{ TEXT("composure_rename_element(old, new)"), TEXT("Rename an element (ICompElementManager::RenameElement)"), TEXT("true or {ok=false,error}") },
	{ TEXT("composure_attach_element(parent, child)"), TEXT("Nest child under parent (ICompElementManager::AttachCompElement)"), TEXT("true or {ok=false,error}") },
	{ TEXT("composure_refresh(opts?)"), TEXT("Rebuild the manager's element list; opts.redraw=true also requests a compositing viewport redraw"), TEXT("true") },
	{ TEXT("composure_list_pass_classes(kind?)"), TEXT("Non-abstract pass classes for kind inputs|transforms|outputs (all kinds when omitted)"), TEXT("{items={{name,kind,path}}, count}") },
	{ TEXT("composure_create_player_target(opts?)"), TEXT("UComposureBlueprintLibrary::CreatePlayerCompositingTarget bound to the PIE player camera manager; opts={render_target=asset_path, player_index=int}. Reports unsupported outside a play world"), TEXT("target handle or {ok=false,error}") },
	{ TEXT("element:info()"), TEXT("Name, actor path, class, parent, children, resolution, opacity, camera, pass counts, is_drawing"), TEXT("table") },
	{ TEXT("element:list(kind)"), TEXT("kind = inputs | transforms | outputs | children"), TEXT("{items, count}") },
	{ TEXT("element:add(kind, {name=, class=, properties=?})"), TEXT("Create an input/transform/output pass (CreateNewInputPass/CreateNewTransformPass/CreateNewOutputPass); properties are staged on a probe copy first and the whole call is refused on any bad key"), TEXT("pass info or {ok=false,error}") },
	{ TEXT("element:configure(pass_name, {properties=?, enabled=?})"), TEXT("Reflected property writes on a pass (validated before mutate) and enable/disable"), TEXT("true or {ok=false,error}") },
	{ TEXT("element:remove(pass_name)"), TEXT("ACompositingElement::DeletePass by pass name"), TEXT("true or {ok=false,error}") },
	{ TEXT("element:set_resolution({x=,y=})"), TEXT("SetRenderResolution and switch ResolutionSource to Override"), TEXT("true or {ok=false,error}") },
	{ TEXT("element:set_opacity(n)"), TEXT("SetOpacity (0..1)"), TEXT("true or {ok=false,error}") },
	{ TEXT("element:set_camera(actor_path|nil)"), TEXT("SetTargetCamera with CameraSource=Override (nil clears back to Inherited)"), TEXT("true or {ok=false,error}") },
	{ TEXT("element:render(opts?)"), TEXT("RenderCompElement(camera_cut) — needs the compositing viewport; returns the texture path or an error"), TEXT("{texture} or {ok=false,error}") },
	{ TEXT("element:named_target(name, percentage?)"), TEXT("RequestNamedRenderTarget from the element's target pool"), TEXT("{path,width,height} or {ok=false,error}") },
	{ TEXT("element:help()"), TEXT("Method summary"), TEXT("string") },
	{ TEXT("target:set_render_target(asset_path)"), TEXT("UComposurePlayerCompositingTarget::SetRenderTarget with a UTextureRenderTarget2D asset (handle from composure_create_player_target)"), TEXT("true or {ok=false,error}") },
	{ TEXT("target:set_player_camera_manager(player_index?)"), TEXT("Rebind the player target to the play world player camera manager at player_index (default 0); requires PIE"), TEXT("true or {ok=false,error}") },
	{ TEXT("target:info()"), TEXT("Validity, object path and bound player camera manager of the player compositing target"), TEXT("table") },
};

namespace
{
	std::string ToStd(const FString& S) { return NeoLuaStr::ToStdString(S); }

	sol::object CmpFail(sol::state_view& Lua, FLuaSessionData& Session, const TCHAR* Verb, const FString& Error, bool bUnsupported = false)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Error));
		sol::table T = Lua.create_table();
		T["ok"] = false;
		T["error"] = ToStd(Error);
		if (bUnsupported) T["supported"] = false;
		return sol::make_object(Lua, T);
	}

	// Never Cancel() a transaction this verb did not open (FNeoOwnedScopedTransaction).
	using FCmpOwnedTransaction = FNeoOwnedScopedTransaction;

	TSharedPtr<ICompElementManager> GetManager(FString& OutError)
	{
		ICompElementEditorModule* Module = FModuleManager::Get().LoadModulePtr<ICompElementEditorModule>(TEXT("ComposureLayersEditor"));
		if (!Module)
		{
			OutError = TEXT("unsupported: ComposureLayersEditor module is not loaded (Composure plugin disabled, or running without the editor UI)");
			return nullptr;
		}
		TSharedPtr<ICompElementManager> Manager = Module->GetCompElementManager();
		if (!Manager.IsValid())
		{
			OutError = TEXT("unsupported: ComposureLayersEditor has no element manager yet");
		}
		return Manager;
	}

	ACompositingElement* FindElement(TSharedPtr<ICompElementManager> Manager, const FString& Name)
	{
		if (!Manager.IsValid()) return nullptr;
		TWeakObjectPtr<ACompositingElement> Element;
		if (Manager->TryGetElement(FName(*Name), Element) && Element.IsValid())
		{
			return Element.Get();
		}
		return nullptr;
	}

	UClass* ResolveClassByName(const FString& InName, UClass* Base)
	{
		FString Name = InName;
		Name.TrimStartAndEndInline();
		if (Name.IsEmpty()) return nullptr;
		if (Name.StartsWith(TEXT("/Script/")))
		{
			UClass* Found = FindObject<UClass>(nullptr, *Name);
			return (Found && Found->IsChildOf(Base)) ? Found : nullptr;
		}
		const TCHAR Prefix = Base->IsChildOf(AActor::StaticClass()) ? TEXT('A') : TEXT('U');
		FString Prefixed = Name;
		if (!Prefixed.StartsWith(FString::Chr(Prefix))) Prefixed = FString::Chr(Prefix) + Prefixed;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			if (!It->IsChildOf(Base)) continue;
			if (It->GetName() == Name || It->GetName() == Prefixed.Mid(1) || It->GetName() == Prefixed) return *It;
		}
		for (TObjectIterator<UClass> It; It; ++It)
		{
			if (!It->IsChildOf(Base) || It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)) continue;
			if (It->GetName().Contains(Prefixed.Mid(1))) return *It;
		}
		return nullptr;
	}

	const TCHAR* KindLabel(int32 Kind) { return Kind == 0 ? TEXT("inputs") : Kind == 1 ? TEXT("transforms") : TEXT("outputs"); }

	/** 0 inputs, 1 transforms, 2 outputs, 3 children, -1 unknown */
	int32 ParseKind(const FString& Kind)
	{
		if (Kind.Equals(TEXT("inputs"), ESearchCase::IgnoreCase) || Kind.Equals(TEXT("input"), ESearchCase::IgnoreCase)) return 0;
		if (Kind.Equals(TEXT("transforms"), ESearchCase::IgnoreCase) || Kind.Equals(TEXT("transform"), ESearchCase::IgnoreCase)) return 1;
		if (Kind.Equals(TEXT("outputs"), ESearchCase::IgnoreCase) || Kind.Equals(TEXT("output"), ESearchCase::IgnoreCase)) return 2;
		if (Kind.Equals(TEXT("children"), ESearchCase::IgnoreCase)) return 3;
		return -1;
	}

	UClass* KindBaseClass(int32 Kind)
	{
		switch (Kind)
		{
		case 0: return UCompositingElementInput::StaticClass();
		case 1: return UCompositingElementTransform::StaticClass();
		case 2: return UCompositingElementOutput::StaticClass();
		default: return nullptr;
		}
	}

	TArray<UCompositingElementPass*> PassesOfKind(ACompositingElement* Element, int32 Kind)
	{
		TArray<UCompositingElementPass*> Result;
		if (!Element) return Result;
		if (Kind == 0) for (UCompositingElementInput* P : Element->GetInputsList()) if (P) Result.Add(P);
		if (Kind == 1) for (UCompositingElementTransform* P : Element->GetTransformsList()) if (P) Result.Add(P);
		if (Kind == 2) for (UCompositingElementOutput* P : Element->GetOutputsList()) if (P) Result.Add(P);
		return Result;
	}

	UCompositingElementPass* FindPassByName(ACompositingElement* Element, const FString& PassName, int32& OutKind)
	{
		const FName Name(*PassName);
		for (int32 Kind = 0; Kind < 3; ++Kind)
		{
			for (UCompositingElementPass* Pass : PassesOfKind(Element, Kind))
			{
				if (Pass->PassName == Name) { OutKind = Kind; return Pass; }
			}
		}
		OutKind = -1;
		return nullptr;
	}

	sol::table PassInfo(sol::state_view& Lua, UCompositingElementPass* Pass, int32 Kind, int32 Index)
	{
		sol::table T = Lua.create_table();
		T["name"] = ToStd(Pass->PassName.ToString());
		T["class"] = ToStd(Pass->GetClass()->GetName());
		T["kind"] = ToStd(KindLabel(Kind));
		T["enabled"] = Pass->IsPassEnabled();
		T["index"] = Index;
		T["path"] = ToStd(Pass->GetPathName());
		return T;
	}

	sol::table ElementInfo(sol::state_view& Lua, ACompositingElement* Element, TSharedPtr<ICompElementManager> Manager)
	{
		sol::table T = Lua.create_table();
		if (!Element) return T;
		T["name"] = ToStd(Element->GetCompElementName().ToString());
		T["actor"] = ToStd(Element->GetPathName());
		T["label"] = ToStd(Element->GetActorLabel());
		T["class"] = ToStd(Element->GetClass()->GetName());
		T["is_sub_element"] = Element->IsSubElement();
		if (ACompositingElement* Parent = Element->GetElementParent())
		{
			T["parent"] = ToStd(Parent->GetCompElementName().ToString());
		}
		sol::table Children = Lua.create_table();
		int32 Index = 1;
		for (ACompositingElement* Child : Element->GetChildElements())
		{
			if (Child) Children[Index++] = ToStd(Child->GetCompElementName().ToString());
		}
		T["children"] = Children;
		const FIntPoint Res = Element->GetRenderResolution();
		sol::table Resolution = Lua.create_table();
		Resolution["x"] = Res.X;
		Resolution["y"] = Res.Y;
		T["resolution"] = Resolution;
		T["resolution_source"] = ToStd(NeoLuaEnum::ToString(Element->ResolutionSource));
		T["render_format"] = ToStd(NeoLuaEnum::ToString(static_cast<ETextureRenderTargetFormat>(Element->RenderFormat.GetValue())));
		T["opacity"] = static_cast<double>(Element->GetOpacity());
		T["camera_source"] = ToStd(NeoLuaEnum::ToString(Element->CameraSource));
		if (ACameraActor* Camera = Element->FindTargetCamera())
		{
			T["camera"] = ToStd(Camera->GetPathName());
		}
		T["inputs"] = Element->GetInputsList().Num();
		T["transforms"] = Element->GetTransformsList().Num();
		T["outputs"] = Element->GetOutputsList().Num();
		T["is_drawing"] = Manager.IsValid() ? Manager->IsDrawing(Element) : false;
		return T;
	}

	/**
	 * Stage Props on a transient probe of Class (copied from Template when given); refuse on any
	 * error or warning (unknown key, bad type) so the real pass is never partially written.
	 */
	bool StagePassProperties(UClass* Class, UObject* Template, const sol::table& Props, FString& OutError)
	{
		UObject* Probe = NewObject<UObject>(GetTransientPackage(), Class, NAME_None, RF_Transient, Template);
		if (!Probe)
		{
			OutError = TEXT("could not create a probe copy for validation");
			return false;
		}
		TArray<FString> Warnings;
		FString Error;
		const bool bOk = NeoLuaProperty::ApplyTable(Probe, Props, Error, &Warnings);
		Probe->MarkAsGarbage();
		if (!bOk)
		{
			OutError = Error.IsEmpty() ? TEXT("no property could be applied") : Error;
			return false;
		}
		if (Warnings.Num() > 0)
		{
			OutError = FString::Join(Warnings, TEXT("; "));
			return false;
		}
		return true;
	}

	ACameraActor* ResolveCameraActor(const FString& PathOrLabel, UWorld* World)
	{
		if (ACameraActor* Direct = FindObject<ACameraActor>(nullptr, *PathOrLabel)) return Direct;
		if (World)
		{
			if (AActor* Found = NeoLuaActor::FindByNameOrLabel(World, PathOrLabel)) return Cast<ACameraActor>(Found);
		}
		return nullptr;
	}

	sol::table BuildElementHandle(sol::state_view& Lua, TWeakObjectPtr<ACompositingElement> WeakElement, FLuaSessionData& Session);

	sol::object MakeElementHandle(sol::state_view& Lua, ACompositingElement* Element, FLuaSessionData& Session)
	{
		return sol::make_object(Lua, BuildElementHandle(Lua, TWeakObjectPtr<ACompositingElement>(Element), Session));
	}

	sol::table BuildElementHandle(sol::state_view& Lua, TWeakObjectPtr<ACompositingElement> WeakElement, FLuaSessionData& Session)
	{
		sol::table H = Lua.create_table();
		if (ACompositingElement* E = WeakElement.Get())
		{
			H["name"] = ToStd(E->GetCompElementName().ToString());
			H["actor"] = ToStd(E->GetPathName());
		}

		H.set_function("help", [](sol::table, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			return sol::make_object(L, std::string(
				"info(); list('inputs'|'transforms'|'outputs'|'children'); add(kind, {name=, class=, properties={...}}); "
				"configure(pass_name, {properties={...}, enabled=bool}); remove(pass_name); set_resolution({x=,y=}); "
				"set_opacity(0..1); set_camera(actor_path|nil); render({camera_cut=bool}); named_target(name, percentage)"));
		});

		H.set_function("info", [WeakElement, &Session](sol::table, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			ACompositingElement* E = WeakElement.Get();
			if (!E) return CmpFail(L, Session, TEXT("element:info"), TEXT("element no longer valid"));
			FString Error;
			return sol::make_object(L, ElementInfo(L, E, GetManager(Error)));
		});

		H.set_function("list", [WeakElement, &Session](sol::table, const std::string& KindStr, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			ACompositingElement* E = WeakElement.Get();
			if (!E) return CmpFail(L, Session, TEXT("element:list"), TEXT("element no longer valid"));
			const int32 Kind = ParseKind(NeoLuaStr::ToFString(KindStr));
			if (Kind < 0) return CmpFail(L, Session, TEXT("element:list"), TEXT("kind must be inputs, transforms, outputs or children"));
			sol::table Result = L.create_table();
			sol::table Items = L.create_table();
			int32 Index = 1;
			if (Kind == 3)
			{
				FString Error;
				TSharedPtr<ICompElementManager> Manager = GetManager(Error);
				for (ACompositingElement* Child : E->GetChildElements())
				{
					if (Child) Items[Index++] = ElementInfo(L, Child, Manager);
				}
			}
			else
			{
				for (UCompositingElementPass* Pass : PassesOfKind(E, Kind))
				{
					Items[Index] = PassInfo(L, Pass, Kind, Index);
					++Index;
				}
			}
			Result["items"] = Items;
			Result["count"] = Index - 1;
			Result["kind"] = ToStd(Kind == 3 ? TEXT("children") : KindLabel(Kind));
			return sol::make_object(L, Result);
		});

		H.set_function("add", [WeakElement, &Session](sol::table, const std::string& KindStr, sol::table Opts, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			ACompositingElement* E = WeakElement.Get();
			if (!E) return CmpFail(L, Session, TEXT("element:add"), TEXT("element no longer valid"));
			const int32 Kind = ParseKind(NeoLuaStr::ToFString(KindStr));
			if (Kind < 0 || Kind == 3) return CmpFail(L, Session, TEXT("element:add"), TEXT("kind must be inputs, transforms or outputs (use composure_create_element + composure_attach_element for children)"));
			sol::optional<std::string> NameOpt = Opts.get<sol::optional<std::string>>("name");
			sol::optional<std::string> ClassOpt = Opts.get<sol::optional<std::string>>("class");
			if (!NameOpt.has_value() || NameOpt->empty()) return CmpFail(L, Session, TEXT("element:add"), TEXT("opts.name is required"));
			if (!ClassOpt.has_value() || ClassOpt->empty()) return CmpFail(L, Session, TEXT("element:add"), TEXT("opts.class is required (see composure_list_pass_classes)"));
			const FString PassName = NeoLuaStr::ToFString(*NameOpt);
			UClass* PassClass = ResolveClassByName(NeoLuaStr::ToFString(*ClassOpt), KindBaseClass(Kind));
			if (!PassClass) return CmpFail(L, Session, TEXT("element:add"), FString::Printf(TEXT("pass class '%s' not found for kind %s"), *NeoLuaStr::ToFString(*ClassOpt), KindLabel(Kind)));
			if (PassClass->HasAnyClassFlags(CLASS_Abstract)) return CmpFail(L, Session, TEXT("element:add"), FString::Printf(TEXT("pass class '%s' is abstract"), *PassClass->GetName()));
			int32 ExistingKind = -1;
			if (FindPassByName(E, PassName, ExistingKind))
			{
				return CmpFail(L, Session, TEXT("element:add"), FString::Printf(TEXT("a pass named '%s' already exists (DeletePass matches by name, so names must be unique)"), *PassName));
			}
			sol::optional<sol::table> Props = Opts.get<sol::optional<sol::table>>("properties");
			if (Props.has_value())
			{
				// Validate on a fresh probe instance before touching the element.
				FString StageError;
				if (!StagePassProperties(PassClass, nullptr, *Props, StageError))
				{
					return CmpFail(L, Session, TEXT("element:add"), FString::Printf(TEXT("properties refused: %s"), *StageError));
				}
			}

			FCmpOwnedTransaction Transaction(LOCTEXT("AddPass", "NeoStack: Add Composure Pass"));
			E->Modify();
			UCompositingElementPass* Pass = nullptr;
			if (Kind == 0) Pass = E->CreateNewInputPass(FName(*PassName), PassClass);
			else if (Kind == 1) Pass = E->CreateNewTransformPass(FName(*PassName), PassClass);
			else Pass = E->CreateNewOutputPass(FName(*PassName), PassClass);
			if (!Pass)
			{
				Transaction.CancelIfOwned();
				return CmpFail(L, Session, TEXT("element:add"), TEXT("CreateNew*Pass returned nullptr"));
			}
			Pass->SetFlags(RF_Transactional);
			if (Props.has_value())
			{
				FString Error;
				TArray<FString> Warnings;
				Pass->Modify();
				if (!NeoLuaProperty::ApplyTable(Pass, *Props, Error, &Warnings) || Warnings.Num() > 0)
				{
					E->DeletePass(Pass);
					Transaction.CancelIfOwned();
					return CmpFail(L, Session, TEXT("element:add"), FString::Printf(TEXT("properties failed on the real pass: %s %s"), *Error, *FString::Join(Warnings, TEXT("; "))));
				}
			}
			E->PostEditChange();
			Session.Log(FString::Printf(TEXT("[OK] element:add -> %s '%s' (%s)"), KindLabel(Kind), *PassName, *PassClass->GetName()));
			const int32 Index = PassesOfKind(E, Kind).Num();
			return sol::make_object(L, PassInfo(L, Pass, Kind, Index));
		});

		H.set_function("configure", [WeakElement, &Session](sol::table, const std::string& PassNameStr, sol::table Opts, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			ACompositingElement* E = WeakElement.Get();
			if (!E) return CmpFail(L, Session, TEXT("element:configure"), TEXT("element no longer valid"));
			int32 Kind = -1;
			UCompositingElementPass* Pass = FindPassByName(E, NeoLuaStr::ToFString(PassNameStr), Kind);
			if (!Pass) return CmpFail(L, Session, TEXT("element:configure"), FString::Printf(TEXT("pass not found: %s"), *NeoLuaStr::ToFString(PassNameStr)));
			sol::optional<sol::table> Props = Opts.get<sol::optional<sol::table>>("properties");
			sol::optional<bool> Enabled = Opts.get<sol::optional<bool>>("enabled");
			if (!Props.has_value() && !Enabled.has_value()) return CmpFail(L, Session, TEXT("element:configure"), TEXT("opts needs properties and/or enabled"));
			if (Props.has_value())
			{
				FString StageError;
				if (!StagePassProperties(Pass->GetClass(), Pass, *Props, StageError))
				{
					return CmpFail(L, Session, TEXT("element:configure"), FString::Printf(TEXT("properties refused: %s"), *StageError));
				}
			}
			FCmpOwnedTransaction Transaction(LOCTEXT("ConfigurePass", "NeoStack: Configure Composure Pass"));
			E->Modify();
			Pass->Modify();
			if (Props.has_value())
			{
				FString Error;
				TArray<FString> Warnings;
				if (!NeoLuaProperty::ApplyTable(Pass, *Props, Error, &Warnings) || Warnings.Num() > 0)
				{
					Transaction.CancelIfOwned();
					return CmpFail(L, Session, TEXT("element:configure"), FString::Printf(TEXT("properties failed on the real pass: %s %s"), *Error, *FString::Join(Warnings, TEXT("; "))));
				}
			}
			if (Enabled.has_value())
			{
				Pass->SetPassEnabled(*Enabled);
			}
			E->PostEditChange();
			Session.Log(FString::Printf(TEXT("[OK] element:configure -> %s"), *Pass->PassName.ToString()));
			return sol::make_object(L, true);
		});

		H.set_function("remove", [WeakElement, &Session](sol::table, const std::string& PassNameStr, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			ACompositingElement* E = WeakElement.Get();
			if (!E) return CmpFail(L, Session, TEXT("element:remove"), TEXT("element no longer valid"));
			int32 Kind = -1;
			UCompositingElementPass* Pass = FindPassByName(E, NeoLuaStr::ToFString(PassNameStr), Kind);
			if (!Pass) return CmpFail(L, Session, TEXT("element:remove"), FString::Printf(TEXT("pass not found: %s"), *NeoLuaStr::ToFString(PassNameStr)));
			FCmpOwnedTransaction Transaction(LOCTEXT("RemovePass", "NeoStack: Remove Composure Pass"));
			E->Modify();
			Pass->Modify();
			if (!E->DeletePass(Pass))
			{
				Transaction.CancelIfOwned();
				return CmpFail(L, Session, TEXT("element:remove"), TEXT("DeletePass returned false"));
			}
			E->PostEditChange();
			Session.Log(FString::Printf(TEXT("[OK] element:remove -> %s"), *NeoLuaStr::ToFString(PassNameStr)));
			return sol::make_object(L, true);
		});

		H.set_function("set_resolution", [WeakElement, &Session](sol::table, sol::table Size, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			ACompositingElement* E = WeakElement.Get();
			if (!E) return CmpFail(L, Session, TEXT("element:set_resolution"), TEXT("element no longer valid"));
			sol::optional<int32> X = Size.get<sol::optional<int32>>("x");
			sol::optional<int32> Y = Size.get<sol::optional<int32>>("y");
			if (!X.has_value()) X = Size.get<sol::optional<int32>>("width");
			if (!Y.has_value()) Y = Size.get<sol::optional<int32>>("height");
			if (!X.has_value() || !Y.has_value()) return CmpFail(L, Session, TEXT("element:set_resolution"), TEXT("resolution needs {x=,y=}"));
			if (*X <= 0 || *Y <= 0 || *X > 16384 || *Y > 16384) return CmpFail(L, Session, TEXT("element:set_resolution"), TEXT("resolution must be between 1 and 16384 per axis"));
			FCmpOwnedTransaction Transaction(LOCTEXT("SetResolution", "NeoStack: Set Composure Element Resolution"));
			E->Modify();
			E->ResolutionSource = EInheritedSourceType::Override;
			E->SetRenderResolution(FIntPoint(*X, *Y));
			E->PostEditChange();
			Session.Log(FString::Printf(TEXT("[OK] element:set_resolution -> %dx%d"), *X, *Y));
			return sol::make_object(L, true);
		});

		H.set_function("set_opacity", [WeakElement, &Session](sol::table, double Opacity, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			ACompositingElement* E = WeakElement.Get();
			if (!E) return CmpFail(L, Session, TEXT("element:set_opacity"), TEXT("element no longer valid"));
			if (Opacity < 0.0 || Opacity > 1.0) return CmpFail(L, Session, TEXT("element:set_opacity"), TEXT("opacity must be between 0 and 1"));
			FCmpOwnedTransaction Transaction(LOCTEXT("SetOpacity", "NeoStack: Set Composure Element Opacity"));
			E->Modify();
			E->SetOpacity(static_cast<float>(Opacity));
			E->PostEditChange();
			Session.Log(FString::Printf(TEXT("[OK] element:set_opacity -> %.3f"), Opacity));
			return sol::make_object(L, true);
		});

		H.set_function("set_camera", [WeakElement, &Session](sol::table, sol::object CameraArg, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			ACompositingElement* E = WeakElement.Get();
			if (!E) return CmpFail(L, Session, TEXT("element:set_camera"), TEXT("element no longer valid"));
			ACameraActor* Camera = nullptr;
			if (CameraArg.is<std::string>())
			{
				const FString Path = NeoLuaStr::ToFString(CameraArg.as<std::string>());
				Camera = ResolveCameraActor(Path, E->GetWorld());
				if (!Camera) return CmpFail(L, Session, TEXT("element:set_camera"), FString::Printf(TEXT("camera actor not found: %s"), *Path));
			}
			else if (CameraArg.get_type() != sol::type::lua_nil)
			{
				return CmpFail(L, Session, TEXT("element:set_camera"), TEXT("argument must be an actor path/label string or nil"));
			}
			FCmpOwnedTransaction Transaction(LOCTEXT("SetCamera", "NeoStack: Set Composure Element Camera"));
			E->Modify();
			// SetTargetCamera only writes when CameraSource is Override (CompositingElement.cpp:718-724).
			E->CameraSource = Camera ? ESceneCameraLinkType::Override : ESceneCameraLinkType::Inherited;
			E->SetTargetCamera(Camera);
			E->PostEditChange();
			Session.Log(FString::Printf(TEXT("[OK] element:set_camera -> %s"), Camera ? *Camera->GetPathName() : TEXT("(inherited)")));
			return sol::make_object(L, true);
		});

		H.set_function("render", [WeakElement, &Session](sol::table, sol::optional<sol::table> Opts, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			ACompositingElement* E = WeakElement.Get();
			if (!E) return CmpFail(L, Session, TEXT("element:render"), TEXT("element no longer valid"));
			const bool bCameraCut = Opts.has_value() ? Opts->get_or("camera_cut", false) : false;
			UTexture* Texture = E->RenderCompElement(bCameraCut);
			if (!Texture)
			{
				return CmpFail(L, Session, TEXT("element:render"), TEXT("RenderCompElement returned no texture (the compositing viewport/preview must be active, or the element has no enabled passes)"));
			}
			sol::table Result = L.create_table();
			Result["ok"] = true;
			Result["texture"] = ToStd(Texture->GetPathName());
			Result["class"] = ToStd(Texture->GetClass()->GetName());
			if (UTextureRenderTarget2D* RT = Cast<UTextureRenderTarget2D>(Texture))
			{
				Result["width"] = RT->SizeX;
				Result["height"] = RT->SizeY;
			}
			Session.Log(FString::Printf(TEXT("[OK] element:render -> %s"), *Texture->GetPathName()));
			return sol::make_object(L, Result);
		});

		H.set_function("named_target", [WeakElement, &Session](sol::table, const std::string& Name, sol::optional<double> Percentage, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			ACompositingElement* E = WeakElement.Get();
			if (!E) return CmpFail(L, Session, TEXT("element:named_target"), TEXT("element no longer valid"));
			const double Pct = Percentage.value_or(1.0);
			if (Pct <= 0.0 || Pct > 4.0) return CmpFail(L, Session, TEXT("element:named_target"), TEXT("percentage must be in (0, 4]"));
			UTextureRenderTarget2D* RT = E->RequestNamedRenderTarget(FName(*NeoLuaStr::ToFString(Name)), static_cast<float>(Pct), ETargetUsageFlags::USAGE_None);
			if (!RT) return CmpFail(L, Session, TEXT("element:named_target"), TEXT("RequestNamedRenderTarget returned nullptr (no target pool; is the element rendering?)"));
			sol::table Result = L.create_table();
			Result["ok"] = true;
			Result["path"] = ToStd(RT->GetPathName());
			Result["width"] = RT->SizeX;
			Result["height"] = RT->SizeY;
			Result["format"] = ToStd(NeoLuaEnum::ToString(static_cast<ETextureRenderTargetFormat>(RT->RenderTargetFormat.GetValue())));
			return sol::make_object(L, Result);
		});

		return H;
	}

	sol::table BuildPlayerTargetHandle(sol::state_view& Lua, TWeakObjectPtr<UComposurePlayerCompositingTarget> WeakTarget, FLuaSessionData& Session)
	{
		sol::table H = Lua.create_table();
		if (UComposurePlayerCompositingTarget* T = WeakTarget.Get()) H["path"] = ToStd(T->GetPathName());
		H.set_function("set_render_target", [WeakTarget, &Session](sol::table, const std::string& Path, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			UComposurePlayerCompositingTarget* T = WeakTarget.Get();
			if (!T) return CmpFail(L, Session, TEXT("target:set_render_target"), TEXT("player target no longer valid (PIE ended?)"));
			FString AssetPath = NeoLuaStr::ToFString(Path);
			if (!AssetPath.StartsWith(TEXT("/"))) AssetPath = TEXT("/Game/") + AssetPath;
			UTextureRenderTarget2D* RT = LoadObject<UTextureRenderTarget2D>(nullptr, *AssetPath);
			if (!RT) return CmpFail(L, Session, TEXT("target:set_render_target"), FString::Printf(TEXT("render target not found: %s"), *AssetPath));
			T->SetRenderTarget(RT);
			return sol::make_object(L, true);
		});
		H.set_function("set_player_camera_manager", [WeakTarget, &Session](sol::table, sol::optional<int32> PlayerIndex, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			UComposurePlayerCompositingTarget* T = WeakTarget.Get();
			if (!T) return CmpFail(L, Session, TEXT("target:set_player_camera_manager"), TEXT("player target no longer valid (PIE ended?)"));
			UWorld* PlayWorld = GEditor ? GEditor->PlayWorld.Get() : nullptr;
			if (!PlayWorld) return CmpFail(L, Session, TEXT("target:set_player_camera_manager"), TEXT("requires a play world"));
			int32 Index = 0;
			APlayerCameraManager* Manager = nullptr;
			for (FConstPlayerControllerIterator It = PlayWorld->GetPlayerControllerIterator(); It; ++It, ++Index)
			{
				if (Index == PlayerIndex.value_or(0) && It->IsValid()) { Manager = It->Get()->PlayerCameraManager; break; }
			}
			if (!Manager) return CmpFail(L, Session, TEXT("target:set_player_camera_manager"), TEXT("no player camera manager for that player index"));
			T->SetPlayerCameraManager(Manager);
			return sol::make_object(L, true);
		});
		H.set_function("info", [WeakTarget](sol::table, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			sol::table Info = L.create_table();
			UComposurePlayerCompositingTarget* T = WeakTarget.Get();
			Info["valid"] = T != nullptr;
			if (T)
			{
				Info["path"] = ToStd(T->GetPathName());
				Info["player_camera_manager"] = T->GetPlayerCameraManager() ? ToStd(T->GetPlayerCameraManager()->GetPathName()) : std::string("");
			}
			return sol::make_object(L, Info);
		});
		return H;
	}
}

// ─── Binding ───

static void BindComposure(sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("composure_support", [](sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		sol::table T = L.create_table();
		FString Error;
		TSharedPtr<ICompElementManager> Manager = GetManager(Error);
		T["ok"] = true;
		T["available"] = Manager.IsValid();
		T["plugin_enabled"] = true;
		T["manager_loaded"] = Manager.IsValid();
		T["engine_version"] = ToStd(FString::Printf(TEXT("%d.%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION, ENGINE_PATCH_VERSION));
		T["reason"] = ToStd(Error);
		T["legacy"] = true;
		return sol::make_object(L, T);
	});

	Lua.set_function("composure_list_elements", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		FString Error;
		TSharedPtr<ICompElementManager> Manager = GetManager(Error);
		sol::table Result = L.create_table();
		if (!Manager.IsValid())
		{
			Result["ok"] = false;
			Result["available"] = false;
			Result["supported"] = false;
			Result["error"] = ToStd(Error);
			Result["items"] = L.create_table();
			Result["count"] = 0;
			Session.Log(FString::Printf(TEXT("[FAIL] composure_list_elements -> %s"), *Error));
			return sol::make_object(L, Result);
		}
		TArray<TWeakObjectPtr<ACompositingElement>> Elements;
		Manager->AddAllCompElementsTo(Elements);
		sol::table Items = L.create_table();
		int32 Index = 1;
		for (const TWeakObjectPtr<ACompositingElement>& Weak : Elements)
		{
			if (Weak.IsValid()) Items[Index++] = ElementInfo(L, Weak.Get(), Manager);
		}
		Result["ok"] = true;
		Result["available"] = true;
		Result["items"] = Items;
		Result["count"] = Index - 1;
		return sol::make_object(L, Result);
	});

	Lua.set_function("composure_list_pass_classes", [](sol::optional<std::string> KindOpt, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		sol::table Result = L.create_table();
		sol::table Items = L.create_table();
		int32 Index = 1;
		int32 Only = -1;
		if (KindOpt.has_value() && !KindOpt->empty()) Only = ParseKind(NeoLuaStr::ToFString(*KindOpt));
		for (int32 Kind = 0; Kind < 3; ++Kind)
		{
			if (Only >= 0 && Kind != Only) continue;
			UClass* Base = KindBaseClass(Kind);
			for (TObjectIterator<UClass> It; It; ++It)
			{
				if (!It->IsChildOf(Base) || It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)) continue;
				sol::table Entry = L.create_table();
				Entry["name"] = ToStd(It->GetName());
				Entry["kind"] = ToStd(KindLabel(Kind));
				Entry["path"] = ToStd(It->GetPathName());
				Items[Index++] = Entry;
			}
		}
		Result["items"] = Items;
		Result["count"] = Index - 1;
		return sol::make_object(L, Result);
	});

	Lua.set_function("composure_create_element", [&Session](const std::string& NameStr, sol::optional<std::string> ClassOpt, sol::optional<sol::table> OptsIn, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		FString Error;
		TSharedPtr<ICompElementManager> Manager = GetManager(Error);
		if (!Manager.IsValid()) return CmpFail(L, Session, TEXT("composure_create_element"), Error, true);
		const FString Name = NeoLuaStr::ToFString(NameStr).TrimStartAndEnd();
		if (Name.IsEmpty()) return CmpFail(L, Session, TEXT("composure_create_element"), TEXT("name is required"));
		if (FindElement(Manager, Name)) return CmpFail(L, Session, TEXT("composure_create_element"), FString::Printf(TEXT("an element named '%s' already exists"), *Name));

		UClass* ElementClass = ACompositingElement::StaticClass();
		if (ClassOpt.has_value() && !ClassOpt->empty())
		{
			ElementClass = ResolveClassByName(NeoLuaStr::ToFString(*ClassOpt), ACompositingElement::StaticClass());
			if (!ElementClass) return CmpFail(L, Session, TEXT("composure_create_element"), FString::Printf(TEXT("class '%s' is not an ACompositingElement subclass"), *NeoLuaStr::ToFString(*ClassOpt)));
		}
		if (ElementClass->HasAnyClassFlags(CLASS_Abstract)) return CmpFail(L, Session, TEXT("composure_create_element"), FString::Printf(TEXT("class '%s' is abstract"), *ElementClass->GetName()));

		// Stage the options before spawning anything.
		ACompositingElement* Parent = nullptr;
		TOptional<FIntPoint> Resolution;
		TOptional<float> Opacity;
		ACameraActor* Camera = nullptr;
		bool bCameraRequested = false;
		if (OptsIn.has_value())
		{
			sol::table Opts = *OptsIn;
			if (sol::optional<std::string> ParentName = Opts.get<sol::optional<std::string>>("parent"))
			{
				Parent = FindElement(Manager, NeoLuaStr::ToFString(*ParentName));
				if (!Parent) return CmpFail(L, Session, TEXT("composure_create_element"), FString::Printf(TEXT("parent element not found: %s"), *NeoLuaStr::ToFString(*ParentName)));
			}
			if (sol::optional<sol::table> Res = Opts.get<sol::optional<sol::table>>("resolution"))
			{
				sol::optional<int32> X = Res->get<sol::optional<int32>>("x");
				sol::optional<int32> Y = Res->get<sol::optional<int32>>("y");
				if (!X.has_value() || !Y.has_value() || *X <= 0 || *Y <= 0) return CmpFail(L, Session, TEXT("composure_create_element"), TEXT("resolution needs positive {x=,y=}"));
				Resolution = FIntPoint(*X, *Y);
			}
			if (sol::optional<double> Op = Opts.get<sol::optional<double>>("opacity"))
			{
				if (*Op < 0.0 || *Op > 1.0) return CmpFail(L, Session, TEXT("composure_create_element"), TEXT("opacity must be between 0 and 1"));
				Opacity = static_cast<float>(*Op);
			}
			if (sol::optional<std::string> CameraPath = Opts.get<sol::optional<std::string>>("camera"))
			{
				bCameraRequested = true;
				UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
				Camera = ResolveCameraActor(NeoLuaStr::ToFString(*CameraPath), World);
				if (!Camera) return CmpFail(L, Session, TEXT("composure_create_element"), FString::Printf(TEXT("camera actor not found: %s"), *NeoLuaStr::ToFString(*CameraPath)));
			}
		}

		FCmpOwnedTransaction Transaction(LOCTEXT("CreateElement", "NeoStack: Create Composure Element"));
		TWeakObjectPtr<ACompositingElement> Spawned = Manager->CreateElement(FName(*Name), ElementClass, nullptr, RF_Transactional);
		if (!Spawned.IsValid())
		{
			Transaction.CancelIfOwned();
			return CmpFail(L, Session, TEXT("composure_create_element"), FString::Printf(TEXT("CreateElement returned nullptr (actor name '%s' collides with an existing actor, or no editor world)"), *Name));
		}
		ACompositingElement* Element = Spawned.Get();
		Element->Modify();
		Manager->OnCreateNewElement(Element);
		if (Parent)
		{
			Parent->Modify();
			if (!Manager->AttachCompElement(Parent->GetCompElementName(), Element->GetCompElementName()))
			{
				Session.Log(TEXT("[WARN] composure_create_element -> AttachCompElement returned false; element created without parent"));
			}
		}
		if (Resolution.IsSet())
		{
			Element->ResolutionSource = EInheritedSourceType::Override;
			Element->SetRenderResolution(Resolution.GetValue());
		}
		if (Opacity.IsSet()) Element->SetOpacity(Opacity.GetValue());
		if (bCameraRequested)
		{
			Element->CameraSource = ESceneCameraLinkType::Override;
			Element->SetTargetCamera(Camera);
		}
		Element->PostEditChange();
		Session.Log(FString::Printf(TEXT("[OK] composure_create_element -> %s (%s)"), *Name, *ElementClass->GetName()));
		return MakeElementHandle(L, Element, Session);
	});

	Lua.set_function("composure_get_element", [&Session](const std::string& NameStr, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		FString Error;
		TSharedPtr<ICompElementManager> Manager = GetManager(Error);
		if (!Manager.IsValid()) { Session.Log(FString::Printf(TEXT("[FAIL] composure_get_element -> %s"), *Error)); return sol::lua_nil; }
		ACompositingElement* Element = FindElement(Manager, NeoLuaStr::ToFString(NameStr));
		if (!Element) { Session.Log(FString::Printf(TEXT("[FAIL] composure_get_element -> not found: %s"), *NeoLuaStr::ToFString(NameStr))); return sol::lua_nil; }
		return MakeElementHandle(L, Element, Session);
	});

	Lua.set_function("composure_delete_element", [&Session](const std::string& NameStr, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		FString Error;
		TSharedPtr<ICompElementManager> Manager = GetManager(Error);
		if (!Manager.IsValid()) return CmpFail(L, Session, TEXT("composure_delete_element"), Error, true);
		const FString Name = NeoLuaStr::ToFString(NameStr);
		ACompositingElement* Element = FindElement(Manager, Name);
		if (!Element) return CmpFail(L, Session, TEXT("composure_delete_element"), FString::Printf(TEXT("element not found: %s"), *Name));
		const int32 ChildCount = Element->GetChildElements().Num();
		FCmpOwnedTransaction Transaction(LOCTEXT("DeleteElement", "NeoStack: Delete Composure Element"));
		Element->Modify();
		Manager->DeleteElementAndChildren(FName(*Name), /*bIsCalledFromEditor=*/false);
		if (FindElement(Manager, Name))
		{
			Transaction.CancelIfOwned();
			return CmpFail(L, Session, TEXT("composure_delete_element"), TEXT("element still registered after DeleteElementAndChildren"));
		}
		Session.Log(FString::Printf(TEXT("[OK] composure_delete_element -> %s (+%d children)"), *Name, ChildCount));
		return sol::make_object(L, true);
	});

	Lua.set_function("composure_rename_element", [&Session](const std::string& OldStr, const std::string& NewStr, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		FString Error;
		TSharedPtr<ICompElementManager> Manager = GetManager(Error);
		if (!Manager.IsValid()) return CmpFail(L, Session, TEXT("composure_rename_element"), Error, true);
		const FString OldName = NeoLuaStr::ToFString(OldStr);
		const FString NewName = NeoLuaStr::ToFString(NewStr).TrimStartAndEnd();
		if (NewName.IsEmpty()) return CmpFail(L, Session, TEXT("composure_rename_element"), TEXT("new name is required"));
		ACompositingElement* Element = FindElement(Manager, OldName);
		if (!Element) return CmpFail(L, Session, TEXT("composure_rename_element"), FString::Printf(TEXT("element not found: %s"), *OldName));
		if (FindElement(Manager, NewName)) return CmpFail(L, Session, TEXT("composure_rename_element"), FString::Printf(TEXT("an element named '%s' already exists"), *NewName));
		FCmpOwnedTransaction Transaction(LOCTEXT("RenameElement", "NeoStack: Rename Composure Element"));
		Element->Modify();
		if (!Manager->RenameElement(FName(*OldName), FName(*NewName)))
		{
			Transaction.CancelIfOwned();
			return CmpFail(L, Session, TEXT("composure_rename_element"), TEXT("RenameElement returned false"));
		}
		Session.Log(FString::Printf(TEXT("[OK] composure_rename_element -> %s -> %s"), *OldName, *NewName));
		return sol::make_object(L, true);
	});

	Lua.set_function("composure_attach_element", [&Session](const std::string& ParentStr, const std::string& ChildStr, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		FString Error;
		TSharedPtr<ICompElementManager> Manager = GetManager(Error);
		if (!Manager.IsValid()) return CmpFail(L, Session, TEXT("composure_attach_element"), Error, true);
		ACompositingElement* Parent = FindElement(Manager, NeoLuaStr::ToFString(ParentStr));
		ACompositingElement* Child = FindElement(Manager, NeoLuaStr::ToFString(ChildStr));
		if (!Parent) return CmpFail(L, Session, TEXT("composure_attach_element"), FString::Printf(TEXT("parent not found: %s"), *NeoLuaStr::ToFString(ParentStr)));
		if (!Child) return CmpFail(L, Session, TEXT("composure_attach_element"), FString::Printf(TEXT("child not found: %s"), *NeoLuaStr::ToFString(ChildStr)));
		if (Parent == Child) return CmpFail(L, Session, TEXT("composure_attach_element"), TEXT("an element cannot be its own parent"));
		FCmpOwnedTransaction Transaction(LOCTEXT("AttachElement", "NeoStack: Attach Composure Element"));
		Parent->Modify();
		Child->Modify();
		if (!Manager->AttachCompElement(Parent->GetCompElementName(), Child->GetCompElementName()))
		{
			Transaction.CancelIfOwned();
			return CmpFail(L, Session, TEXT("composure_attach_element"), TEXT("AttachCompElement returned false"));
		}
		Session.Log(FString::Printf(TEXT("[OK] composure_attach_element -> %s <- %s"), *Parent->GetCompElementName().ToString(), *Child->GetCompElementName().ToString()));
		return sol::make_object(L, true);
	});

	Lua.set_function("composure_refresh", [&Session](sol::optional<sol::table> Opts, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		FString Error;
		TSharedPtr<ICompElementManager> Manager = GetManager(Error);
		if (!Manager.IsValid()) return CmpFail(L, Session, TEXT("composure_refresh"), Error, true);
		Manager->RefreshElementsList();
		if (Opts.has_value() && Opts->get_or("redraw", false))
		{
			Manager->RequestRedraw();
		}
		Session.Log(TEXT("[OK] composure_refresh"));
		return sol::make_object(L, true);
	});

	Lua.set_function("composure_create_player_target", [&Session](sol::optional<sol::table> Opts, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UWorld* PlayWorld = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		if (!PlayWorld)
		{
			return CmpFail(L, Session, TEXT("composure_create_player_target"), TEXT("unsupported: requires a play world (start PIE first); the target binds an APlayerCameraManager"), true);
		}
		UComposurePlayerCompositingTarget* Target = UComposureBlueprintLibrary::CreatePlayerCompositingTarget(PlayWorld);
		if (!Target) return CmpFail(L, Session, TEXT("composure_create_player_target"), TEXT("CreatePlayerCompositingTarget returned nullptr"));
		const int32 PlayerIndex = Opts.has_value() ? Opts->get_or("player_index", 0) : 0;
		int32 Index = 0;
		for (FConstPlayerControllerIterator It = PlayWorld->GetPlayerControllerIterator(); It; ++It, ++Index)
		{
			if (Index == PlayerIndex && It->IsValid() && It->Get()->PlayerCameraManager)
			{
				Target->SetPlayerCameraManager(It->Get()->PlayerCameraManager);
				break;
			}
		}
		if (Opts.has_value())
		{
			if (sol::optional<std::string> RTPath = Opts->get<sol::optional<std::string>>("render_target"))
			{
				FString AssetPath = NeoLuaStr::ToFString(*RTPath);
				if (!AssetPath.StartsWith(TEXT("/"))) AssetPath = TEXT("/Game/") + AssetPath;
				if (UTextureRenderTarget2D* RT = LoadObject<UTextureRenderTarget2D>(nullptr, *AssetPath))
				{
					Target->SetRenderTarget(RT);
				}
				else
				{
					Session.Log(FString::Printf(TEXT("[WARN] composure_create_player_target -> render target not found: %s"), *AssetPath));
				}
			}
		}
		Session.Log(TEXT("[OK] composure_create_player_target"));
		return sol::make_object(L, BuildPlayerTargetHandle(L, TWeakObjectPtr<UComposurePlayerCompositingTarget>(Target), Session));
	});
}

namespace NSAIComposureExtension
{
	const TArray<FLuaFunctionDoc>& GetComposureLuaDocs()
	{
		return ComposureDocs;
	}

	void BindComposureLua(sol::state& Lua, FLuaSessionData& Session)
	{
		BindComposure(Lua, Session);
	}
}

#undef LOCTEXT_NAMESPACE

#endif
