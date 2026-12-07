# Minecraft Launcher for Banana OS

A desktop app for [Banana OS](https://github.com/qcom-toolbox/Banana-OS) that
downloads Minecraft: Java Edition and starts it on Banana OS's OpenJDK 17 port.
Separate from the OS tree: it is built with the SDK and installed like any `.bpk`.

**Offline accounts only (for now):** type any player name (3-16 of `A-Z a-z 0-9 _`).
The game gets the UUID offline-mode servers use. This is meant for testing the
Java port; Microsoft sign-in comes later. Online servers will refuse offline players.

## What it does

- Lists versions from Mojang's manifest (a copy is kept for when you're offline);
  releases, plus snapshots if you tick the box. **1.7.2 to 1.20.4 are playable.**
  Versions that need Java 21 (1.20.5 and newer) are greyed out (Banana OS has
  Java 17), and so are 1.6.4 and older (launchwrapper, made for Java 8).
- 1.7.2 to 1.12.2 use LWJGL 2: they run on Banana OS's LWJGL 3 through
  `/usr/java/lwjgl/lwjgl2.jar` (Banana-OS `ports/lwjgl/lwjgl2`: LWJGL 2's
  `Display`, `Keyboard`, `Mouse`... and a class loader that rewrites the calls
  LWJGL 3 names otherwise). The launcher swaps Minecraft's LWJGL 2 jars for it.
  Checked: 1.8.9 on Banana OS (a world, moving, the inventory, sound).
- Downloads like the official launcher, into `~/.minecraft`: `versions/`,
  `libraries/`, `assets/`. Six downloads at once, every file checked against its
  SHA-1, and anything already there with the right size is skipped.
- Starts the game **in a process of its own** (new in 0.3): Banana OS has had Unix
  processes since build 238 (`fork`, `execve`, `posix_spawn`, `waitpid`), so the
  launcher starts its own program again with `--run`, and that process loads the
  JVM (`dlopen` of `libjvm.so`, as the `java` app does). The launcher stays
  responsive, **Stop** ends the game (a second press, **Force stop**, kills it),
  and you can **play again** without reopening the launcher. Closing the launcher
  leaves the game running. The `java` app itself is not used: its command line is
  too small for Minecraft's class path.
  On an older Banana OS (or the 32-bit one, which has no `fork`) the launcher runs
  the JVM inside itself as 0.2 did - once per launcher.
- Shows the game's log while it runs (`~/.minecraft/logs/banana-launcher.log`,
  which also lists the exact JVM options and game arguments it used). The game's
  process writes its native output there too, so a JVM crash shows up in it.
- Remembers the name, version and memory in `~/.minecraft/banana-launcher.cfg`.

## Getting Java onto Banana OS

Java isn't in the Banana OS ISO. Each release on GitHub has a **`java.bpk`**
next to `Banana_OS.iso` (built by the `java` job in
`.github/workflows/build-iso.yml`). Download it on Banana OS and install it:

```
pkg install java.bpk        (or double-click it in Files)
```

It installs the `java` app, and puts Java's files in a folder of its own,
`/usr/java` (kept on an installed disk; `pkg remove java` deletes it):

```
/usr/java/jdk               OpenJDK 17 (ports/openjdk)
/usr/java/lib/libOSMesa.so  OpenGL 3.3 (ports/mesa)
/usr/java/lwjgl             LWJGL 3.3.3 (ports/lwjgl)
```

The launcher finds them by itself:

- **JDK:** `JAVA_HOME`, `/usr/java/jdk`, `/jdk`, `/mnt/jdk`, `/home/banana/jdk`,
  `/mnt/usb/jdk`, `/mnt/virtio/jdk`, `/mnt/sata/jdk`, `/mnt/nvme/jdk`, `~/.minecraft/jdk`.
- **LWJGL:** `LWJGL_HOME`, `~/.minecraft/natives`, the `lwjgl` folder beside the
  JDK (`/usr/java/lwjgl`), `/lwjgl`, `/mnt/<disk>/lwjgl`. Minecraft's own `lwjgl`, `lwjgl-opengl` and
  `lwjgl-glfw` jars are replaced by the ones there (they carry the checksums of
  Banana OS's native libraries), and the library path points there.
- **OpenGL:** the system Mesa runtime first — `libOSMesa.so` in `/lib`, `/usr/lib`,
  `/apps/mesa` or `/mnt/<disk>/lib` (the mesa package, or `Banana_OS-mesa.iso` /
  `Banana_OS-full.iso`) — and then `libOSMesa.so` beside the JDK (`/usr/java/lib`,
  from java.bpk). Today's java.bpk carries the same Mesa build as the runtime,
  with its GPU drivers: **radeonsi** (Radeon RX 400/500) and **r600** (Radeon
  HD 5450-7450) with `gpu experimental on`, **iris** and **crocus** for Intel,
  **VirGL** in a VM, and softpipe on the processor otherwise (`gpu3d off` forces
  that). `glinfo` shows the renderer the game will get; the library it used is in
  the log's header line, and `BGL3_LIBRARY` overrides the choice.

It also starts the game with `-Dos.name=Linux` (LWJGL doesn't know "Banana OS")
and `-Dorg.lwjgl.system.allocator=system` (no jemalloc build).

## Works best with

A current Banana OS (64-bit `Banana_OS.iso`, or `Banana_OS-full.iso`, which has
Java installed) and the `java.bpk` from the same release: its LWJGL has STB
(textures) and OpenAL (sound), VSync is honoured (no 100% CPU in menus), JNA
loads (the F3 screen names the CPU), Java runs HotSpot's JIT, and its Mesa has
the GPU drivers. An older `java.bpk` still works, more slowly.

## Still missing on Banana OS

1. **Java 21:** Banana OS's OpenJDK is 17, so 1.20.5 and newer can't run.
2. **The 64-bit Banana OS** is needed (the Java port is 64-bit only). The `.bpk`
   contains a 32-bit build too, which says so.
3. Without a supported GPU the game draws on the processor (softpipe), so expect
   low frame rates.

## Build

On Linux (or WSL) with the Banana OS SDK's tools (`gcc gcc-multilib binutils make python3`)
and the Banana OS source tree next to this folder:

```bash
make                                  # -> mclauncher.bpk
make BANANA_OS=/path/to/Banana-OS     # if it's somewhere else
```

Install it on Banana OS: `pkg install mclauncher.bpk` (or double-click it in Files).

CI does the same on every push: `.github/workflows/build-bpk.yml` checks out
this repo and Banana OS and builds `mclauncher.bpk`. Every push to main also
publishes it as a prerelease on GitHub (tagged `build-<number>`), and pushing
a `v*` tag makes a full release.

## Testing on Linux

`test/` runs the launcher's logic (`src/mc.c`) on a normal Linux machine with a
desktop JDK 17: hashes, the offline UUID, the version list, a whole install,
and the game started in-process.

```bash
sh test/get-jdk.sh                                # Temurin 17 (checksum-checked), prints JAVA_HOME
JAVA_HOME=... sh test/run-host.sh                 # hashes and names only
JAVA_HOME=... sh test/run-host.sh 1.20.4 skip     # + install and start (skip: no asset files)
sh test/show-log.sh                               # the arguments used and the first error
```

On Linux the game gets just as far as on Banana OS: it stops at
`Failed to locate library: liblwjgl.so`, since the natives are skipped.

## Layout

```
src/main.c   the window: version list, name, memory, Play / Download / Stop, progress, log;
             with --run, the game's own process
src/mc.c     versions, downloads, rules, arguments, starting the JVM (in its own process)
src/json.c   a small JSON reader
src/hash.c   MD5 (offline UUIDs) and SHA-1 (download checks)
test/        the Linux test harness
```
