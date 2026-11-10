// Copyright 2025 Oversized Sun Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
THIRD_PARTY_INCLUDES_START
#include "Microsoft/AllowMicrosoftPlatformTypes.h"
#include "Microsoft/HideMicrosoftPlatformTypes.h"
#include <GameInput.h>
THIRD_PARTY_INCLUDES_END

class FCabling;

// Test-only data source behind an IGameInput substitute. Run's scheduler and body stay intact.
// A supplied source must outlive the runner/thread. Sources are used on the runner thread only.
class FCablingInputSource
{
public:
	virtual ~FCablingInputSource() = default;
	virtual bool IsLastPoll() const = 0;
	virtual bool BeginPoll() = 0;
	virtual bool ReadMouse(GameInputMouseState& State) = 0;
	virtual bool ReadKeyboard(GameInputKeyState (&States)[16], uint32& Count) = 0;
	virtual bool ReadGamepad(GameInputGamepadState& State) = 0;
	virtual void EndPoll(FCabling& Runner) {}
};

// Test-only native reader for bounded headless smoke runs. The game's default uses GameInput directly.
TUniquePtr<FCablingInputSource> MakeCablingNativeInputSource(uint32 MaxPolls = 0);
