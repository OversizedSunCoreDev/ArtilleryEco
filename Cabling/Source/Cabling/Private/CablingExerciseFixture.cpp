// Copyright 2025 Oversized Sun Inc. All Rights Reserved.
#include "CablingExerciseTrace.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include <charconv>

namespace CablingExercise
{
namespace
{
// from_chars checks overflow and consumes an explicitly bounded span; no locale or permissive atoi.
template <typename T>
bool Number(const FString& Cell, T& Value)
{
	const FTCHARToUTF8 Text(*Cell);
	const char* End = Text.Get() + Text.Length();
	const auto Parsed = std::from_chars(Text.Get(), End, Value);
	return Parsed.ec == std::errc() && Parsed.ptr == End;
}

bool Axis(const FString& Cell, float& Value, float Minimum = -1.0f)
{
	return Number(Cell, Value) && FMath::IsFinite(Value) && Value >= Minimum && Value <= 1.0f;
}

bool ParseFrame(const TArray<FString>& Cells, FInputFrame& Frame)
{
	if (Cells.Num() != 14) return false;
	uint32 MouseButtons, MouseAvailable, KeyboardAvailable, GamepadAvailable, GamepadButtons;
	if (!Number(Cells[0], Frame.Mouse.positionX) || !Number(Cells[1], Frame.Mouse.positionY) ||
		!Number(Cells[2], MouseButtons) || MouseButtons > 127 ||
		!Number(Cells[3], MouseAvailable) || MouseAvailable > 1 ||
		!Number(Cells[4], KeyboardAvailable) || KeyboardAvailable > 1 ||
		!Number(Cells[5], GamepadAvailable) || GamepadAvailable > 1 ||
		!Number(Cells[6], GamepadButtons) || GamepadButtons > 16383 ||
		!Axis(Cells[7], Frame.Gamepad.leftThumbstickX) ||
		!Axis(Cells[8], Frame.Gamepad.leftThumbstickY) ||
		!Axis(Cells[9], Frame.Gamepad.rightThumbstickX) ||
		!Axis(Cells[10], Frame.Gamepad.rightThumbstickY) ||
		!Axis(Cells[11], Frame.Gamepad.leftTrigger, 0) ||
		!Axis(Cells[12], Frame.Gamepad.rightTrigger, 0)) return false;
	Frame.Mouse.buttons = static_cast<GameInputMouseButtons>(MouseButtons);
	Frame.MouseAvailable = MouseAvailable != 0;
	Frame.KeyboardAvailable = KeyboardAvailable != 0;
	Frame.GamepadAvailable = GamepadAvailable != 0;
	Frame.Gamepad.buttons = static_cast<GameInputGamepadButtons>(GamepadButtons);
	if (!Cells[13].IsEmpty())
	{
		TArray<FString> Keys;
		Cells[13].ParseIntoArray(Keys, TEXT(";"), false);
		if (Keys.Num() > 16) return false;
		for (const FString& Key : Keys)
		{
			uint32 VirtualKey;
			if (!Number(Key, VirtualKey) || VirtualKey < 1 || VirtualKey > 255) return false;
			GameInputKeyState State = {};
			State.virtualKey = VirtualKey;
			State.codePoint = VirtualKey;
			// Nonzero synthetic scan marker; not a physical keyboard layout translation.
			State.scanCode = VirtualKey;
			Frame.Keys.Add(State);
		}
	}
	return true;
}
}

bool LoadTrace(const FString& Path, TArray<FInputFrame>& Frames, FString& Error)
{
	Frames.Reset();
	const int64 Size = IFileManager::Get().FileSize(*Path);
	FString Text;
	if (Size < 0 || Size > 16 * 1024 * 1024 || !FFileHelper::LoadFileToString(Text, *Path))
	{
		Error = TEXT("Cannot read fixture or file exceeds 16 MiB");
		return false;
	}
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines, false);
	const FString Header = TEXT("mouse_x,mouse_y,mouse_buttons,mouse_available,keyboard_available,gamepad_available,gamepad_buttons,left_x,left_y,right_x,right_y,left_trigger,right_trigger,keys");
	if (Lines.IsEmpty() || Lines[0].TrimStartAndEnd() != Header)
	{
		Error = TEXT("Fixture header does not match the documented 14-column schema");
		return false;
	}
	for (int32 Index = 1; Index < Lines.Num(); ++Index)
	{
		if (Lines[Index].TrimStartAndEnd().IsEmpty()) continue;
		TArray<FString> Cells;
		Lines[Index].ParseIntoArray(Cells, TEXT(","), false);
		for (FString& Cell : Cells) Cell.TrimStartAndEndInline();
		FInputFrame Frame;
		if (Frames.Num() >= 65536 || !ParseFrame(Cells, Frame))
		{
			Error = FString::Printf(TEXT("Invalid fixture row %d: expected bounded numbers; max 65536 polls and 16 keys"), Index + 1);
			Frames.Reset();
			return false;
		}
		Frames.Add(MoveTemp(Frame));
	}
	if (Frames.IsEmpty()) Error = TEXT("Fixture must contain at least one poll");
	return !Frames.IsEmpty();
}
}
