// Copyright 2025 Oversized Sun Inc. All Rights Reserved.
#include "CablingExerciseTrace.h"
#include "HAL/RunnableThread.h"

namespace CablingExercise
{
bool FObservedSource::BeginPoll()
{
	if (Native ? !Native->BeginPoll() : Result.Polls >= static_cast<uint32>(Frames->Num())) return false;
	MouseRequested = KeyboardRequested = MouseOk = KeyboardOk = GamepadOk = false;
	LastMouse = {};
	return true;
}

bool FObservedSource::ReadMouse(GameInputMouseState& State)
{
	MouseRequested = true;
	++Result.MouseReads;
	if (Native) MouseOk = Native->ReadMouse(State);
	else
	{
		MouseOk = (*Frames)[Result.Polls].MouseAvailable;
		if (MouseOk) State = (*Frames)[Result.Polls].Mouse;
	}
	if (MouseOk) { LastMouse = State; ++Result.MouseSuccesses; }
	return MouseOk;
}

bool FObservedSource::ReadKeyboard(GameInputKeyState (&States)[16], uint32& Count)
{
	KeyboardRequested = true;
	++Result.KeyboardReads;
	Count = 0;
	if (Native) KeyboardOk = Native->ReadKeyboard(States, Count);
	else
	{
		const FInputFrame& Frame = (*Frames)[Result.Polls];
		KeyboardOk = Frame.KeyboardAvailable;
		if (KeyboardOk)
		{
			Count = FMath::Min<uint32>(Frame.Keys.Num(), UE_ARRAY_COUNT(States));
			for (uint32 Index = 0; Index < Count; ++Index) States[Index] = Frame.Keys[Index];
		}
	}
	if (KeyboardOk) ++Result.KeyboardSuccesses;
	return KeyboardOk;
}

bool FObservedSource::ReadGamepad(GameInputGamepadState& State)
{
	++Result.GamepadReads;
	if (Native) GamepadOk = Native->ReadGamepad(State);
	else
	{
		GamepadOk = (*Frames)[Result.Polls].GamepadAvailable;
		if (GamepadOk) State = (*Frames)[Result.Polls].Gamepad;
	}
	if (GamepadOk) ++Result.GamepadSuccesses;
	return GamepadOk;
}

void FObservedSource::EndPoll(FCabling& Runner)
{
	uint64_t Packet = 0;
	FString Game, Cable;
	while (Runner.GameThreadControlQueue->Dequeue(Packet))
	{
		Result.GamePackets.Add(Packet);
		Result.PacketPolls.Add(Result.Polls);
		Game += FString::Printf(TEXT("%016llx;"), static_cast<unsigned long long>(Packet));
	}
	while (Runner.CabledThreadControlQueue->Dequeue(Packet))
	{
		Result.CablePackets.Add(Packet);
		Cable += FString::Printf(TEXT("%016llx;"), static_cast<unsigned long long>(Packet));
	}
	const bool Woke = Runner.WakeTransmitThread->Wait(0);
	Result.Wakeups += Woke ? 1 : 0;
	Result.Csv += FString::Printf(TEXT("%u,%d,%d,%lld,%lld,%d,%d,%d,%s,%s,%d\n"),
		Result.Polls, MouseRequested, MouseOk, static_cast<long long>(LastMouse.positionX),
		static_cast<long long>(LastMouse.positionY), KeyboardRequested, KeyboardOk, GamepadOk,
		*Game, *Cable, Woke);
	++Result.Polls;
}

static void WireQueues(FCabling& Runner, uint32 Capacity)
{
	Runner.GameThreadControlQueue = MakeShared<TCircularQueue<uint64_t>>(Capacity);
	Runner.CabledThreadControlQueue = MakeShared<TCircularQueue<uint64_t>>(Capacity);
}

FResult RunTrace(const TArray<FInputFrame>& Frames, bool Threaded, bool InvertY, uint32 StopAfter, uint32 QueueCapacity)
{
	FResult Result;
	FObservedSource Source(Frames, Result);
	Source.StopAfter = StopAfter;
	FCabling Runner(&Source);
	Runner.InvertMouseLookY = InvertY;
	WireQueues(Runner, QueueCapacity);
	if (Threaded)
	{
		TUniquePtr<FRunnableThread> Thread(FRunnableThread::Create(&Runner, TEXT("CablingExercise")));
		if (!Thread) Result.RunCode = 1;
		else Thread->WaitForCompletion(); // Finite source; the original wall-clock scheduler is used, without shortcuts.
	}
	else if (Runner.Init())
	{
		Result.RunCode = Runner.Run();
		Runner.Exit();
	}
	else Result.RunCode = 1;
	return Result;
}

FResult RunNative(uint32 Polls)
{
	FResult Result;
	TUniquePtr<FCablingInputSource> Native = MakeCablingNativeInputSource(Polls);
	FObservedSource Source(*Native, Result);
	FCabling Runner(&Source);
	WireQueues(Runner, 256);
	if (Runner.Init()) { Result.RunCode = Runner.Run(); Runner.Exit(); }
	else Result.RunCode = 1;
	return Result;
}

TArray<FInputFrame> MouseRamp(int64 Baseline, int64 StepX, int64 StepY, int32 Polls)
{
	TArray<FInputFrame> Frames;
	Frames.SetNum(Polls);
	for (int32 Index = 0; Index < Polls; ++Index)
	{
		Frames[Index].Mouse.positionX = Baseline + Index * StepX;
		Frames[Index].Mouse.positionY = Baseline + Index * StepY;
	}
	return Frames;
}

int32 RightX(uint64_t Packet) { return FCableInputPacker::DebiasStick((Packet >> 31) & 2047); }
int32 RightY(uint64_t Packet) { return FCableInputPacker::DebiasStick((Packet >> 20) & 2047); }
}
