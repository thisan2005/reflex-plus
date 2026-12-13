#include <GameInput.h>
#include <chrono> // Monotonic timer
#include <fstream>
#include <cstdio>

#pragma comment(lib, "GameInput.lib")

namespace
{
    IGameInput* gameInput = nullptr;
    std::ofstream sampleLog;
}

bool InitializeControllerInput()
{
    if (FAILED(GameInputCreate(&gameInput)))
        return false;

    sampleLog.open("trigger_samples.csv", std::ios::out | std::ios::trunc);
    if (sampleLog)
        sampleLog << "timestamp_us,left_trigger,right_trigger\n";
    return true;
}

bool ReadControllerTriggers(float& left, float& right, long long& timestampUs)
{
    if (!gameInput)
        return false;

    IGameInputReading* reading = nullptr;
    const HRESULT hr = gameInput->GetCurrentReading(GameInputKindGamepad, nullptr, &reading);
    if (FAILED(hr) || !reading)
        return false;

    GameInputGamepadState state;
    const bool hasState = reading->GetGamepadState(&state);
    reading->Release();
    if (!hasState)
        return false;

    left = state.leftTrigger;
    right = state.rightTrigger;
    timestampUs = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();

    if (sampleLog)
        sampleLog << timestampUs << ',' << left << ',' << right << '\n';
	    std::printf("\rTM:%lld,LT:%.6f,RT:%.6f", timestampUs, left, right); //Print to console
		std::fflush(stdout);
    return true;
}

void ShutdownControllerInput()
{
    if (sampleLog)
    {
        sampleLog.flush();
        sampleLog.close();
    }
    if (gameInput)
    {
        gameInput->Release();
        gameInput = nullptr;
    }
}
