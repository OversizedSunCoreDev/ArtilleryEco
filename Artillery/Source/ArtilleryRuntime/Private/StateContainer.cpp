#include "StateContainer.h"

void FArtilleryDataBuffer::Reset()
{
	// Zero-init most members
	*this = {};
	
	// Jolt state container requires manual cleaning
	PhysicsData.Clear();
}

void FArtilleryDataBuffer::CopyFrom(const FArtilleryDataBuffer& Other)
{
	// Do the regular = operator overload as it covers 90% of what we want
	*this = Other;
}
