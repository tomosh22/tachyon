# Getting started with Tachyon

Tachyon shows where the CPU time of a C++ program goes: which functions run, when each thread runs or waits, what it
waits for and which thread wakes it. It samples from the operating system, so your program needs no changes; the
optional [SDK](engine-integration.md) adds your own scopes, frames and markers.

This page takes you from the installation to the first trace of your own program.

## Install

### Windows

You need Windows 10 (version 1703 or newer) or Windows 11, 64-bit, and a graphics driver with OpenGL 3.3.

Run `tachyon-<version>-windows-x64.exe`. The installer adds a start menu entry, opens `.tachyon` files with the viewer
and can add the command line tools to your `PATH`. Or unpack the `.zip` anywhere and start `bin\tachyon-viewer.exe`.

### Linux

You need a 64-bit x86 system from about 2024 or newer (Ubuntu 24.04, Debian 13; glibc 2.38) with a desktop that has
OpenGL 3.3.

```sh
sudo apt install ./tachyon-<version>-linux-x86_64.deb
```

The package installs into `/opt/tachyon-profiler`, links the programs into `/usr/bin` and adds Tachyon to the
application menu. For other distributions unpack the `.tar.gz` and start `bin/tachyon-viewer`; the programs then need
the system libraries SDL2, OpenGL, libdw, libelf and libcurl.

## Look at a sample first

Start the viewer and choose **Open the sample trace** in the empty window, or **File > Open Sample Trace**. It is a
small game-like program in which one frame takes far too long.

1. The bars above the timeline are frames. Click the tall red one: the timeline jumps to it.
2. The rows below are threads. The band at the top of a row shows whether the thread ran, was ready or waited.
3. Click the arrow at the right end of a thread's name to see its call stacks over time.
4. Drag on the time ruler to select a range and press **F**. Every panel now counts only that range.

The [viewer guide](viewer-guide.md) explains every panel. **Ctrl+P** finds every command by name.

## Record a program

Recording reads events of the operating system, so the capture agent (`tachyon-agent`) needs administrator rights.
The viewer starts it for you and the system asks for your permission. The viewer itself, and the program you record,
run with your normal rights on Linux. On Windows a program that the agent starts runs as administrator, like the agent;
start it yourself and attach to it if that matters.

1. Build your program with optimisation and with symbols (see [below](#build-your-program-for-profiling)).
2. In the viewer choose **Capture > Run...**, pick the executable and enter its arguments.
3. Press **Start capture** and confirm the system's question the first time.
4. Use your program, then press **Stop**. The trace opens when it is ready.

No program at hand? `tachyon-testbed` in the same folder is a small demo. With the arguments
`--scenario spin --duration 10` it spends 40% of its time in `hot_a`, 20% in `hot_b` and 10% in `hot_c`.

**Capture > Attach...** records a process that is already running. **Capture > Live...** shows the timeline while it
records.

### From the command line

On Linux:

```sh
sudo tachyon-agent        # leave it running, and use a second terminal
tachyon-cli capture --launch ./my-program --duration 20 --out my-program.tachyon
tachyon-viewer my-program.tachyon
```

On Windows run the agent in an administrator prompt, and the others in any prompt:

```bat
tachyon-agent
tachyon-cli capture --launch my-program.exe --duration 20 --out my-program.tachyon
tachyon-viewer my-program.tachyon
```

On both, `tachyon-cli doctor` checks the machine and says how to fix what it finds.

### Record without a password on Linux

```sh
sudo tachyon-enable-capture
```

Then log out and in again. From then on you can record without a password prompt. The command gives the capture agent
the kernel's performance-monitoring capability and lets only members of the group `tachyon` run it; it adds you to that
group. Members can observe every process on the machine, so add only people you trust with that.
`sudo tachyon-enable-capture --disable` turns it off. [Capture on Linux](../apps/agent/LINUX.md) has the details.

## Build your program for profiling

Tachyon needs symbols to show names and source lines, and on Linux frame pointers to follow the call stacks. Neither
changes what the optimiser does in any way that matters.

| Compiler | Options |
|---|---|
| MSVC, clang-cl | `/O2 /Zi /Zo`, and `/DEBUG /OPT:REF /OPT:ICF` for the linker |
| GCC, Clang | `-O2 -g -fno-omit-frame-pointer` |

Keep the PDB or debug file next to the program, or tell the viewer where it is: click **Symbols** in the status bar and
add a folder or a symbol server. The names appear without recording again.

## If something does not work

| What you see | What to do |
|---|---|
| Functions are shown as `module+0x1234` | The symbols were not found. Open the **Symbols** panel: it lists each module and why it has none. |
| Call stacks end after one or two functions on Linux | The code was built without frame pointers. Rebuild it with `-fno-omit-frame-pointer`. |
| Waits are grey: "waiting, reason unknown" | The agent could not use the scheduler events of Linux. Run `sudo tachyon-cli doctor`, and `sudo tachyon-enable-capture` if you record without a password. |
| "Events were lost" | The machine could not write the events fast enough. Record for a shorter time or write to a faster disk. |
| The agent does not start | Run `tachyon-cli doctor`. It names the missing right or setting. |
