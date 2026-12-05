#pragma once
#include "app.h"

void displayBegin();
void displayApplySettings();       // rotation + brightness from cfg
void displayBrightness(uint8_t v);

// Full-screen messages (setup, connecting, errors)
void displayMessage(const char* label, const String& title, const String& line1, const String& line2 = "", bool accentTitle = false,
                    bool rider = false);  // rider: animated side-view cyclist (call displayMessageTick)
bool displayMessageAnimated();
void displayMessageTick();

void displaySplash(const String& greeting, const String& footer);  // boot screen with the KM0 wordmark

// Carousel
void displayPage(int index, int direction);  // direction: 0 = redraw in place, +1/-1 = slide
void displayDump();
bool displayNight(bool on);    // red night skin; true if it changed (caller redraws)
void displayLinkBar(bool on);  // bottom accent bar (Bluetooth setup connected)
bool displayIsAnimated(int index);
void displayShowCard(const Act& a, int count);  // slide-up "new activity" card
bool displayCardActive();
uint32_t displayCardAge();  // ms since the new-activity card appeared, UINT32_MAX when none  // page needs continuous frames
