// Reading the running client: the camera, the units and the clock. See client.cpp.
#pragma once

bool ClientCamera(float cam[3]);      // camera world position
bool ClientPlayer(float pos[3]);      // local player world position (feet); on a ship or zeppelin, the camera's
void ClientFrameEnd();                // at Present: the player's object is looked up again next frame
bool ClientHour(float& hour);         // the game's time of day, 0..24
// A unit or player: UNIT_FIELD_DISPLAYID and UNIT_FIELD_MOUNTDISPLAYID (CreatureDisplayInfo.dbc rows, mount 0 on
// foot), whether it is stealthed, whether it is the local player, and whether it is a corpse or a ghost.
struct ClientUnit { float pos[3]; unsigned display, mount, bytes1; bool stealthed, self, dead; };
int  ClientUnitList(ClientUnit* out, int max);   // every unit and player; the count
