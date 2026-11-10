// Copyright 2025 Oversized Sun Inc. All Rights Reserved.
#include "CablingInputSource.h"

namespace
{
class FNativeCablingInputSource final : public FCablingInputSource
{
public:
	explicit FNativeCablingInputSource(uint32 InMaxPolls) : MaxPolls(InMaxPolls) {}
	~FNativeCablingInputSource() override
	{
		if (Gamepad) Gamepad->Release();
		if (Input) Input->Release();
	}

	bool IsLastPoll() const override { return MaxPolls && Polls >= MaxPolls; }

	bool BeginPoll() override
	{
		if (MaxPolls && Polls >= MaxPolls) return false;
		++Polls;
		if (!Input) GameInputCreate(&Input);
		return true;
	}

	bool ReadMouse(GameInputMouseState& State) override
	{
		IGameInputReading* Reading = nullptr;
		if (!Input || FAILED(Input->GetCurrentReading(GameInputKindMouse, nullptr, &Reading))) return false;
		const bool Valid = Reading->GetMouseState(&State);
		Reading->Release();
		return Valid;
	}

	bool ReadKeyboard(GameInputKeyState (&States)[16], uint32& Count) override
	{
		Count = 0;
		IGameInputReading* Reading = nullptr;
		if (!Input || FAILED(Input->GetCurrentReading(GameInputKindKeyboard, nullptr, &Reading))) return false;
		// The API takes buffer CAPACITY and returns the actual written count, not GetKeyCount().
		Count = Reading->GetKeyState(UE_ARRAY_COUNT(States), States);
		Reading->Release();
		return true;
	}

	bool ReadGamepad(GameInputGamepadState& State) override
	{
		IGameInputReading* Reading = nullptr;
		if (!Input || FAILED(Input->GetCurrentReading(GameInputKindGamepad, Gamepad, &Reading)))
		{
			if (Gamepad) Gamepad->Release();
			Gamepad = nullptr;
			return false;
		}
		if (!Gamepad) Reading->GetDevice(&Gamepad);
		const bool Valid = Reading->GetGamepadState(&State);
		Reading->Release();
		return Valid;
	}

private:
	IGameInput* Input = nullptr;
	IGameInputDevice* Gamepad = nullptr;
	uint32 MaxPolls = 0;
	uint32 Polls = 0;
};
}

TUniquePtr<FCablingInputSource> MakeCablingNativeInputSource(uint32 MaxPolls)
{
	return MakeUnique<FNativeCablingInputSource>(MaxPolls);
}
