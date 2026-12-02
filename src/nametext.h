// nametext: the names over units' heads, drawn after the effects. See nametext.cpp.
#pragma once

#include <d3d9.h>

// Before the client's indexed draw in the world: true when it is the names' text. The draw is then not forwarded, and
// is remembered for NameTextDraw.
bool NameTextTake(IDirect3DDevice9* dev, D3DPRIMITIVETYPE prim, INT baseVertex, UINT minIndex, UINT numVertices,
                  UINT startIndex, UINT primCount);
// After the fog, light, glow and grade, before the first UI draw: the remembered draws, with the world's depth.
void NameTextDraw(IDirect3DDevice9* dev);
void NameTextFrameEnd();                 // at Present: what was not drawn is dropped
void NameTextReset();                    // before Reset: drop every state block (they hold default-pool buffers)
