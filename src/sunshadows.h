// The players' and NPCs' shadows laid on the world. See sunshadows.cpp.
#pragma once

#include <d3d9.h>

void SunShadowsDraw(IDirect3DDevice9* dev, float fogStart, float fogEnd);   // the game's world fog; 0, 0 = none
void SunShadowsReset();                                                     // before Reset
