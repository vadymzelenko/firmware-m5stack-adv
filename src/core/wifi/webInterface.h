#pragma once
#include <WString.h>

class AsyncWebServer;
extern AsyncWebServer *server; // not null while the web server is running

void loopOptionsWebUi();
void startWebUi(bool mode_ap = false);
void stopWebUi();
void cleanlyStopWebUiForWiFiFeature();
