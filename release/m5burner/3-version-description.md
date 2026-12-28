**1.1.2**

- Music plays on while scripts run and while you look for Wi-Fi networks: the player needs 20 KB less memory
- When an app needs all of the memory or the sound chip (Phone, BLE, RF, attacks, microphone), the music waits and then goes on at the same place by itself
- Starting the player no longer cuts a Wi-Fi connection when there is room for both

**1.1.1**

- Esc always goes back: a press is no longer lost while a tool is busy, Caps Lock does not break it, and menus that opened again by themselves now close
- Esc in a tool leads to the menu it was started from, not straight to the desktop
- A key pressed while the screen is only dimmed is not swallowed any more
- Code: `console.log()` and `print()` show their output on the screen, also while the script runs
- Code: `let`, arrow functions and `text ${value}` strings work
- Esc stops scripts that wait in `delay()` or a timer
- Esc in the pin menus no longer clears the pin

**1.1.0**

- New interface: desktop with outlined icons, status bar, one look for all menus
- Multitasking: Alt+Tab between Music, Files, Notes and Code, music plays in the background
- New Code app: JavaScript editor with autocompletion and error checking
- Settings page on the phone
- Fixed a rare restart during start-up and one when an LED effect was chosen

**1.0.2**

- Fixed the backlight control on the ADV: the screen could stay black with an amber LED when a low brightness was stored on the microSD card
- The version and the current step are shown while starting

**1.0.1**

- Startup protection against a problem microSD card or old Bruce settings: the firmware now uses its own settings files, tries the card at a lower speed after a failed start, then starts without it
- If a start fails, the reason is shown on the screen
- New Style screen with live preview: Config > Style
- New default amber style

**1.0.0**, based on Bruce 1.17

- New MP3 player with a library index, shuffle, search and pocket mode
- New file manager and text viewer
- New notes app with English and Cyrillic input
- New mobile web page with multi-file upload and QR code login
- Removed NRF24, LoRa, Ethernet, GPS and RFID

This is an early release. Please report problems on the project page.
