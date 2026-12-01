# The frame rate no longer drops part-way through a session

Three checks that tell textures apart (the rain splash, the rain mist, and a building's water against its lava
and slime) remember their answer for each texture. They stopped remembering once they held 256, 256 and 512
textures, and from then on every new texture was checked again on every draw of every frame: locked, compared
pixel by pixel, and for the splash and the liquids written to the log. The frame rate dropped by about a fifth at a
random point of a session (when the list filled) and stayed down until the game was restarted. One session's log
held 68,328 splash checks of only 58 textures.

Now each list empties itself when it reaches 4,096 textures and keeps remembering, so a texture is checked and
logged once.
