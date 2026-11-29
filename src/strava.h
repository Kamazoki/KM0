#pragma once
#include "app.h"

// Exchange an OAuth authorization code for tokens. Fills cfg + athlete name.
bool stravaExchangeCode(const String& clientId, const String& secret, const String& code, String& err);

// Start the background sync task (runs forever, every cfg.refreshMin).
void syncStart();
// Ask the sync task to run now.
void syncNow();

void powerCacheInit();
void powerCacheClear();
