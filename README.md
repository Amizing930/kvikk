# Kvikk

A macro app for Hyprland. You connect blocks, press a key, and it types, clicks
and scrolls for you. Kvikk is Norwegian for quick.

![A macro in Kvikk that types numbered photo names](docs/Kvikk-screenshot.png)

## Install

You need Hyprland with a Lua config. I use version 0.57 and haven't tested older
ones. Other desktops don't work.

On Arch:

```sh
sudo pacman -S --needed base-devel git
git clone https://github.com/Amizing930/kvikk
cd kvikk/arch
makepkg -si
```

Then open Kvikk from your launcher. To remove it, turn off
Start at login and run `sudo pacman -R kvikk`.

<details>
<summary>Other distros</summary>

Install CMake, a C++ compiler, Qt 6 (base, declarative, svg and wayland),
libxkbcommon, libnotify, grim, slurp and tesseract with English data. Then:

```sh
bin/build
sudo cmake --install build --prefix /usr
sudo udevadm control --reload
sudo udevadm trigger /dev/uinput
```

I've only tried it on Arch.

</details>

### Permissions

Kvikk types through a virtual keyboard, `/dev/uinput`. The install adds a udev
rule that lets the logged-in user open it. That means other programs you run can
press keys too. If Kvikk still says it isn't allowed, restart your computer.

## Your first macro

Kvikk shows you how the first time you open it. Here are the same steps:

1. Press Ctrl+N.
2. Click the hotkey block and press a key, for example F6.
3. Click a block at the top to add it after the last one.
4. Press your hotkey in any app.

Drag from the square on the right side of a block to connect it to another one.
Connect it to an earlier block to make a loop.

**Ctrl+Alt+Escape stops every macro.**

Macros keep working when you close the window. Quit with Ctrl+Q or from the icon
in the bar.

## Blocks

| Block | What it does |
| --- | --- |
| Hotkey | Starts the macro. Plays it a number of times, until you press again, or while you hold the key |
| Typed word | Starts the macro when you type a word, like `;mail` |
| Key, Text, Click, Scroll | Presses keys, types, clicks and scrolls |
| Move mouse | Moves to a spot, or to what a find block found |
| Recording | Plays back what you typed and clicked |
| Show twice | Carries on with something you've done two times |
| Message | Shows a notification |
| Find color, Find text | Waits until it's on screen, or checks once and picks one of two ways |
| Wait | Waits, with a random extra time if you want |
| Number | Counts or rolls a number. Write `{n}` in a text to use it |
| If | Compares two numbers and picks one of two ways |
| Switch | Takes turns between two ways |

### Show twice

Do something two times and Kvikk works out the rest. If you type `Photo 1` and
then `Photo 2`, it goes on with 3, 4 and 5. It also works with letters, dates,
weekdays, months, and clicks that move the same distance each time.

Click **Show it twice**, go to your app and press Ctrl+Alt+Enter. Do it once,
press the keys again, do the next one, and press your macro's hotkey.

### Only in one app

A hotkey or typed word can work in just one app. Pick **One app** on the block.
The key works as normal everywhere else.

## Good to know

- Recording and show twice save every key you press, so don't type passwords
  while they're on.
- Typed words are matched inside Hyprland. What you type isn't saved or sent
  anywhere.
- If the hotkey uses Ctrl, Alt, Shift or Super, the macro starts when you let go
  of them. For "while held", use a single key like F6.
- Macros are saved in `~/.local/share/kvikk/macros.json`.
- Your Hyprland config is never changed.
- Some games don't allow macros. Check the rules first.

F1 shows all the shortcuts, and you can start the tutorial again from there.

## Ideas and bugs

Open an issue, or [send me a message](https://aava9.com/#ask).

To work on the code, `bin/build` builds it and `bin/test` runs the tests.

## License

Kvikk is free to use, change and share, but not to make money from. That means no
selling it, no putting it in something you sell, and no using it for a business.
The full terms are in [LICENSE](LICENSE) (PolyForm Noncommercial 1.0.0).

Kvikk started from the Omarchy app templates by David Heinemeier Hansson, which
are under the [MIT license](LICENSE-omarchy). The font is JetBrains Mono, under the
[SIL Open Font License](share/fonts/OFL.txt). The idea came from
[Anode](https://anode.blur009.com/), a macro app for Windows by Blur. Kvikk
doesn't use any of its code.
