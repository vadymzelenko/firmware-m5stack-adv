#pragma once
#include <WString.h>

class AsyncWebServer;
extern AsyncWebServer *server; // not null while the web server is running

void loopOptionsWebUi();
void closePhone(); // stops the server and the access point that was started for it
void startWebUi(bool mode_ap = false);
void stopWebUi();
void cleanlyStopWebUiForWiFiFeature();
