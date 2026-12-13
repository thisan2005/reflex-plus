#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

bool InitializeControllerInput();
bool ReadControllerTriggers(float& left, float& right, long long& timestampUs);
void LogControllerSampleToConsole(float left, float right, long long timestampUs);
void ShutdownControllerInput();
int RunControllerUI(HINSTANCE instance, int showCommand);
