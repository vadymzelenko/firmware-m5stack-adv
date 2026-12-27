#pragma once
// What the device shows while the WebUI runs: QR code, address, login and transfer progress.
#include <cstdint>
#include <string>

struct PhoneInfo {
    bool ap = false;       // own access point, otherwise a router
    std::string ssid, wifiPassword;
    std::string ip;
    std::string user, password;
    std::string key;       // one time key inside the page QR code: opens the page without typing
    int clients = 0;       // devices connected to the access point
    bool showWifiQr = false;
    std::string activity;  // last file
    int percent = -1;      // of the running transfer
};

void drawPhoneScreen(const PhoneInfo &info);   // everything
void drawPhoneActivity(const PhoneInfo &info); // only the transfer line
std::string wifiQrText(const std::string &ssid, const std::string &password);
std::string pageQrText(const PhoneInfo &info);
// Draws the code in a white square with the given side. False when the text does not fit.
bool drawQr(int x, int y, int side, const std::string &text);
