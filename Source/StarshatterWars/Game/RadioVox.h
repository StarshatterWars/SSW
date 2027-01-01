/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (c) 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         RadioVox.h
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR: John DiCamillo
	ORIGINAL STUDIO: Destroyer Studios LLC

	OVERVIEW
	========
	View class for Radio Communications HUD Overlay
*/

#pragma once

#include "UObject/StrongObjectPtr.h"
#include "Types.h"
#include "List.h"
#include "Text.h"

// +--------------------------------------------------------------------+

class Element;
class Ship;
class RadioMessage;
class USoundBase;
class UAudioComponent;
class UObject;

// +--------------------------------------------------------------------+

class RadioVox
{
	friend class RadioVoxController;

public:
	static const char* TYPENAME() { return "RadioVox"; }

	RadioVox(int channel, const char* path, const char* message = 0);
	virtual ~RadioVox();

	// Operations:
	virtual bool      AddPhrase(const char* key);
	virtual bool      Start();
    void SetHUDSource(int Source) { HUDSource = Source; }

	static void       Initialize(UObject* WorldContext = nullptr);
	static void       Close();
    static void       DiscardMessages();
    static void       PilotCall(const Ship* Pilot, int Call);

protected:
	virtual bool      Update();

	Text              path;
	Text              message;
    TArray<TStrongObjectPtr<USoundBase>> PhraseAssets;
    TStrongObjectPtr<UAudioComponent> PlayingAudio;
	int               index;
	int               channel;
    int HUDSource = 0;
};
