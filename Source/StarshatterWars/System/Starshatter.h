/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (C) 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         Starshatter.h
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR AND STUDIO:
	John DiCamillo / Destroyer Studios LLC
*/

#pragma once

#include "CoreMinimal.h"
#include "Types.h"
#include "Game.h"
#include "KeyMap.h"
#include "Text.h"
#include "GameStructs.h"

// Compatibility bridge for the HUD key map, radio chat and nested cutscenes.
// Unreal owns application startup, presentation and mission transitions.
class Starshatter : public Game
{
public:
    Starshatter();
    ~Starshatter() override;
    bool Init() override;

    static Starshatter* GetInstance() { return instance; }
    KeyMap& GetKeyMap() { return keycfg; }

    int GetChatMode() const { return chat_mode; }
    void SetChatMode(int c);
    const char* GetChatText() const { return chat_text.data(); }

    void BeginCutscene();
    void EndCutscene();
    bool InCutscene() const { return cutscene > 0; }

private:
    static Starshatter* instance;
    KeyMap keycfg;
    int cutscene = 0;
    int chat_mode = 0;
    Text chat_text;
};
