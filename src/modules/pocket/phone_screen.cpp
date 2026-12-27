#include "phone_screen.h"
#include "ui.h"
#include <new>
#include "qrcodegen/qrcodegen.h"

using namespace gfx;

std::string wifiQrText(const std::string &ssid, const std::string &password) {
    auto escape = [](const std::string &s) {
        std::string out;
        for (char c : s) {
            if (strchr("\\;,:\"", c)) out += '\\';
            out += c;
        }
        return out;
    };
    if (password.empty()) return "WIFI:T:nopass;S:" + escape(ssid) + ";;";
    return "WIFI:T:WPA;S:" + escape(ssid) + ";P:" + escape(password) + ";;";
}

std::string pageQrText(const PhoneInfo &i) { return "http://" + i.ip + "/?k=" + i.key; }

bool drawQr(int x, int y, int side, const std::string &text) {
    constexpr int MAX_VERSION = 10, SIZE = qrcodegen_BUFFER_LEN_FOR_VERSION(MAX_VERSION);
    std::unique_ptr<uint8_t[]> code(new (std::nothrow) uint8_t[SIZE]), temp(new (std::nothrow) uint8_t[SIZE]);
    // The smallest code possible: on this screen big modules matter more than error correction
    if (!code || !temp ||
        !qrcodegen_encodeText(
            text.c_str(), temp.get(), code.get(), qrcodegen_Ecc_LOW, 1, MAX_VERSION, qrcodegen_Mask_AUTO, true
        ))
        return false;
    int n = qrcodegen_getSize(code.get());
    int scale = side / (n + 4); // at least two light modules around the code
    if (!scale) return false;
    fill(x, y, side, side, 0xFFFF);
    int off = (side - n * scale) / 2;
    for (int row = 0; row < n; row++) {
        for (int col = 0; col < n; col++) {
            int from = col;
            while (col < n && qrcodegen_getModule(code.get(), col, row)) col++;
            if (col > from) fill(x + off + from * scale, y + off + row * scale, (col - from) * scale, scale, 0);
        }
    }
    return true;
}

static constexpr int QR_SIDE = H - ui::BODY_Y - ui::FOOTER_H - 4, TEXT_X = QR_SIDE + 10;

void drawPhoneActivity(const PhoneInfo &i) {
    Colors c = colors();
    const int y = 98, cells = (W - TEXT_X) / 6;
    text(TEXT_X, y, ui::ellipsis(i.activity, cells).c_str(), cells, S, c.dim, c.bg);
    int w = W - TEXT_X - 8, done = i.percent < 0 ? 0 : w * i.percent / 100;
    fill(TEXT_X, y + 11, done, 5, c.accent);
    fill(TEXT_X + done, y + 11, w - done, 5, i.percent < 0 ? c.bg : c.panel);
}

void drawPhoneScreen(const PhoneInfo &i) {
    Colors c = colors();
    ui::header(i.ap ? "Phone: hotspot" : "Phone: Wi-Fi", i.ap ? std::to_string(i.clients) + " conn." : "");
    ui::clearBody();
    bool wifi = i.ap && i.showWifiQr;
    if (!drawQr(2, ui::BODY_Y + 2, QR_SIDE, wifi ? wifiQrText(i.ssid, i.wifiPassword) : pageQrText(i)))
        text(6, 60, "No memory", 9, S, c.dim, c.bg);

    int y = ui::BODY_Y + 4;
    auto line = [&](const std::string &s, Size size, uint16_t color) {
        int cells = (W - TEXT_X) / cellW(size);
        text(TEXT_X, y, ui::ellipsis(s, cells).c_str(), cells, size, color, c.bg);
        y += cellH(size) + (size == S ? 3 : 4);
    };
    if (wifi) {
        line("1. Scan: Wi-Fi", M, c.accent);
        line("Network", S, c.dim);
        line(i.ssid, M, c.text);
        line("Password", S, c.dim);
        line(i.wifiPassword.empty() ? "none" : i.wifiPassword, M, c.text);
    } else {
        line(i.ap ? "2. Scan: page" : "Scan to open", M, c.accent);
        line("or type the address", S, c.dim);
        // "255.255.255.255" needs 15 cells, one more than fits in the medium size
        line(i.ip, i.ip.size() * cellW(M) > (size_t)(W - TEXT_X) ? S : M, c.text);
        if (!i.ap) line("Wi-Fi " + i.ssid, S, c.dim);
        line("user " + i.user, S, c.dim);
        line("pass " + i.password, S, c.dim);
    }
    drawPhoneActivity(i);
    ui::footer(i.ap ? "Tab=Wi-Fi / page QR code   Esc=stop" : "Esc=stop or keep in background");
}
