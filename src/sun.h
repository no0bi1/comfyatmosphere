// The direction the shadows are cast from. See sun.cpp.
#pragma once

void  SunFrameStart();                  // a new frame
bool  ShadowSunDirection(float dir[3]); // world direction TO the sun (at night, a moon); false without the clock
float NightWeight(float hour);          // 0 by day, 1 at night, by [night] dusk, dawn and fade
