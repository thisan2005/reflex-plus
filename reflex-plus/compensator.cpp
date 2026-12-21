#include "compensator.h"

#include <cstdio>

namespace
{
	constexpr float kTriggerStartMeasurePos = 0.0f;
	constexpr float kTriggerEndMeasurePos = 0.2f;

	struct TriggerState
	{
		float previousPosition = 0.0f;
		long long startTimestampUs = -1;
		bool havePreviousSample = false;
	};

	TriggerState leftState;
	TriggerState rightState;

	void UpdateSide(const char* triggerName, float currentPosition, long long timestampUs, TriggerState& state)
	{
		if (currentPosition <= kTriggerStartMeasurePos)
		{
			state.startTimestampUs = timestampUs;
		}
		else if (state.havePreviousSample &&
			state.previousPosition < kTriggerEndMeasurePos &&
			currentPosition >= kTriggerEndMeasurePos/* &&
			state.startTimestampUs >= 0*/)
		{
			const long long differenceUs = timestampUs - state.startTimestampUs;
			std::printf("%s Compensator measured time: %lld us\n",
				triggerName, differenceUs);
			std::fflush(stdout);
			state.startTimestampUs = -1;
		}

		state.previousPosition = currentPosition;
		state.havePreviousSample = true;
	}
}

void ResetTriggerCompensator()
{
	leftState = {};
	rightState = {};
}

void UpdateTriggerCompensator(float left, float right, long long timestampUs) // Gets the input position from controller
{
	UpdateSide("LT", left, timestampUs, leftState);
	UpdateSide("RT", right, timestampUs, rightState);
}
