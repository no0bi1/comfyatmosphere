// The sun's depth map of the players and NPCs, made by replaying their draws from the sun. See shadow.cpp.
#pragma once

#include <d3d9.h>

void ShadowRecordConstants(UINT reg, const float* data, UINT count);    // every client vertex-shader upload
void ShadowRecordDraw(IDirect3DDevice9* dev, bool indexed, D3DPRIMITIVETYPE prim, INT baseVertex, UINT minIndex,
                      UINT numVertices, UINT startIndex, UINT primCount);   // before a client draw is forwarded
void ShadowSetRecording(bool recording);           // the world phase begins / ends
void ShadowWorldEnded(IDirect3DDevice9* dev);      // place the draws, replay the units into the map
void ShadowFrameEnd();                             // at Present: drop anything unreplayed
// The map, its texels a side, the camera-relative world -> shadow clip matrix and the yards either side of the
// player; false if there is no map.
bool ShadowMap(IDirect3DTexture9*& tex, int& size, D3DMATRIX& camRelToShadowClip, float& range);
// The camera and viewport depth slice the world was drawn with.
bool ShadowWorldCamera(D3DMATRIX& view, D3DMATRIX& proj, float& minZ, float& maxZ);
bool ShadowIsUnitDraw(IDirect3DDevice9* dev);      // the draw about to be made is a player's or NPC's model
void ShadowReset();                                // before Reset
