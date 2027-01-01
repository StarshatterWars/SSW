/*  Project Starshatter Wars
    Fractal Dev Games
    Copyright (C) 2024. All Rights Reserved.

    SUBSYSTEM:    Foundation
    FILE:         Types.h
    AUTHOR:       Carlos Bott
*/

#pragma once

#include "CoreMinimal.h"
#include "LinuxLegacy.h"
// Epic's wrapper shields UE headers from Windows API macro pollution.
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include <windowsx.h>
// Keep the Win32 macro out of Slate accessibility declarations.
#ifdef GetNextSibling
#undef GetNextSibling
#endif
#endif
#include <assert.h>
#include <math.h>
#include <limits.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

// Windows 'GetObject' macro would rewrite Chaos::FImplicitObject::GetObject<T>
// into GetObjectW<T> and break Unreal Engine 5.7 builds.
#ifdef GetObject
#undef GetObject
#endif

// ---------------------------------------------------------------------
// Minimal VK_* keys used by legacy code
// ---------------------------------------------------------------------
#ifndef VK_RETURN
#define VK_RETURN 0x0D
#endif
#ifndef VK_ESCAPE
#define VK_ESCAPE 0x1B
#endif

// ---------------------------------------------------------------------
// Legacy DrawText-style flags (DT_*)
// ---------------------------------------------------------------------
#ifndef DT_LEFT
#define DT_LEFT        0x00000000
#endif
#ifndef DT_CENTER
#define DT_CENTER      0x00000001
#endif
#ifndef DT_RIGHT
#define DT_RIGHT       0x00000002
#endif
#ifndef DT_WORDBREAK
#define DT_WORDBREAK   0x00000010
#endif
#ifndef DT_SINGLELINE
#define DT_SINGLELINE  0x00000020
#endif

// ---------------------------------------------------------------------
// Useful legacy constants
// ---------------------------------------------------------------------
#ifndef PI
#define PI 3.14159265358979323846
#endif
