#pragma once
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include "certs.h"

// HTTPS GET/POST setup with the bundled root CAs, HTTP/1.0 (no chunked bodies).
void beginHttps(HTTPClient& http, WiFiClientSecure& client, const String& url);
// Whole response body in PSRAM (caller frees), or nullptr + err.
char* readBody(HTTPClient& http, size_t& len, String& err);
// Weather + location refresh; call with netMutex held.
void weatherFetch();
// true when the last weather attempt failed (the sync task then retries it every 2 minutes)
extern volatile bool weatherFailed;
