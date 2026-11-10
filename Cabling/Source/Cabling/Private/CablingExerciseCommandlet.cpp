// Copyright 2025 Oversized Sun Inc. All Rights Reserved.
#include "CablingExerciseCommandlet.h"
#include "CablingExerciseTrace.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

using namespace CablingExercise;

namespace
{
class FExerciseReport
{
public:
	explicit FExerciseReport(FString InDirectory) : Directory(MoveTemp(InDirectory)) {}
	void Check(const TCHAR* Name, bool Passed, const FString& Detail)
	{
		++Checks;
		Failures += Passed ? 0 : 1;
		// Details are fixed strings or numeric diagnostics, without CSV delimiters.
		Csv += FString::Printf(TEXT("%s,%s,%s\n"), Name, Passed ? TEXT("PASS") : TEXT("FAIL"), *Detail);
		UE_LOG(LogTemp, Display, TEXT("CABLING %s %s: %s"), Passed ? TEXT("PASS") : TEXT("FAIL"), Name, *Detail);
	}
	void Trace(const TCHAR* Name, const FResult& Result)
	{
		Check(*FString::Printf(TEXT("%s.lifecycle"), Name), Result.RunCode == 0 && Result.Polls > 0,
			FString::Printf(TEXT("polls=%u run_code=%u"), Result.Polls, Result.RunCode));
		Check(*FString::Printf(TEXT("%s.queues"), Name), Result.GamePackets == Result.CablePackets,
			FString::Printf(TEXT("game=%d cable=%d"), Result.GamePackets.Num(), Result.CablePackets.Num()));
		Check(*FString::Printf(TEXT("%s.wakeups"), Name), Result.Wakeups == static_cast<uint32>(Result.GamePackets.Num()),
			FString::Printf(TEXT("wakeups=%u packets=%d"), Result.Wakeups, Result.GamePackets.Num()));
		if (!FFileHelper::SaveStringToFile(Result.Csv, *(Directory / (FString(Name) + TEXT(".csv"))))) IoFailed = true;
	}
	int32 Finish()
	{
		if (!FFileHelper::SaveStringToFile(Csv, *(Directory / TEXT("checks.csv")))) IoFailed = true;
		UE_LOG(LogTemp, Display, TEXT("CABLING SUMMARY checks=%d failures=%d io_error=%d output=%s"),
			Checks, Failures, IoFailed, *Directory);
		return IoFailed ? 2 : (Failures ? 1 : 0);
	}
private:
	FString Directory;
	FString Csv = TEXT("check,result,detail\n");
	int32 Checks = 0, Failures = 0;
	bool IoFailed = false;
};

bool HasRightMotion(const FResult& Result)
{
	for (uint64_t Packet : Result.GamePackets)
		if (RightX(Packet) || RightY(Packet)) return true;
	return false;
}

void Plumbing(FExerciseReport& Report)
{
	const TArray<FInputFrame> Frames = MouseRamp(0, 2, -2, 257);
	const FResult First = RunTrace(Frames);
	const FResult Repeat = RunTrace(Frames);
	const FResult Threaded = RunTrace(Frames, true);
	Report.Trace(TEXT("ramp"), First);
	Report.Trace(TEXT("repeat"), Repeat);
	Report.Trace(TEXT("threaded"), Threaded);
	Report.Check(TEXT("determinism"), First.Csv == Repeat.Csv && First.Csv == Threaded.Csv,
		TEXT("identical scripted samples must produce byte-identical synchronous and threaded traces"));
	Report.Check(TEXT("motion_reaches_queues"), HasRightMotion(First), TEXT("mouse motion was packed and emitted by Run"));
	Report.Check(TEXT("finite_source"), First.Polls == 257 && Threaded.Polls == 257, TEXT("EOF terminates Run"));

	const FResult Stopped = RunTrace(Frames, true, false, 7);
	Report.Trace(TEXT("stop"), Stopped);
	Report.Check(TEXT("stop_terminates"), Stopped.Polls == 7, TEXT("Stop ends the worker after poll seven"));
	const FResult TinyQueues = RunTrace(Frames, false, false, 0, 2);
	Report.Trace(TEXT("tiny_queues"), TinyQueues);
	Report.Check(TEXT("drained_small_queues"), TinyQueues.GamePackets == First.GamePackets,
		TEXT("one-packet queues drained every poll must preserve output"));

	const FResult Primed = RunTrace(MouseRamp(123456, 0, 0, 33));
	Report.Trace(TEXT("prime"), Primed);
	Report.Check(TEXT("prime_without_jump"), !HasRightMotion(Primed), TEXT("first absolute position is a baseline not motion"));
	const FResult Inverted = RunTrace(Frames, false, true);
	Report.Trace(TEXT("inverted"), Inverted);
	bool Opposite = First.GamePackets.Num() == Inverted.GamePackets.Num();
	for (int32 Index = 0; Opposite && Index < First.GamePackets.Num(); ++Index)
		Opposite = RightX(First.GamePackets[Index]) == RightX(Inverted.GamePackets[Index]) &&
			RightY(First.GamePackets[Index]) == -RightY(Inverted.GamePackets[Index]);
	Report.Check(TEXT("invert_y"), Opposite, TEXT("Y inversion must not change X or packet count"));

	TArray<FInputFrame> Buttons = MouseRamp(0, 0, 0, 129);
	for (int32 Index = 8; Index < 64; ++Index)
	{
		Buttons[Index].Mouse.buttons = GameInputMouseLeftButton;
		GameInputKeyState Key = {};
		Key.codePoint = 0x57; Key.virtualKey = 0x57; Key.scanCode = 0x11;
		Buttons[Index].Keys.Add(Key);
	}
	const FResult ButtonResult = RunTrace(Buttons);
	Report.Trace(TEXT("keyboard_mouse_buttons"), ButtonResult);
	bool Press = false, Release = false, Forward = false;
	for (uint64_t Packet : ButtonResult.GamePackets)
	{
		if (Packet & (1ULL << 13)) Press = true;
		else if (Press) Release = true;
		Forward |= FCableInputPacker::DebiasStick((Packet >> 42) & 2047) > 0;
	}
	Report.Check(TEXT("key_and_button_press_release"), Press && Release && Forward,
		TEXT("W and mouse-left reach queues and release"));

	TArray<FInputFrame> Gamepad = MouseRamp(0, 0, 0, 257);
	for (FInputFrame& Frame : Gamepad) Frame.GamepadAvailable = true;
	// Warm history before the high-magnitude left-stick/flick path (see review caveats).
	for (int32 Index = 100; Index < 160; ++Index)
	{
		Gamepad[Index].Gamepad.leftThumbstickX = 1.0f;
		Gamepad[Index].Gamepad.rightThumbstickY = -0.5f;
		Gamepad[Index].Gamepad.rightTrigger = 0.75f;
		Gamepad[Index].Gamepad.buttons = GameInputGamepadA;
	}
	for (int32 Index = 180; Index < 196; ++Index) Gamepad[Index].GamepadAvailable = false;
	const FResult PadResult = RunTrace(Gamepad);
	Report.Trace(TEXT("gamepad_reconnect"), PadResult);
	bool PadButton = false, Trigger = false, Flick = false;
	for (uint64_t Packet : PadResult.GamePackets)
	{
		PadButton |= (Packet & GameInputGamepadA) != 0;
		Trigger |= (Packet & (1ULL << 13)) != 0;
		Flick |= (Packet & (1ULL << 14)) != 0;
	}
	Report.Check(TEXT("gamepad_mapping_and_flick"), PadButton && Trigger && Flick,
		TEXT("gamepad A trigger and warmed-history flick emitted"));
}

void CheckAcquisition(FExerciseReport& Report, const FResult& Result)
{
	Report.Check(TEXT("acquire_every_poll"), Result.MouseReads == Result.Polls && Result.KeyboardReads == Result.Polls,
		FString::Printf(TEXT("polls=%u mouse_requests=%u keyboard_requests=%u"), Result.Polls, Result.MouseReads, Result.KeyboardReads));
}

void ClickPhase(FExerciseReport& Report, int32 Phase)
{
	TArray<FInputFrame> Pulse = MouseRamp(0, 0, 0, 33);
	Pulse[8 + Phase].Mouse.buttons = GameInputMouseLeftButton;
	const FResult Result = RunTrace(Pulse);
	const FString Name = FString::Printf(TEXT("click_phase_%d"), Phase);
	Report.Trace(*Name, Result);
	bool Seen = false;
	for (uint64_t Packet : Result.GamePackets) Seen |= (Packet & (1ULL << 13)) != 0;
	Report.Check(*Name, Seen, TEXT("single-poll mouse press must survive each send-window phase"));
}

void Regressions(FExerciseReport& Report)
{
	const FResult Small = RunTrace(MouseRamp(0, 1, 1));
	const FResult Large = RunTrace(MouseRamp(1LL << 24, 1, 1));
	Report.Trace(TEXT("origin_small"), Small);
	Report.Trace(TEXT("origin_large"), Large);
	Report.Check(TEXT("absolute_translation_invariance"), Small.GamePackets == Large.GamePackets && Small.PacketPolls == Large.PacketPolls,
		TEXT("same deltas at origin and 2^24 must produce identical packets"));
	CheckAcquisition(Report, Small);

	TArray<FInputFrame> NoKeyboard = MouseRamp(0, 2, 0);
	for (FInputFrame& Frame : NoKeyboard) Frame.KeyboardAvailable = false;
	const FResult MouseOnly = RunTrace(NoKeyboard);
	Report.Trace(TEXT("mouse_without_keyboard"), MouseOnly);
	Report.Check(TEXT("mouse_independent_of_keyboard"), HasRightMotion(MouseOnly),
		TEXT("successful mouse readings must not require a successful keyboard reading"));

	for (int32 Phase = 0; Phase < 4; ++Phase) ClickPhase(Report, Phase);

	const float OneY = FCabling::ShapeMouseAxisToDeflection(1, Cabling::DefaultMouseSensitivityY);
	Report.Check(TEXT("one_vertical_count_survives"), FCableInputPacker::IntegerizedStick(OneY) != FCableInputPacker::zero_encoding,
		FString::Printf(TEXT("one Y count shapes to %.9f before packing"), OneY));
	Report.Check(TEXT("packer_sign"), FCableInputPacker::DebiasStick(FCableInputPacker::IntegerizedStick(0.094)) > 0,
		TEXT("positive value immediately outside the deadzone must remain positive"));
	Report.Check(TEXT("packer_nonzero_collision"), FCableInputPacker::IntegerizedStick(-120.0 / 1024) != FCableInputPacker::zero_encoding,
		TEXT("valid negative input must not collide with the neutral sentinel"));
}
}

UCablingExerciseCommandlet::UCablingExerciseCommandlet()
{
	IsClient = false;
	IsServer = false;
	IsEditor = true;
	LogToConsole = true;
	ShowErrorCount = true;
}

int32 UCablingExerciseCommandlet::Main(const FString& Params)
{
	FString Suite = TEXT("all"), Source = TEXT("scripted"), Output, TracePath, ExpectedPath, Repro;
	int32 Phase = 0;
	FParse::Value(*Params, TEXT("Suite="), Suite);
	FParse::Value(*Params, TEXT("Source="), Source);
	FParse::Value(*Params, TEXT("Output="), Output);
	FParse::Value(*Params, TEXT("Trace="), TracePath);
	FParse::Value(*Params, TEXT("Expected="), ExpectedPath);
	FParse::Value(*Params, TEXT("Repro="), Repro);
	FParse::Value(*Params, TEXT("Phase="), Phase);
	if (FParse::Param(*Params, TEXT("help")))
	{
		UE_LOG(LogTemp, Display, TEXT("CablingExercise -Suite=all|plumbing|regression -Source=scripted|native -Polls=512 -Output=<directory> -Trace=<input.csv> [-Expected=<fixture-output.csv>] -Repro=acquisition|click [-Phase=0..3]"));
		return 0;
	}
	if ((Suite != TEXT("all") && Suite != TEXT("plumbing") && Suite != TEXT("regression")) ||
		(Source != TEXT("scripted") && Source != TEXT("native")) ||
		(!TracePath.IsEmpty() && Source != TEXT("scripted")) || (!ExpectedPath.IsEmpty() && TracePath.IsEmpty()) ||
		(!Repro.IsEmpty() && (Source != TEXT("scripted") || !TracePath.IsEmpty() ||
			(Repro != TEXT("acquisition") && Repro != TEXT("click")))) || Phase < 0 || Phase > 3)
	{
		UE_LOG(LogTemp, Error, TEXT("Invalid Suite, Source, Repro, Phase or incompatible arguments; use -help"));
		return 2;
	}
	TArray<FInputFrame> Fixture;
	FString FixtureError, Expected;
	if (!TracePath.IsEmpty() && !LoadTrace(TracePath, Fixture, FixtureError))
	{
		UE_LOG(LogTemp, Error, TEXT("%s: %s"), *TracePath, *FixtureError);
		return 2;
	}
	if (!ExpectedPath.IsEmpty() && !FFileHelper::LoadFileToString(Expected, *ExpectedPath))
	{
		UE_LOG(LogTemp, Error, TEXT("Cannot read expected trace: %s"), *ExpectedPath);
		return 2;
	}
	if (Output.IsEmpty()) Output = FPaths::ProjectSavedDir() / TEXT("CablingExercise") / FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"));
	Output = FPaths::ConvertRelativePathToFull(Output);
	if (!IFileManager::Get().MakeDirectory(*Output, true)) return 2;
	FExerciseReport Report(Output);
	if (Repro == TEXT("acquisition"))
	{
		const FResult Result = RunTrace(MouseRamp(0, 1, 1));
		Report.Trace(TEXT("acquisition"), Result);
		CheckAcquisition(Report, Result);
	}
	else if (Repro == TEXT("click")) ClickPhase(Report, Phase);
	else if (!TracePath.IsEmpty())
	{
		const FResult Result = RunTrace(Fixture);
		const FResult Threaded = RunTrace(Fixture, true);
		Report.Trace(TEXT("fixture"), Result);
		Report.Trace(TEXT("fixture_threaded"), Threaded);
		Report.Check(TEXT("fixture_complete"), Result.Polls == static_cast<uint32>(Fixture.Num()), TEXT("all fixture polls consumed"));
		Report.Check(TEXT("fixture_determinism"), Result.Csv == Threaded.Csv, TEXT("fixture synchronous and threaded output must match"));
		if (!ExpectedPath.IsEmpty())
			Report.Check(TEXT("fixture_expected"), Result.Csv == Expected, TEXT("complete per-poll trace must match supplied golden"));
	}
	else if (Source == TEXT("native"))
	{
		int32 Polls = 512;
		FParse::Value(*Params, TEXT("Polls="), Polls);
		if (Polls < 1 || Polls > 65536) return 2;
		const FResult Result = RunNative(Polls);
		Report.Trace(TEXT("native"), Result);
		Report.Check(TEXT("native_input_available"), Result.MouseSuccesses + Result.KeyboardSuccesses + Result.GamepadSuccesses > 0,
			FString::Printf(TEXT("mouse=%u keyboard=%u gamepad=%u"), Result.MouseSuccesses, Result.KeyboardSuccesses, Result.GamepadSuccesses));
		Report.Check(TEXT("native_bounded"), Result.Polls == static_cast<uint32>(Polls), TEXT("native loop terminates at requested poll count"));
	}
	else
	{
		if (Suite != TEXT("regression")) Plumbing(Report);
		if (Suite != TEXT("plumbing")) Regressions(Report);
	}
	return Report.Finish();
}
