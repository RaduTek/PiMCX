# platform/win32

Desktop test harness for `core/`. Runs on the host PC against a real Media Center or data from
`tests/`.

- `m2pair`: pairs with a real Media Center.
- `splashdump`: draws recorded scene data.
- `uipreview`: example pages of `core/ui` in a window (arrow keys, Enter, Backspace, Esc, 1-6 for a page, characters where text is entered), or with `-save <folder>` as pictures. `-splash <file>` makes the boot picture of `os/PiMCX`. `-1080` before these
  draws with the pixels of 1920 x 1080, as on such a screen. They show
  the look; they are not the program's screens. `build.bat` builds it into `%TEMP%\pimcx-uipreview`.
