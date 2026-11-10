// Copyright 2025 Oversized Sun Inc. All Rights Reserved.
#pragma once
#include "FCablingRunner.h"
#include "CablingInputSource.h"

namespace CablingExercise
{
struct FInputFrame
{
	GameInputMouseState Mouse = {};
	GameInputGamepadState Gamepad = {};
	TArray<GameInputKeyState> Keys;
	bool MouseAvailable = true;
	bool KeyboardAvailable = true;
	bool GamepadAvailable = false;
};

struct FResult
{
	TArray<uint64_t> GamePackets;
	TArray<uint64_t> CablePackets;
	TArray<uint32> PacketPolls;
	uint32 Polls = 0;
	uint32 MouseReads = 0;
	uint32 KeyboardReads = 0;
	uint32 GamepadReads = 0;
	uint32 MouseSuccesses = 0;
	uint32 KeyboardSuccesses = 0;
	uint32 GamepadSuccesses = 0;
	uint32 Wakeups = 0;
	uint32 RunCode = 0;
	FString Csv = TEXT("poll,mouse_requested,mouse_ok,mouse_x,mouse_y,keyboard_requested,keyboard_ok,gamepad_ok,game_packet,cable_packet,wakeup\n");
};

// Native and scripted acquisition are observed by the same decorator; neither replaces Run().
class FObservedSource final : public FCablingInputSource
{
public:
	FObservedSource(const TArray<FInputFrame>& InFrames, FResult& InResult)
		: Frames(&InFrames), Result(InResult) {}
	FObservedSource(FCablingInputSource& InNative, FResult& InResult)
		: Native(&InNative), Result(InResult) {}
	bool IsLastPoll() const override
	{
		return (StopAfter && Result.Polls + 1 >= StopAfter) ||
			(Native ? Native->IsLastPoll() : Result.Polls + 1 >= static_cast<uint32>(Frames->Num()));
	}
	bool BeginPoll() override;
	bool ReadMouse(GameInputMouseState& State) override;
	bool ReadKeyboard(GameInputKeyState (&States)[16], uint32& Count) override;
	bool ReadGamepad(GameInputGamepadState& State) override;
	void EndPoll(FCabling& Runner) override;
	uint32 StopAfter = 0;
private:
	const TArray<FInputFrame>* Frames = nullptr;
	FCablingInputSource* Native = nullptr;
	FResult& Result;
	GameInputMouseState LastMouse = {};
	bool MouseRequested = false, KeyboardRequested = false;
	bool MouseOk = false, KeyboardOk = false, GamepadOk = false;
};

FResult RunTrace(const TArray<FInputFrame>& Frames, bool Threaded = false, bool InvertY = false,
	uint32 StopAfter = 0, uint32 QueueCapacity = 256);
FResult RunNative(uint32 Polls);
bool LoadTrace(const FString& Path, TArray<FInputFrame>& Frames, FString& Error);
TArray<FInputFrame> MouseRamp(int64 Baseline, int64 StepX, int64 StepY, int32 Polls = 65);
int32 RightX(uint64_t Packet);
int32 RightY(uint64_t Packet);
}
