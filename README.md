# Totaler

A dual-pane file manager for Linux in the spirit of Total Commander, written in Qt5/C++.
One window, a single application instance, everything reachable from the keyboard.

> Languages: Polish, English, Chinese (Simplified). Totaler follows the system language (English if it is not one of these); choose another one in *Settings → Language*.

## Features

- **Two panels.** `..` is always at the top of the list, followed by folders, then files. Sorting is "natural", so `file2` comes before `file10`.
- **TC-style selection** with Insert, Space and Shift+arrows. Selected files are shown in bold red.
- **Space on a folder** calculates its size in the background, with a loading indicator in the Size column.
- **Drives:**
  - USB sticks and disks appear right away in the bar above each panel;
  - mounting and ejecting work without root (udisks);
  - **Alt+F1 / Alt+F2** open the drive list of the left / right panel.
- **Remote machines (SSH), per panel.** One panel can be on this computer and the other on a server, or both on different servers. A panel on a remote machine behaves as if Totaler ran there: its drive bar shows that machine's disks, the **Dyski** menu lists that machine's Docker containers, `/` and `~` mean the remote root and home, and F9 opens a shell on the remote machine in the panel's directory. Copying and moving work in every direction: local ↔ remote, between two machines, and into or out of containers on a remote machine. Operations inside one machine (copy, move, delete, directory size) run there over SSH, so the data never passes through your computer.
  - **Login:** your SSH key first (`~/.ssh`, ssh-agent, `~/.ssh/config`). Totaler asks for the passphrase of a protected key that isn't in ssh-agent. If the server refuses the key, Totaler asks for a user name and password once. Passwords are never saved.
  - **Paths:** in a remote panel, `/x` and `~/x` are paths on that machine. To reach this computer from there, type `local:/path` (or `file:///path`); `name:/path` opens a path on another connected machine.
  - **Cancel:** cancelling a copy or move done on the remote machine also stops the command there.
  - **One connection per machine:** an SSH ControlMaster. Files go through sshfs over that same connection, so you only log in once.
  - **Lost connection:** if the session expires or the network drops, Totaler shows one message with a **reconnect** option. Cancel really cancels, with no repeated password prompts.
  - **Saved machines:** add them with the **+** button or **Dyski → Dodaj maszynę zdalną...**. Hosts from `~/.ssh/config` also appear in the **Dyski** menu. Disconnect from the machine button at the left of the drive bar.
- **Docker containers.** Running containers (local or on the panel's remote machine) appear in the drive list. You can browse them, copy files into and out of them, and open a terminal inside them.
- **Archives** (zip, rar, 7z, tar, tar.gz/bz2/xz/zst, iso, cpio): Enter opens an archive like a folder, `..` leaves it. Read-only: browse, view (F3), copy out (F5, drag & drop), search by name. Archives inside containers or inside other archives are copied to a temporary folder first. Typing `/path/file.zip/dir` in the path bar opens that folder inside the archive.
- **Embedded terminal (F9)** below the file list, opened in the active panel's folder.
- **Drag & drop:**
  - between panels;
  - to and from other applications;
  - clipboard compatible with Dolphin and Nautilus.
- **Context menu** with "Open with", properties and copy path.
- **Settings** (gear icon in the bottom-right corner): default window size, opacity, hidden files.
- **Multiple windows.** Every launch opens a new window by default. Turn off *Settings → Allow multiple windows* for a single window, as in Total Commander: later launches then switch to the open window.
- **Resizable columns.** Widths are remembered separately for each panel.

## Installation

Download `totaler_*.deb` from [Releases](../../releases) and install it:

```bash
sudo apt install ./totaler_*.deb
```

`apt` pulls in the dependencies. The package works on Ubuntu 24.04+ and Debian 13+.

Recommended extras (installed automatically when available):
- `udisks2`: mounting drives;
- `sshfs` and `openssh-client`: remote machines;
- `libqt5svg5`: SVG icon.

Docker support needs `docker` in your `PATH` and access to it without `sudo` (the `docker` group). The same applies on a remote machine: its containers are shown when the remote user can run `docker` there. Mounting an unmounted disk on a remote machine works only where its polkit allows `udisksctl` over SSH (usually it needs root), and moving to the trash there needs `gio`. Otherwise Totaler offers permanent deletion.

## Totaler as the default file manager

Once set, Totaler opens folders instead of Dolphin or Nautilus: a folder clicked on the desktop, "Open folder" after a download, a drive in a notification. With *Allow multiple windows* on (the default), each folder opens in a new window. With it off, the folder opens in the active panel of the existing window.

**KDE Plasma:** *System Settings → Applications → Default Applications → File manager* → choose **Totaler**.

**GNOME, Xfce, others (or from a terminal):**

```bash
xdg-mime default totaler.desktop inode/directory
```

To check (it should print `totaler.desktop`):

```bash
xdg-mime query default inode/directory
```

To switch back:

```bash
xdg-mime default org.kde.dolphin.desktop inode/directory     # KDE
xdg-mime default org.gnome.Nautilus.desktop inode/directory  # GNOME
```

Totaler also accepts a path on the command line: `totaler ~/Downloads` or `totaler file:///etc/hosts`. For a file, it opens the containing folder with the cursor on that file.

### "Show in folder" (browsers, Thunderbird, Steam…)

Some applications, such as "Show in folder" in Chrome and Firefox, don't use the default application. They call the D-Bus service `org.freedesktop.FileManager1` instead. Totaler provides this service, and it works automatically:

- With *Allow multiple windows* on (the default), each "Show in folder" opens a new Totaler window with the cursor on the file. With it off, the existing window switches to that folder.
- On its first start, Totaler creates `~/.local/share/dbus-1/services/org.freedesktop.FileManager1.service`. From then on, D-Bus starts Totaler whenever it isn't running. If Totaler is already running, the folder opens in the existing window with the cursor on the file.
- **Exception:** an open Dolphin window holds the service, and Dolphin answers until you close it. Totaler then takes over.
- You can turn this off in *Settings → "Show in folder" from other applications opens Totaler*. Turning it off removes the file, and Dolphin answers again.
- If Totaler is uninstalled while the file still exists, it falls back to starting Dolphin, so "Show in folder" keeps working.

## Keyboard shortcuts

### Files

| Key | Action |
|---|---|
| Enter | open file / enter folder |
| Backspace | parent folder |
| Tab | switch panel |
| F2, Shift+F6 | rename |
| F3 / F4 | open / edit |
| Shift+F4 | new file |
| F5 | copy to the other panel |
| F6 | move to the other panel |
| F7 | new folder |
| F8, Delete | move to trash |
| Shift+F8, Shift+Delete | delete permanently |
| Alt+Enter | properties |
| Ctrl+C / Ctrl+X / Ctrl+V | clipboard (compatible with Dolphin and Nautilus) |
| Ctrl+Shift+C | copy path |
| F10, Alt+F4 | quit |

### Selection

| Key | Action |
|---|---|
| Insert | select / deselect and move down |
| Space | select / deselect (on a folder it also calculates the size) |
| Shift+↑/↓, PgUp/PgDn | select the files the cursor leaves; moving back (Shift still held) undoes it one file at a time; starting on a selected file deselects instead |
| Shift+Home/End | the same, up to and including the first / last file |
| Esc | deselect all |
| click | move the cursor only (no selection) |
| Ctrl+click / Shift+click | select / deselect one item / select a range |
| right click | menu for the clicked item (or for the selection, if you click a selected item) |

### View and navigation

| Key | Action |
|---|---|
| Ctrl+F, Alt+F7 | search files: name or mask (`*.txt; report`), optional text inside files, subdirectories on by default; works locally, on remote machines and in containers |
| Alt+F1 / Alt+F2 | drive list of the left / right panel |
| Ctrl+R | refresh |
| Ctrl+H | show / hide hidden files |
| Ctrl+U | swap panels |
| Alt+= | same folder in the other panel |
| Ctrl+, | settings |

### Terminal

| Key | Action |
|---|---|
| F9 | terminal below the active panel (if it's already open: `cd` to the panel's folder) |
| Shift+F9 | terminal in a separate window (also Shift+click on the F9 button) |
| Ctrl+Tab | switch between list and terminal |
| Ctrl+F9 | hide / show the terminal |

While the terminal has focus, every key goes to it (Ctrl+C, F-keys in `mc`/`htop`, and so on). The only exceptions are Ctrl+Tab and Ctrl+F9.

## Building from source

Dependencies (Ubuntu / Debian):

```bash
sudo apt install build-essential cmake qtbase5-dev qtdeclarative5-dev qml-module-termwidget libarchive-dev qttools5-dev-tools
```

Build and run:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/totaler
```

`.deb` package:

```bash
./build-deb.sh            # output: build/totaler_<version>_amd64.deb
```

## Automated builds (GitHub Actions)

The `.github/workflows/build-deb.yml` workflow builds the `.deb` package on Ubuntu 24.04:

- **Pushes to `master` don't trigger anything.**
- **`v*` tags:** a GitHub *Release* with the `.deb` attached. The package version comes from the tag (`v0.2.0` and `v.0.2.0` both give `0.2.0`):

  ```bash
  git tag v0.2.0
  git push origin v0.2.0
  ```

- **Manual run** (*Actions → Build .deb → Run workflow*): a test package versioned `0.1.0+ciN`, no release. Download it from the run's *Artifacts* section.

The default version for local builds is set in `CMakeLists.txt` (`TOTALER_VERSION`).

## Translations

Polish is the source language (the texts in the code). Translations live in `translations/totaler_<lang>.ts`; the build turns them into `.qm` files (`build/translations/`, installed to `/usr/share/totaler/translations/`).

After changing texts in the code, update the `.ts` files and translate the new entries (Qt Linguist or any editor):

```bash
/usr/lib/qt5/bin/lupdate -no-obsolete -locations none -source-language pl src \
    -ts translations/totaler_en.ts translations/totaler_zh_CN.ts
linguist translations/totaler_zh_CN.ts
```

A new language: add `translations/totaler_<code>.ts` to the `lupdate` command above and the language to `AppSettings::languages()` in `src/settingsdialog.cpp`.

## Project layout

```
src/
  main.cpp            startup, single instance, opaque popups
  mainwindow.*        main window, shortcuts, copy/move, context menu
  filepanel.*         panel: drive bar, path, list, terminal, status
  panelview.*         file list (TC-style selection, drag & drop)
  dirmodel.*          folder model (local and inside containers)
  drivemanager.*      drive detection and mounting, container list
  drivebar.*          drive buttons and the "Drives" menu
  vfs/                file system layer, one interface for every kind of place
    filesystem.h      FileSystem interface: list, mkdir, rename, remove, du, shell, terminal...
    vfs.*             registry: path -> FileSystem (registerProvider), path helpers
    localfs.*         this computer (LocalFs) and the shared base for mounted places
    remotefs.*        remote machine: sshfs for reading, cp/mv/rm/du run over SSH
    dockerfs.*        container, local or on a remote machine (docker exec)
    archivefs.*       archive as a read-only folder (libarchive): archive:///path/file.zip//inside
    transfer.*        Transfer interface: copy/move between two file systems, adapter registry
    adapters.*        same-fs, docker cp, archive extract, mounted (sshfs), staged (via a temp dir on a middle machine)
    progress.*        progress/cancel without widgets
  remote.*            remote machines: SSH ControlMaster, sshfs mount of /, commands over SSH
  sshconnect.*        saved remote machines, add/manage dialogs
  docker.*            low-level docker calls (ps, exec, list)
  terminalwidget.*    embedded terminal (QMLTermWidget)
  terminal.qml
  fileops.*           copy, move, delete, sizes of locally visible files
  appfinder.*         "Open with" (.desktop files)
  settingsdialog.*    settings
packaging/            .desktop file and icons
```

Settings are stored in `~/.config/totaler/Totaler.conf`.
