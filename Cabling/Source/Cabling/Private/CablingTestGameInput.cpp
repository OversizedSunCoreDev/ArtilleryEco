// Copyright 2025 Oversized Sun Inc. All Rights Reserved.
#include "CablingTestGameInput.h"
#include "FCablingRunner.h"

namespace
{
// Minimal thread-confined implementation of the exact vendored GameInput ABI.
// Unsupported APIs fail explicitly. No OS device, service, driver or DLL replacement.
class FTestReading final : public IGameInputReading
{
public:
	GameInputKind Kind = GameInputKindUnknown;
	GameInputMouseState Mouse = {};
	GameInputGamepadState Gamepad = {};
	GameInputKeyState Keys[16] = {};
	uint32 KeyCount = 0;

	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID Id, void** Object) override
	{
		if (!Object) return E_POINTER;
		*Object = nullptr;
		if (Id != __uuidof(IUnknown) && Id != __uuidof(IGameInputReading)) return E_NOINTERFACE;
		*Object = static_cast<IGameInputReading*>(this); AddRef(); return S_OK;
	}
	ULONG STDMETHODCALLTYPE AddRef() override { return ++References; }
	ULONG STDMETHODCALLTYPE Release() override
	{
		const ULONG Remaining = --References;
		if (!Remaining) delete this;
		return Remaining;
	}
	GameInputKind STDMETHODCALLTYPE GetInputKind() override { return Kind; }
	uint64_t STDMETHODCALLTYPE GetSequenceNumber(GameInputKind) override { return 0; }
	uint64_t STDMETHODCALLTYPE GetTimestamp() override { return 0; }
	// Synthetic sources currently model state/availability, not device identities.
	void STDMETHODCALLTYPE GetDevice(IGameInputDevice** Device) override { *Device = nullptr; }
	bool STDMETHODCALLTYPE GetRawReport(IGameInputRawDeviceReport** Report) override { *Report = nullptr; return false; }
	uint32_t STDMETHODCALLTYPE GetControllerAxisCount() override { return 0; }
	uint32_t STDMETHODCALLTYPE GetControllerAxisState(uint32_t, float*) override { return 0; }
	uint32_t STDMETHODCALLTYPE GetControllerButtonCount() override { return 0; }
	uint32_t STDMETHODCALLTYPE GetControllerButtonState(uint32_t, bool*) override { return 0; }
	uint32_t STDMETHODCALLTYPE GetControllerSwitchCount() override { return 0; }
	uint32_t STDMETHODCALLTYPE GetControllerSwitchState(uint32_t, GameInputSwitchPosition*) override { return 0; }
	uint32_t STDMETHODCALLTYPE GetKeyCount() override { return KeyCount; }
	uint32_t STDMETHODCALLTYPE GetKeyState(uint32_t Capacity, GameInputKeyState* States) override
	{
		const uint32 Count = FMath::Min(Capacity, KeyCount);
		for (uint32 Index = 0; Index < Count; ++Index) States[Index] = Keys[Index];
		return Count;
	}
	bool STDMETHODCALLTYPE GetMouseState(GameInputMouseState* State) override { *State = Mouse; return Kind == GameInputKindMouse; }
	uint32_t STDMETHODCALLTYPE GetTouchCount() override { return 0; }
	uint32_t STDMETHODCALLTYPE GetTouchState(uint32_t, GameInputTouchState*) override { return 0; }
	bool STDMETHODCALLTYPE GetMotionState(GameInputMotionState*) override { return false; }
	bool STDMETHODCALLTYPE GetArcadeStickState(GameInputArcadeStickState*) override { return false; }
	bool STDMETHODCALLTYPE GetFlightStickState(GameInputFlightStickState*) override { return false; }
	bool STDMETHODCALLTYPE GetGamepadState(GameInputGamepadState* State) override { *State = Gamepad; return Kind == GameInputKindGamepad; }
	bool STDMETHODCALLTYPE GetRacingWheelState(GameInputRacingWheelState*) override { return false; }
	bool STDMETHODCALLTYPE GetUiNavigationState(GameInputUiNavigationState*) override { return false; }
private:
	ULONG References = 1;
};

class FTestGameInput final : public IGameInput
{
public:
	FTestGameInput(FCabling& InRunner, FCablingInputSource& InSource) : Runner(InRunner), Source(InSource) {}
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID Id, void** Object) override
	{
		if (!Object) return E_POINTER;
		*Object = nullptr;
		if (Id != __uuidof(IUnknown) && Id != __uuidof(IGameInput)) return E_NOINTERFACE;
		*Object = static_cast<IGameInput*>(this); AddRef(); return S_OK;
	}
	ULONG STDMETHODCALLTYPE AddRef() override { return ++References; }
	ULONG STDMETHODCALLTYPE Release() override
	{
		const ULONG Remaining = --References;
		if (!Remaining)
		{
			if (PollComplete) Source.EndPoll(Runner);
			delete this;
		}
		return Remaining;
	}
	uint64_t STDMETHODCALLTYPE GetCurrentTimestamp() override { return 0; }
	HRESULT STDMETHODCALLTYPE GetCurrentReading(GameInputKind Kind, IGameInputDevice*, IGameInputReading** Out) override
	{
		if (!Out) return E_POINTER;
		*Out = nullptr;
		// Run always requests gamepad last, even when Sent gates keyboard/mouse.
		// Observe the completed poll on the next SDK request, never by editing Run's loop.
		if (PollComplete)
		{
			Source.EndPoll(Runner);
			PollComplete = false;
			PollOpen = false;
		}
		if (!PollOpen)
		{
			if (!Source.BeginPoll()) { Runner.Stop(); return E_FAIL; }
			PollOpen = true;
		}
		FTestReading* Reading = new FTestReading;
		Reading->Kind = Kind;
		bool Available = false;
		if (Kind == GameInputKindMouse) Available = Source.ReadMouse(Reading->Mouse);
		else if (Kind == GameInputKindKeyboard) Available = Source.ReadKeyboard(Reading->Keys, Reading->KeyCount);
		else if (Kind == GameInputKindGamepad)
		{
			Available = Source.ReadGamepad(Reading->Gamepad);
			PollComplete = true;
			// Stop on the runner thread. The current poll finishes through the unchanged body.
			if (Source.IsLastPoll()) Runner.Stop();
		}
		if (!Available) { Reading->Release(); return E_FAIL; }
		*Out = Reading;
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE GetNextReading(IGameInputReading*, GameInputKind, IGameInputDevice*, IGameInputReading** Out) override { *Out = nullptr; return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetPreviousReading(IGameInputReading*, GameInputKind, IGameInputDevice*, IGameInputReading** Out) override { *Out = nullptr; return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetTemporalReading(uint64_t, IGameInputDevice*, IGameInputReading** Out) override { *Out = nullptr; return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE RegisterReadingCallback(IGameInputDevice*, GameInputKind, float, void*, GameInputReadingCallback, GameInputCallbackToken* Token) override { if (Token) *Token = 0; return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE RegisterDeviceCallback(IGameInputDevice*, GameInputKind, GameInputDeviceStatus, GameInputEnumerationKind, void*, GameInputDeviceCallback, GameInputCallbackToken* Token) override { if (Token) *Token = 0; return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE RegisterGuideButtonCallback(IGameInputDevice*, void*, GameInputGuideButtonCallback, GameInputCallbackToken* Token) override { if (Token) *Token = 0; return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE RegisterKeyboardLayoutCallback(IGameInputDevice*, void*, GameInputKeyboardLayoutCallback, GameInputCallbackToken* Token) override { if (Token) *Token = 0; return E_NOTIMPL; }
	void STDMETHODCALLTYPE StopCallback(GameInputCallbackToken) override {}
	bool STDMETHODCALLTYPE UnregisterCallback(GameInputCallbackToken, uint64_t) override { return false; }
	HRESULT STDMETHODCALLTYPE CreateDispatcher(IGameInputDispatcher** Out) override { *Out = nullptr; return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE CreateAggregateDevice(GameInputKind, IGameInputDevice** Out) override { *Out = nullptr; return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE FindDeviceFromId(APP_LOCAL_DEVICE_ID const*, IGameInputDevice** Out) override { *Out = nullptr; return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE FindDeviceFromObject(IUnknown*, IGameInputDevice** Out) override { *Out = nullptr; return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE FindDeviceFromPlatformHandle(HANDLE, IGameInputDevice** Out) override { *Out = nullptr; return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE FindDeviceFromPlatformString(LPCWSTR, IGameInputDevice** Out) override { *Out = nullptr; return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE EnableOemDeviceSupport(uint16_t, uint16_t, uint8_t, uint8_t) override { return E_NOTIMPL; }
	void STDMETHODCALLTYPE SetFocusPolicy(GameInputFocusPolicy) override {}
private:
	FCabling& Runner;
	FCablingInputSource& Source;
	ULONG References = 1;
	bool PollOpen = false;
	bool PollComplete = false;
};
}

HRESULT MakeCablingTestGameInput(FCabling& Runner, FCablingInputSource& Source, IGameInput** Input)
{
	if (!Input) return E_POINTER;
	*Input = new FTestGameInput(Runner, Source);
	return S_OK;
}
