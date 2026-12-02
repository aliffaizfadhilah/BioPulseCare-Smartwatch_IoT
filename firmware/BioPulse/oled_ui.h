#pragma once

bool oledInit();
void oledShowSplash();
void oledStartPageTransition(int fromPage, int toPage, unsigned long now);
void updateOledDisplay(unsigned long now);

// Kontrol Game Flappy Bird (Menu 6/7)
bool flappyIsPlaying();
bool flappyIsGameOver();
void flappyStartOrRestart();
void flappyFlap();
void flappyExitToReady();

// Kontrol Game Bom Detonator (Menu 7/7)
bool bombIsPlaying();
bool bombIsGameOver();
void bombStartOrRestart();
void bombCutWire();
void bombExitToReady();
