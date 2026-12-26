# swaylock-plugin

| COPR package | Latest build |
| --- | --- |
| [`swaylock-plugin`](https://copr.fedorainfracloud.org/coprs/syndr/swaylock-plugin/package/swaylock-plugin/) | [![build status](https://copr.fedorainfracloud.org/coprs/syndr/swaylock-plugin/package/swaylock-plugin/status_image/last_build.png?r=20260704)](https://copr.fedorainfracloud.org/coprs/syndr/swaylock-plugin/package/swaylock-plugin/) |
| [`windowtolayer`](https://copr.fedorainfracloud.org/coprs/syndr/swaylock-plugin/package/windowtolayer/) | [![build status](https://copr.fedorainfracloud.org/coprs/syndr/swaylock-plugin/package/windowtolayer/status_image/last_build.png?r=20260704)](https://copr.fedorainfracloud.org/coprs/syndr/swaylock-plugin/package/windowtolayer/) |

This is a fork of [`swaylock`](https://github.com/swaywm/swaylock), a screen
locking utility for Wayland compositors. With `swaylock-plugin`, you can for
your lockscreen background display the animated output from any wallpaper program
that implements the `wlr-layer-shell-unstable-v1` protocol. All you have to do
is run `swaylock-plugin --command 'my-wallpaper ...'`, where `my-wallpaper ...`
is replaced by your desired program. Examples:

* [`swaybg`](https://github.com/swaywm/swaybg), which displays regular background images
* [`mpvpaper`](https://github.com/GhostNaN/mpvpaper), which lets you play videos
* [`shaderbg`](https://git.sr.ht/~mstoeckl/shaderbg), renders OpenGL shaders
* [`rwalkbg`](https://git.sr.ht/~mstoeckl/rwalkbg), a very slow animation
* [`wscreensaver`](https://git.sr.ht/~mstoeckl/wscreensaver), an experiment in porting
   a few xscreensaver hacks to Wayland. Best with the `--command-each` flag.
* [`windowtolayer`](https://gitlab.freedesktop.org/mstoeckl/windowtolayer), a tool that
   can be used to run normally windowed applications, like terminals, as wallpapers.
   Requires `--command-each` flag. For example:
   ```
   swaylock-plugin --command-each 'windowtolayer -- termite -e neo-matrix'
   swaylock-plugin --command-each 'windowtolayer -- alacritty -e asciiquarium'
   ```
* You can rotate between wallpapers in a folder by setting the following script
  as the command; e.g.: `swaylock-plugin --command './example_rotate.sh /path/to/folder'`.
  (This works by periodically killing the wallpaper program, after which
  `swaylock-plugin` automatically restarts it.)
    ```
    #!/bin/sh
    file=`ls $1 | shuf -n 1`
    delay=60.
    echo "Runnning swaybg for $delay secs on: $1/$file"
    timeout $delay swaybg -i $1/$file
    ```
* Running X11 animation programs under `swaylock-plugin` is trickier, but
  can be done using `windowtolayer`, `Xwayland`, and a script
  ([`example_xwayland_wrapper.py`](example_xwayland_wrapper.py)) that runs a
  program under `Xwayland`. For example,
  ```
  swaylock-plugin --command-each \
    'windowtolayer example_xwayland_wrapper.py /usr/lib/xscreensaver/abstractile -root'
  ```


` swaylock-plugin` requires that the Wayland compositor implement the `ext-session-lock-v1` protocol.

This is experimental software, so if something fails to work it's probably a bug
in this program -- report it at https://github.com/mstoeckl/swaylock-plugin .

As this fork is not nearly as well tested as the original swaylock, before using this
program, ensure that you can recover from both an unresponsive lockscreen and one
that has crashed. (For example, in Sway, by creating a `--locked` bindsym to kill and
restart swaylock-plugin; or by switching to a different virtual terminal, running
`killall swaylock-plugin` and running swaylock-plugin, and restarting with e.g. `WAYLAND_DISPLAY=wayland-1 swaylock-plugin` .)

See the man page, [`swaylock-plugin(1)`](swaylock.1.scd), for instructions on using swaylock-plugin.

## Fingerprint unlock

With the `--fingerprint` flag, the screen can be unlocked with either a
fingerprint or a password. Press a key or move the mouse to activate the sensor,
then touch it when the indicator shows "Touch". There is no need to press Enter.

Fingerprints are checked with their own PAM service,
[`/etc/pam.d/swaylock-plugin-fingerprint`](pam/swaylock-plugin-fingerprint). The
default works with FIDO2 security keys which have a fingerprint sensor and were
registered using `pamu2fcfg`; for readers supported by `fprintd`, edit the file
to use `pam_fprintd.so`. Every module in that file must need the user to be present.

If your `login` PAM service also asks for a fingerprint, change
`/etc/pam.d/swaylock-plugin` to only check passwords (on Debian,
`@include common-auth`). Otherwise, each password will have to wait for the sensor.

If you unlock with a password while a security key is waiting for a touch, the key
stays busy until its own timeout (typically 30 seconds). Until then, other programs
such as `sudo` cannot use it, and fall back to asking for a password if so configured.

## Grace period

`swaylock-plugin` adds a grace period feature; unlike the original `swaylock`, it
is not practical to emulate one using a separate program (like `chayang`) because
any animated backgrounds would be interrupted. With the `--grace` flag, it is
possible to unlock the screen without a password for the first few seconds after
the screen locker starts with either a key press or significant mouse motion.

This feature requires logind (systemd or elogind) support to automatically end the
grace period just before the computer goes to sleep. The grace period also ends on
receipt of the signal SIGUSR2.

### Example

Sway can be made to lock the screen with a grace period and the custom wallpaper
program specified in the script `lock-bg-command.sh` with the following configuration:

```
exec swayidle \
    timeout 300 'swaylock-plugin --grace 30sec --pointer-hysteresis 25.0 --command-each lock-bg-command.sh' \
    timeout 600 'swaymsg "output * dpms off"' \
       resume 'swaymsg "output * dpms on"' \
       before-sleep 'swaylock-plugin --command-each lock-bg-command.sh'
bindsym --locked Ctrl+Alt+L exec \
    'killall -SIGUSR2 swaylock-plugin; \
    swaylock-plugin --command-each lock-bg-command.sh'
```

This will, after 5 minutes of inactivity, start `swaylock-plugin`; for the next
30 seconds, one can easily unlock the screen by pressing any key or moving the
mouse more than 25 pixels in a one second period; afterwards, authentication
will be required. When the computer goes to sleep, the screen will lock for
certain. (If `swaylock-plugin` was running and in the grace period, the grace
period will end; in case `swaylock-plugin` was not running, a new instance will
be started without a grace period, that locks the screen if it was not already
locked.) One can also immediately lock the screen with a keybinding (or use the
keybinding to restart the lock screen, if it crashed.) Any screens will be turned
off after 10 minutes of inactivity.

## Installation

### From COPR (Fedora)

Prebuilt, signed RPMs for Fedora live in the
[`syndr/swaylock-plugin`](https://copr.fedorainfracloud.org/coprs/syndr/swaylock-plugin/)
COPR — the easiest path on Fedora:

    sudo dnf copr enable syndr/swaylock-plugin
    sudo dnf install swaylock-plugin

The RPM ships the binaries, PAM configuration, man page, shell completions, and
the Xwayland wrapper at
`/usr/libexec/swaylock-plugin/example_xwayland_wrapper.py`. To run X11 wallpaper
programs (xscreensaver hacks), also install `windowtolayer` (same COPR) along
with Xwayland and `xkbcomp`:

    sudo dnf install windowtolayer xorg-x11-server-Xwayland xkbcomp
    sudo install -d -m 1777 /var/lib/xkb   # only if /var/lib/xkb is absent

On `rpm-ostree` systems (Silverblue, Kinoite, Bazzite), add the repo file and
layer the packages instead:

    sudo curl -fsSL -o /etc/yum.repos.d/_copr_syndr-swaylock-plugin.repo \
        "https://copr.fedorainfracloud.org/coprs/syndr/swaylock-plugin/repo/fedora-$(rpm -E %fedora)/syndr-swaylock-plugin-fedora-$(rpm -E %fedora).repo"
    rpm-ostree install swaylock-plugin windowtolayer

See [`contrib/rpm/README.md`](contrib/rpm/README.md) for packaging details and
the release process.

### Pausing the background while the screen is off

`swaylock-plugin` forwards the background program's buffers straight through and
has no notion of whether an output is actually on screen, so a program that
renders on its own clock keeps working against a blanked display. With an X11
program running through `windowtolayer` this is not just wasted frames: Xwayland
and the X client behind it are not throttled by frame callbacks, so they keep
consuming CPU and GPU for as long as the screen stays off — which on a laptop or
handheld is real battery drain.

    swaylock-plugin --pause-when-hidden --command-each 'windowtolayer ...'

The background program's process group is stopped when the compositor stops
presenting its outputs, and continued when presentation resumes. No compositor
integration is needed: a compositor that is not drawing an output stops
completing frame callbacks for it, and that is the signal. Tune the threshold
with `--pause-when-hidden-delay <ms>` (default 5000).

### From GitHub Releases (Debian/Ubuntu)

Prebuilt `.deb` packages for Debian stable and recent Ubuntu, on `amd64` and
`arm64`, are attached to each
[GitHub Release](https://github.com/syndr/swaylock-plugin/releases),
for both `swaylock-plugin` and `windowtolayer` (the screensaver lockscreen
setup needs both). Download the files matching your architecture and distro
(the name carries both, e.g.
`swaylock-plugin_1.8.6.1-1_arm64.debian13.deb`) and install them
with apt:

    sudo apt install ./swaylock-plugin_*.deb ./windowtolayer_*.deb

The `swaylock-plugin` package ships the same file set as the RPM: binaries,
PAM configuration, man page, shell completions, and the Xwayland wrapper.
`swaylock-plugin-screensaver` is `Architecture: all`, so its single `_all`
`.deb` installs on either architecture.
Like its COPR counterpart, the `windowtolayer` package tracks the latest
upstream stable tag at build time. To run X11 wallpaper programs, also
install Xwayland and `xkbcomp` from your distro. See
[`contrib/debian/README.md`](contrib/debian/README.md) and
[`contrib/debian-windowtolayer/README.md`](contrib/debian-windowtolayer/README.md)
for packaging details.

### Build from source

Install dependencies:

* meson \*
* wayland
* wayland-protocols \*
* libxkbcommon
* cairo
* gdk-pixbuf2
* pam (optional)
* systemd or elogind (optional)
* [scdoc](https://git.sr.ht/~sircmpwn/scdoc) (optional: man pages) \*
* git \*
* swaybg

_\* Compile-time dep_  

Run these commands:

    meson build
    ninja -C build
    sudo ninja -C build install

### On immutable / rpm-ostree systems (Silverblue, Kinoite, Bazzite)

If you only want to install swaylock-plugin, prefer the [COPR
packages](#from-copr-fedora) above — layering a signed RPM is simpler than
building. This section is for building from source on an immutable host.

Where `/usr` is read-only, layering the build toolchain onto the base image is
undesirable. [`contrib/build-env.sh`](contrib/build-env.sh) instead creates a
Fedora distrobox containing the build dependencies:

    contrib/build-env.sh

Then build with the normal Meson workflow, but install to a writable prefix such
as `~/.local` (usually already on `PATH`). The PAM service file must land in the
real `/etc/pam.d` regardless of prefix, so install it separately:

    distrobox enter swaylock-build -- meson setup build --prefix="$HOME/.local"
    distrobox enter swaylock-build -- ninja -C build
    distrobox enter swaylock-build -- ninja -C build install
    sudo install -Dm644 pam/swaylock-plugin /etc/pam.d/swaylock-plugin
    sudo install -Dm644 pam/swaylock-plugin-fingerprint /etc/pam.d/swaylock-plugin-fingerprint

`swaylock-plugin` is built in a container matching the host's Fedora release but
*run* on the host, so that PAM authenticates against your real login.

#### Xwayland-based plugins

Running X11 wallpaper programs (e.g. xscreensaver hacks via `windowtolayer` and
[`example_xwayland_wrapper.py`](example_xwayland_wrapper.py)) starts an
`Xwayland` server per output. Xwayland compiles its keymap with `xkbcomp`, which
writes to `/var/lib/xkb`. That directory is missing on images that ship Xwayland
without `xorg-x11-server-common`; create it once:

    sudo install -d -m 1777 /var/lib/xkb

##### Screensaver picker add-on

The `swaylock-plugin-screensaver` package (COPR RPM subpackage; Debian/Ubuntu
`.deb` on the GitHub Releases) wraps the whole xscreensaver-hack workflow:
`swaylock-screensaver` as your idle daemon's fail-safe lock command, a rofi
picker with screenshot thumbnails, per-hack descriptions, and live preview
(`swaylock-screensaver-select`), per-hack tuning flags via a simple
`hacks.conf`, and a local thumbnail generator. See
[`contrib/screensaver/`](contrib/screensaver/) for setup and every knob:

    sudo dnf install swaylock-plugin-screensaver
    swaylock-screensaver-select   # pick a hack
    swaylock-screensaver          # lock

##### Without PAM

On systems without PAM, `swaylock-plugin` uses `shadow.h`.

Systems which rely on a tcb-like setup (either via musl's native support or via
glibc+[tcb]), require no further action.

[tcb]: https://www.openwall.com/tcb/

For most other systems, where passwords for all users are stored in `/etc/shadow`,
`swaylock-plugin` needs to be installed suid:

    sudo chmod a+s /usr/local/bin/swaylock-plugin

Optionally, on systems where the file `/etc/shadow` is owned by the `shadow`
group, the binary can be made sgid instead:

    sudo chgrp shadow /usr/local/bin/swaylock-plugin
    sudo chmod g+s /usr/local/bin/swaylock-plugin

`swaylock-plugin` will drop root permissions shortly after startup.
