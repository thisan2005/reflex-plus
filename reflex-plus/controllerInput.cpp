#include <GameInput.h>
#include "compensator.h"
#include <chrono> // Monotonic timer
#include <fstream>
#include <cstdio>
#include <thread>
#include <mutex>
#include <condition_variable>

#pragma comment(lib, "GameInput.lib")

namespace
{
    IGameInput* gameInput = nullptr;
    std::ofstream sampleLog;
    bool havePrevious = false;
    float previousLeft = 0.0f;
    float previousRight = 0.0f;
    long long leftLatencyUs = -1, rightLatencyUs = -1;
    double leftTotalUs = 0.0, rightTotalUs = 0.0;
    unsigned long long leftCount = 0, rightCount = 0;
    constexpr float kHalfTriggerPosition = 0.5f; //Trigger position to detect half position
    long long leftHalfTimestampUs = -1;
    long long rightHalfTimestampUs = -1;
    std::mutex averageMutex;
    std::condition_variable averageWake;
    std::thread averageThread;
    bool stopAverage = false;

    void ReportAverageLatency()
    {
        std::unique_lock<std::mutex> lock(averageMutex);
        while (!averageWake.wait_for(lock, std::chrono::milliseconds(400), [] { return stopAverage; }))
        {
            const double leftAvg = leftCount ? leftTotalUs / leftCount : 0.0;
            const double rightAvg = rightCount ? rightTotalUs / rightCount : 0.0;
            const auto ltSamples = leftCount;
            const auto rtSamples = rightCount;
            lock.unlock();
            std::printf("\r Controller to Application Latency \n LT avg:%.1f us (%llu) \n RT avg:%.1f us (%llu)",
                leftAvg, ltSamples, rightAvg, rtSamples);
            std::fflush(stdout);
            lock.lock();
        }
    }
}

bool InitializeControllerInput()
{
    havePrevious = false;
    ResetTriggerCompensator();
    leftLatencyUs = rightLatencyUs = -1;
    leftTotalUs = rightTotalUs = 0.0;
    leftCount = rightCount = 0;
    if (FAILED(GameInputCreate(&gameInput)))
        return false;

    sampleLog.open("trigger_samples.csv", std::ios::out | std::ios::trunc); // For text file logging

    stopAverage = false;
    averageThread = std::thread(ReportAverageLatency);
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

    //Measure the latency between input and receiving at the application (Estimation)
    uint64_t inputTime = reading->GetTimestamp();
    uint64_t receivedTime = gameInput->GetCurrentTimestamp();
    const long long softwareLatency = receivedTime >= inputTime 
        ? static_cast<long long>(receivedTime - inputTime) : -1;

    reading->Release();
    if (!hasState)
        return false;

    left = state.leftTrigger;
    right = state.rightTrigger;

    //Monotic time reading for timestamping
    timestampUs = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();

    //Getting small measure to reference with LUT
    UpdateTriggerCompensator(left, right, timestampUs);

	//Detecting changes in trigger values to calculate average latency for each trigger.
    const bool leftChanged = havePrevious && left != previousLeft;
    const bool rightChanged = havePrevious && right != previousRight;
    const bool leftReachedHalf =
        havePrevious &&
        previousLeft < kHalfTriggerPosition &&
        left >= kHalfTriggerPosition;

    const bool rightReachedHalf =
        havePrevious &&
        previousRight < kHalfTriggerPosition &&
        right >= kHalfTriggerPosition;

    //DEBUG ONLY
    if (leftReachedHalf)
    {
        std::printf("LT reached 0.5 at %lld us\n", timestampUs);
    }
    if (rightReachedHalf)
    {
        std::printf("RT reached 0.5 at %lld us\n", timestampUs);
    }

    if (leftChanged) leftLatencyUs = softwareLatency;
    if (rightChanged) rightLatencyUs = softwareLatency;
    {
        std::lock_guard<std::mutex> lock(averageMutex);
        if (leftChanged && softwareLatency >= 0)
        {
            leftTotalUs += softwareLatency;
            ++leftCount;
        }
        if (rightChanged && softwareLatency >= 0)
        {
            rightTotalUs += softwareLatency;
            ++rightCount;
        }
    }
    previousLeft = left;
    previousRight = right;
    havePrevious = true;
    return true;
}

void ShutdownControllerInput()
{
    {
        std::lock_guard<std::mutex> lock(averageMutex);
        stopAverage = true;
    }
    averageWake.notify_one();
    if (averageThread.joinable())
        averageThread.join();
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
