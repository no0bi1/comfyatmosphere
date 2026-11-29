# Computer time: the sky asks for it, nothing is written into the clock

## What changed

- **Follow computer time no longer writes the client's clock.** The client put the server's time back every frame or
  two (the log's `OVERWRITTEN` counts), and when the server's time arrived the sun's light jumped about 60 degrees for a
  frame, once a minute: a screen-wide flicker when the computer's time of day and the server's differ.
- **The five calls in the sky and lighting code that ask the clock for the time** (the lighting at 0x482BD1/0x482BDD,
  the sky colours at 0x6C5F66/0x6C5F72, the sun and moons' place at 0x483DDC) now answer with the computer's time.
  The idea and the call sites are LocalTimeSky.dll's. All five are checked first; if any is not the stock 1.12.1 call,
  the old way (writing the clock) is used and the log says so.
- **The client's clock keeps the server's time.** The minimap clock and `GetGameTime` show it. The sun's light and
  shadows, the night, the lamps and the colour grade read the computer's time through `ClientHour`.
- **Turning it off puts the client's calls back.** So does a hot reload.
- **With LocalTimeSky.dll loaded too**, comfyatmos leaves the calls to it and only follows the computer's time for its
  own effects. It is no longer needed beside comfyatmos.

## Not tested in the game

Built without a Windows toolchain; check `Logs\comfyatmos.log` for `time: the sky's five time calls now answer with
the computer's time`, and that the paired `sun: the table's light moved 60 degrees` lines stop.
