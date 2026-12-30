# Kvikk

A macro app for Linux. You connect blocks, press a key, and it types, clicks
and scrolls for you. Kvikk is Norwegian for quick.

![A macro in Kvikk that types numbered photo names](docs/Kvikk-screenshot.png)

## Install

Download the file for your system from [aava9.com/download](https://aava9.com/download)
or from [Releases](https://github.com/Amizing930/kvikk/releases). Then open a terminal
in the folder you saved it in:

| You have | Install with |
| --- | --- |
| Ubuntu 24.04 or newer, Debian 13 | `sudo apt install ./kvikk_0.3.0_amd64.deb` |
| Fedora | `sudo dnf install ./kvikk-0.3.0-1.x86_64.fedora.rpm` |
| openSUSE Tumbleweed | `sudo zypper install --allow-unsigned-rpm ./kvikk-0.3.0-1.x86_64.opensuse.rpm` |

On Arch:

```sh
sudo pacman -S --needed base-devel git
git clone https://github.com/Amizing930/kvikk
cd kvikk/arch
makepkg -si
```

Then open Kvikk from your launcher. To remove it, turn off Start at login and
remove `kvikk` with your package manager.

### Desktops

| | Hyprland | KDE Plasma | GNOME |
| --- | --- | --- | --- |
| Hotkeys, typed words, typing, clicking, recording, show twice | Yes | Yes | Yes |
| Find color, find text | Yes | Yes | Yes, but slower. GNOME asks you first |
| Move mouse | Yes | Yes | Yes |
| Hotkeys that only work in one app | Yes | Yes | Yes, with Kvikk's GNOME extension |
| Warns when the desktop already uses a hotkey | Yes | Yes | Yes |

Hyprland needs a Lua config. I use version 0.57 there, and tested KDE Plasma 6.8
on CachyOS and Fedora 45, and GNOME on Ubuntu 26.04. The GNOME extension is tested
with GNOME 46, 50 and 51. Other Wayland desktops may work too, but I haven't tried them.

### Permissions

Kvikk types through a virtual keyboard, `/dev/uinput`. The install lets the
logged-in user open it. If Kvikk still says it isn't allowed, restart your computer.

Hyprland tells Kvikk when you press a hotkey. Other desktops don't, so there Kvikk
has to read your keyboard itself. It asks the first time, and you click **Allow**.

Both of these also count for other programs you run: they can press keys, and after
Allow they can read what you type. If you don't want that, don't click Allow. To
undo it, run `sudo /usr/lib/kvikk/allow-keyboard remove` and restart your computer.
Removing the package and restarting undoes it too.

### Build it yourself

<details>
<summary>Debian and Ubuntu</summary>

```sh
sudo apt install git cmake make g++ pkg-config qt6-base-dev qt6-declarative-dev \
  qt6-svg-dev qt6-wayland libxkbcommon-dev libgl-dev qml6-module-qtquick-controls \
  qml6-module-qtquick-layouts qml6-module-qtquick-shapes qml6-module-qtqml-workerscript \
  qml6-module-qtquick-window qml6-module-qtquick-templates grim slurp tesseract-ocr libnotify-bin
sudo apt install qt6-svg-plugins || sudo apt install libqt6svg6
```

</details>

<details>
<summary>Fedora</summary>

```sh
sudo dnf install git cmake gcc-c++ qt6-qtbase-devel qt6-qtdeclarative-devel \
  qt6-qtsvg-devel qt6-qtwayland libxkbcommon-devel grim slurp tesseract libnotify
```

</details>

<details>
<summary>openSUSE</summary>

```sh
sudo zypper install git cmake gcc-c++ qt6-base-devel qt6-declarative-devel \
  qt6-svg-devel qt6-quickcontrols2-devel qt6-wayland libxkbcommon-devel grim slurp \
  tesseract-ocr tesseract-ocr-traineddata-english libnotify-tools
```

</details>

On these, install the packages above and then:

```sh
git clone https://github.com/Amizing930/kvikk
cd kvikk
bin/build
sudo cmake --install build --prefix /usr
sudo udevadm control --reload
sudo udevadm trigger /dev/uinput
```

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

GNOME only tells its own extensions which app is open, so Kvikk comes with a small one.
Click **Turn on the extension** on the block, and log out and in the first time. It
only talks to Kvikk.

## Good to know

- Recording and show twice save every key you press, so don't type passwords
  while they're on.
- To notice typed words, Kvikk looks at what you type. It isn't saved or sent
  anywhere.
- If the hotkey uses Ctrl, Alt, Shift or Super, the macro starts when you let go
  of them. For "while held", use a single key like F6.
- Macros are saved in `~/.local/share/kvikk/macros.json`.
- Your Hyprland config is never changed.
- Some games don't allow macros. Check the rules first.

F1 shows all the shortcuts, and you can start the tutorial again from there.

## Ideas and bugs

Open an issue, or [send me a message](https://aava9.com/#ask).

To work on the code, `bin/build` builds it and `bin/test` runs the tests. `bin/package`
makes the installers (it needs podman).

## License

Kvikk is free to use, change and share, but not to make money from. That means no
selling it, no putting it in something you sell, and no using it for a business.
The full terms are in [LICENSE](LICENSE) (PolyForm Noncommercial 1.0.0).

Kvikk started from the Omarchy app templates by David Heinemeier Hansson, which
are under the [MIT license](LICENSE-omarchy). The font is JetBrains Mono, under the
[SIL Open Font License](share/fonts/OFL.txt). The idea came from
[Anode](https://anode.blur009.com/), a macro app for Windows by Blur. Kvikk
doesn't use any of its code.
