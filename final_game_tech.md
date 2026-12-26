# Final Game Tech Codebase

This repository contains several game/multimedia related libraries mostly written in C99/C17 or C++/11.

Core library is the Final Platform Layer (FPL) library that contains various demo applications showcasing its capabilities.

## Project Structure

```
.
├── final_platform_layer.h          # Single-header-file platform abstraction library (C99)
├── final_dynamic_opengl.h          # Single-header-file OpenGL function loader (C99)
├── final_game_box.h                # Single-header-file DMG game boy emulator library (C99)
├── final_xml.h                     # Single-header-file simple XML parser library (C99)
├── final_memory.h                  # Single-header-file custom memory allocator (C99)
├── final_tiletrace.hpp             # Single-header-file contour tile tracing library (C++/11)
├── final_ui.h                      # Single-header-file immediate mode user interface library (C99)
├── final_ui_texteditor.h           # Single-header-file code and text editor widget for final_ui.h (C99)
├── final_font.h                    # Single-header-file font atlas generator and text layouter with full unicode (C99)
├── apps/
│   ├── EnumToSwitchConverter/      # C# GUI tool to convert enums to switch statements
│   ├── FontRendering/              # C++ font rendering tool using stb_truetype
│   ├── fonttest/                   # C tests and benchmark for final_font.h against final_fontloader.h
│   ├── gamepaddbgen/               # C tool for generating gamepad database
│   ├── OpenGLExtParser/            # C++ parser for OpenGL extensions
│   ├── ProtParser/                 # C# prototype/function parser generator
│   ├── staticdatamaker/            # C tool for generating static data
│   └── Win32WindowTest/            # C++ Windows-specific window testing
├── demos/
│   ├── Final_Testbed/              # Playground for testing font loading and game platform
│   ├── FMEM_Test/                  # Tests for final_memory.h
│   ├── FNT_TextRenderer/           # Demo for final_font.h: english, german and japanese text, atlas textures
│   ├── FOGL_Test/                  # Tests for final_dynamic_opengl.h
│   ├── FTT_TileTracingDemo/        # Demo for final_tiletrace.hpp
│   ├── FUI_Diff/                   # Diff viewer built on final_ui_texteditor.h, unified and side by side
│   ├── FUI_Editor/                 # Demo for final_ui_texteditor.h, the code and text editor widget
│   ├── FUI_Framework/              # Demo for final_ui.h on the Final Framework, through final_ui_adapter.h
│   ├── FUI_Performance/            # Performance workbench for final_ui.h and final_ui_texteditor.h
│   ├── FUI_Test/                   # Demo for final_ui.h on FPL and legacy OpenGL
│   ├── FXML_Test/                  # Tests for final_xml.h
│   ├── Final_AudioTest/            # Audio format conversion testing
│   ├── Final_FontTest/             # Playground for final_font.h with font fallback and kanji textures
│   ├── FPL_AudioPlayer/            # Full-featured audio playback demo
│   ├── FPL_BorderlessWindow/       # Window without decoration, moved and resized by the window manager
│   ├── FPL_Chat/                   # Chat with a window, host or client, binary protocol
│   ├── FPL_Console/                # Hello-World console application
│   ├── FPL_ConsoleInput/           # Keyboard, mouse and gamepad polling without a window
│   ├── FPL_Crackout/               # Breakout-style game with Box2D
│   ├── FPL_DynamicLib_Client/      # Client using FPL as a dynamic library
│   ├── FPL_DynamicLib_Host/        # FPL compiled as a dynamic shared library
│   ├── FPL_Emulator/               # Game Boy DMG emulator
│   ├── FPL_FFMpeg/                 # FFmpeg integration demo
│   ├── FPL_HTTPServer/             # HTTP/1.1 file server with a small JavaScript app
│   ├── FPL_GameTemplate/           # Game template demo
│   ├── FPL_ImageViewer/            # Image viewer with multi-threading
│   ├── FPL_ImGui/                  # ImGui integration demo
│   ├── FPL_ImGuiMultiWindow/       # ImGui with docking, panels in windows of their own
│   ├── FPL_Input/                  # Visual input display demo
│   ├── FPL_InputGrab/              # Test bench for keyboard grab, mouse grab, cursor warp and relative mouse mode
│   ├── FPL_MiniAudio/              # miniaudio.h integration demo
│   ├── FPL_MultiWindow/            # Additional windows next to the main window
│   ├── FPL_NBodySimulation/        # 2D fluid simulation with benchmarking
│   ├── FPL_NetworkClient/          # Network client: connect, send, resolve, ping, broadcast, QMP
│   ├── FPL_NetworkHost/            # Network server: TCP, UDP, local sockets, QMP imitation
│   ├── FPL_NoCRT/                  # FPL without C Runtime Library (MSVC/Windows)
│   ├── FPL_NoPlatformIncludes/     # FPL without platform headers
│   ├── FPL_NoRuntimeLinking/       # FPL with static linking
│   ├── FPL_OpenGL/                 # OpenGL rendering demo
│   ├── FPL_Process/                # Starting and controlling child processes
│   ├── FPL_Raytracer/              # Multi-threaded progressive path tracer
│   ├── FPL_SimpleAudio/            # Basic sine wave audio demo
│   ├── FPL_Software/               # Software rendering demo
│   ├── FPL_StaticLib_Client/       # Client linking against FPL static library
│   ├── FPL_StaticLib_Host/         # FPL compiled as a static library
│   ├── FPL_Test/                   # Unit tests for FPL functionality
│   ├── FPL_Towadev/                # Tower defence game demo
│   ├── FPL_Vulkan/                 # Vulkan rendering demo
│   ├── FPL_WaveAudio/              # Wave file audio playback
│   ├── FPL_Window/                 # Minimal window creation demo
│   └── additions/                  # Additional libraries and headers
│       ├── final_assets.h          # Asset management
│       ├── final_audio.h           # Audio playback interface
│       ├── final_audioconversion.h # Audio format conversion
│       ├── final_audiodemo.h       # Audio track loader
│       ├── final_audiosystem.h     # Audio system and mixer
│       ├── final_buffer.h          # Buffer management
│       ├── final_core.h            # Core definitions
│       ├── final_debug.h           # Debug utilities
│       ├── final_fontloader.h      # Font file loader
│       ├── final_fonts.h           # Embedded font data
│       ├── font_kleeone_regular.h  # Embedded Klee One font data (japanese)
│       ├── final_game.h            # API of the Game framework
│       ├── final_gameplatform.h    # Implementation of the Game framework
│       ├── final_geometry.h        # Geometric shapes and operations
│       ├── final_graphics.h        # Graphics utilities
│       ├── final_log.h             # Logging system
│       ├── final_math.h            # Vector math and geometric operations
│       ├── final_mp3loader.h       # MP3 file loader
│       ├── final_music.h           # Embedded music data
│       ├── final_opengl_render.h   # OpenGL rendering backend
│       ├── final_random.h          # Random number generation
│       ├── final_render.h          # Rendering system with command buffers
│       ├── final_utils.h           # General utilities
│       ├── final_vorbisloader.h    # Vorbis file loader
│       └── final_waveloader.h      # Wave file loader
```

## Core Library: final_platform_layer.h

The main platform abstraction layer that provides:
- Cross-platform window management, a main window and additional windows
- Video/Graphics rendering context setup
- Asyncronous Audio samples playback
- Input handling (keyboard, mouse, gamepads)
- File I/O and path operations
- Memory management utilities
- Threading and synchronization primitives
- Starting and controlling child processes and scripts
- Networking: TCP and UDP sockets over IPv4 and IPv6, local sockets, polling, name resolution and ping
- Hardware info retrieval
- Logging and debugging utilities
- Error handling and assertions
- Time info retrieval

### Supported Architectures

- X86 (i586 or higher, i386/i486 are not supported)
- X86_64
- ARM32
- ARM64

### Supported Platforms

- Windows XP SP3 or higher, functions of Windows Vista or higher are loaded at runtime (local network sockets from Windows 10 version 1803)
- Windows 98 SE (experimental): console, files, threads, time, processes, network (IPv4), window, input, OpenGL, software video and DirectSound only, needs unicows.dll
- Linux
- Unix/BSD (partially)

### Video Backends

- Software
- OpenGL
- Vulkan

### Audio Backends

- WASAPI
- DirectSound
- ALSA
- PulseAudio
- PipeWire
- OSS

### Input Backends

- Win32 Keyboard/Mouse
- Win32 XInput
- Win32 DirectInput
- X11 Keyboard/Mouse
- Linux Joystick

## Demo Applications

### Games

#### FPL_Crackout
A breakout-style game demonstrating:
- Physics with Box2D
- Game state management
- Based on Final-Game-Framework
- Input handling
- Audio integration
- OpenGL rendering
- Incomplete game, no items, no powerups, no enemies

#### FPL_Towadev
A tower defence game that implements:
- Basic tower defence game code with full math
- Fully controlled by mouse
- Based on Final-Game-Framework
- OpenGL rendering
- Incomplete game, just two levels with developer-graphics

### FPL_GameTemplate
Simple template that can be used to start programming a game
- Uses Final Game Framework which already provides everything needed for a game

### Audio

#### FPL_AudioPlayer
Full-featured audio playback demo showcasing:
- Audio system integration
- Streaming of audio sources into a ring buffer
- File format support (MP3, Vorbis, Wave)
- Audio visualization (FFT, Spectrum, Samples)

#### FPL_SimpleAudio
Basic audio demo demonstrating the audio callback interface:
- Generates a sine wave tone
- Minimal example of FPL audio setup

#### FPL_WaveAudio
Wave file audio playback demo

### Apps/Simulations

#### FPL_Emulator
A Game Boy DMG/CGB emulator with:
- Full emulator functionality, including sound
- Debugger with disassembly
- Visual debugging features
- ROM loading from raw or zip files
- OpenGL rendering with optional GLSL shaders

#### FPL_ImageViewer
Image viewer app that loads and displays images:
- No user interface, everything is controlled by keyboard
- Uses multi-threading to preload multiple images at once
- Uses OpenGL for rendering with image filters to improve quality
- Uses stb_image.h for loading images into pixel buffers
- Has no proper downscale implementation

#### FPL_NBodySimulation
C++ 2D fluid simulation with different scenarios and an integrated benchmarking mode:
- Uses legacy OpenGL for rendering
- Makes heavy use of multi-threading
- Supports only CPU acceleration
- Supports different scenarios
- Has built-in benchmarking mode

#### FPL_Raytracer
Multi-threaded progressive CPU path tracer with physically based light transport:
- Path tracing with next event estimation, multiple importance sampling and russian roulette
- Light tracing and photon merging for caustics, combined with the path tracer by VCM weights
- GGX conductors, mirrors, glass, coated plastic, area lights, sky with sun
- BVH, interactive orbit camera with depth of field and low resolution preview
- Deterministic tile job system on all CPU cores, uses the FPL software rendering backend
- Headless rendering to BMP/PFM via command line

### Demos that use Third-Party Libraries

#### FPL_FFMpeg
FFmpeg video player demo showing:
- Packet caching & decoding
- Video/audio packet caching & decoding
- Uses OpenGL for rendering, but works also with fplVideoBackendType_Software
- Simple OSD that displays relevant infos: time, video/audio information
- Support for seeking and pausing
- Drag & Drop support

#### FPL_ImGui
Example demo that has a full FPL implementation for ImGui

#### FPL_ImGuiMultiWindow
The docking version of ImGui with multiple viewports on top of the additional windows of FPL:
- An ImGui window dragged out of the main window gets its own FPL window, dragged back it merges again
- Platform backend for ImGui inside the demo: input, clipboard, monitors, one FPL window per viewport
- All windows share the OpenGL context of the main window, the OpenGL2 backend of ImGui renders them

#### FPL_MiniAudio
Example demo that uses miniaudio.h in a FPL console application

### Graphic Backends

#### FPL_OpenGL
OpenGL rendering demo showcasing:
- How to set up OpenGL for legacy or modern rendering
- Renders a rotating quad with a triangle on top of it
- Uses a simple GLSL shader to render random pixels in the triangle (only in modern mode)

#### FPL_Software
Window demo that showcases software pixel manipulation and rendering:
- Setting up FPL to use the software rendering backend
- Support for resizing the backbuffer
- Filling the backbuffer with a moving rectangle and random noise generated pixels

#### FPL_Vulkan
Vulkan rendering demo demonstrating:
- Full or partial Vulkan initialization
- Support for validation layers
- Renders a blue background
- Planned to be extended with a simple rendering example identical to the FPL_OpenGL demo

### Input

#### FPL_Input
Visual demo that displays all held/pressed keys and buttons in keyboard/mouse/gamepad:
- Uses legacy OpenGL for rendering
- Allows switching between event or polling mode

#### FPL_InputGrab
Test bench for the keyboard grab, the mouse grab, the cursor warp and the relative mouse mode:
- Draws a crosshair at the mouse position with the software backend, toggles the grabs and warps the cursor with hotkeys like qemu (Ctrl+Alt+G/M/R/K/W)
- `--log-events` writes every event as one machine readable line: keys with scan codes, side mouse buttons, both wheels, mouse enter/leave
- `--selftest` checks the cursor warp, `tests/run_grab_tests.sh` runs the automatic tests on X11, the README has a hand checklist for Windows

#### FPL_ConsoleInput
Console demo that polls the input without a window (FPL_NO_WINDOW):
- Prints the held keys (raw indices and modifiers), the cursor position, the mouse buttons and every connected gamepad once per second
- Reports gamepad connects and disconnects

### Network

#### FPL_NetworkHost
Console server on top of the FPL network API:
- TCP, UDP or a local socket, bound to 127.0.0.1 unless told otherwise
- Echo, discard, print, or an imitation of the QEMU machine protocol (QMP)
- One thread with fplNetworkPoll() or one thread per client

#### FPL_NetworkClient
Console client on top of the FPL network API:
- Connects with name resolution and retries, blocking or non-blocking, sends text and checks the answers for scripts
- Resolves names, pings hosts, sends UDP broadcasts
- Talks QMP to QEMU or to FPL_NetworkHost: greeting, capabilities, one command, the events in between

#### FPL_Chat
Chat with a window, built with final_ui.h:
- One instance hosts and chats along, the others connect as clients
- Binary protocol with a length prefix, the network runs non-blocking in the frame loop without threads

#### FPL_HTTPServer
HTTP/1.1 file server in one thread:
- GET and HEAD, keep-alive, directory listings, path protection, a status page as HTML and JSON
- A small JavaScript app in www/ that shows the status live with XMLHttpRequest

### Platform & Linking Demos

#### FPL_Console
Hello-World console application demonstrating basic FPL console I/O

#### FPL_Window
Minimal demo showing window initialization and event handling

#### FPL_MultiWindow
Demo for additional windows next to the main window:
- Creates and destroys windows at runtime, every event tells the window it belongs to
- Every window draws a rotating quad with OpenGL, all windows share one rendering context
- With --software every window draws the quad into its own back buffer

#### FPL_BorderlessWindow
Window without decoration that draws its own title area, frame and grip:
- The window manager moves and resizes it (fplWindowBeginMoveDrag, fplWindowBeginResizeDrag), the demo does it itself when it cannot
- Smallest size from fplSetWindowSizeLimits, V toggles the vertical synchronization (fplSetVideoVSync)
- Every edge is marked, a frame in an older size or a black frame during a resize is easy to see

#### FPL_Process
Console demo that starts and controls child processes:
- Waiting, exit codes, work directory, argument arrays and timeouts
- Capturing and redirecting the standard-output/error
- Feeding the standard-input, running command lines through a shell

#### FPL_NoCRT
Demonstrates compiling FPL without the C Runtime Library (Windows/MSVC only):
- Bare-metal console application
- Custom vsnprintf implementation

#### FPL_NoPlatformIncludes
Demonstrates using FPL without including platform headers (windows.h, pthread.h, etc.):
- Uses opaque handles for platform abstractions

#### FPL_NoRuntimeLinking
Demonstrates FPL with static linking instead of runtime dynamic linking:
- Must link against POSIX/Win32 system libraries directly

#### FPL_DynamicLib_Host / FPL_DynamicLib_Client
Demonstrates compiling FPL as a shared dynamic library (DLL/SO) and consuming it from a client application

#### FPL_StaticLib_Host / FPL_StaticLib_Client
Demonstrates compiling FPL as a static library and linking it into a client application

### Test & Development

#### FPL_Test
Unit tests for FPL functionality:
- Cold + Custom Initialization
- Size checks and macro validations
- Security validations, testing for buffer overflows or invalid memory accesses
- String utilities
- Localization
- Memory operations
- OS and user info retrieval
- Hardware info retrieval
- Time info retrieval
- File/Path IO
- Atomics
- Threading, synchronization primitives (mutexes, semaphores, condition variables)
- Processes (start, wait, stop, capture/redirect, standard-input, shell execution)
- Network (byte order, addresses, endpoints, ping of 127.0.0.1, TCP/UDP/local echo on the loopback interface)
- Gamepad Poll Merge

#### Final_Testbed
Playground for testing font loading and game platform components:
- Uses final_platform_layer.h, final_fontloader.h, final_gameplatform.h

#### Final_AudioTest
Audio format conversion testing:
- Comparison with miniaudio library
- Tests interleaved/deinterleaved sample conversion

#### FMEM_Test
Tests for final_memory.h:
- Memory blocks, temporary allocations, push operations

#### FXML_Test
Tests for final_xml.h:
- XML parsing with custom allocators

#### FOGL_Test
Tests for final_dynamic_opengl.h:
- Verifies the full OpenGL header and dynamic function loader

#### FTT_TileTracingDemo
Demonstrates final_tiletrace.hpp:
- Converts solid tilemaps into line segments for physics engines (e.g. Box2D)

#### FUI_Test
Demonstrates final_ui.h on FPL and legacy OpenGL:
- Menus, tool strips, panels, dialogs, every widget, a colour picker, tooltips and a status bar
- A sortable entity table with row icons and a project tree used as a folder explorer
- Hand-rolled bridges: an input bridge, a font baked with stb_truetype (fui_font_stbtt.h) and a fixed function backend (fui_backend_gl1.h)

#### FUI_Performance
A workbench measuring what final_ui.h COSTS, on FPL and legacy OpenGL:
- Fills the list view, the list box, the text box, the tree view and the menus with far more data than any hand written demo would carry
- Splits a frame into build, submit and total, with draw command and vertex counters and a frame time graph
- `--benchmark` runs every case headless and prints a table of medians, which is what a change is judged against
- The editor widget is measured there too, over the same generated lines the text box holds: plain, scrolled to the end, with a lexer, and with word wrap

#### FUI_Editor
Demonstrates final_ui_texteditor.h, the code and text editor widget, on FPL and legacy OpenGL:
- Shows final_ui.h itself - over 14000 lines and 654 KB - with line numbers, a status bar, tab stops, visible whitespace and line endings
- A small C lexer for the colouring, plus find, replace, go to line, undo/redo, block operations, word wrap and seven text encodings
- `--selftest` runs the whole suite headless, including a keyboard and mouse harness with no window at all

#### FUI_Diff
A diff viewer built on the same widget, showing one difference two ways:
- Unified in ONE editor, red for what went and green for what came, and side by side in TWO with exactly as many lines each
- Myers over whole lines in its linear space form, checked in `--selftest` against a brute force table over 3000 random pairs
- Nothing in the add-on had to change for it: it is line and range decorations, a gutter callback and two editors sharing a scroll offset

#### FUI_Framework
The same interface as FUI_Test - including the project tree - built on the Final Framework:
- Everything goes through final_ui_adapter.h - input, font, clipboard, allocator and the render backend
- Uses final_gameplatform.h, final_render.h, final_assets.h and the game memory block
- Wears a teal accent and names its host in the status bar, so a screenshot says which of the two demos it came from

#### FNT_TextRenderer
Demonstrates final_font.h on FPL and legacy OpenGL:
- English, german and japanese text from one atlas: Noto Sans for latin, Klee One for kana and kanji, the second font fills in what the first lacks
- Five sample texts with kerning, multiple lines, tabs, missing glyphs and broken UTF-8 shown as U+FFFD
- An atlas view that steps through every texture, with the code point ranges and the glyph rectangles in it

#### Final_FontTest
Playground for final_font.h:
- Bakes latin, kana and all kanji of Klee One at 128 px into several textures
- Draws baseline, ascent, descent, quads and ink bounds, in Y-down and cartesian coordinates

## Additional Libraries

### Top-level Single-Header Libraries

- **final_platform_layer.h**: Cross-platform abstraction layer (window, video, audio, input, file I/O, threading)
- **final_dynamic_opengl.h**: OpenGL function loader with full OpenGL header
- **final_game_box.h**: DMG/CGB Game Boy emulator library
- **final_xml.h**: Simple XML parser library
- **final_memory.h**: Custom memory allocator with debugging features
- **final_tiletrace.hpp**: C++/11 contour tile tracing for solid tilemaps
- **final_ui.h**: Immediate mode user interface library, renderer agnostic
- **final_ui_texteditor.h**: Code and text editor widget for final_ui.h - gap buffer, line index, lexer, undo, find and replace, encodings and word wrap
- **final_font.h**: Font atlas generator and text layouter - full unicode with UTF-8, several fonts with fallback, glyphs spread over several atlas textures, kerning

### demos/additions/

Audio:
- **final_audio.h**: Audio playback interface
- **final_audioconversion.h**: Audio format conversion utilities
- **final_audiosystem.h**: Audio system and mixer
- **final_audiodemo.h**: Audio track/music loader
- **final_mp3loader.h**: MP3 file loader
- **final_vorbisloader.h**: Vorbis file loader
- **final_waveloader.h**: Wave file loader
- **final_music.h**: Embedded music data

Rendering:
- **final_render.h**: Rendering system with command buffers
- **final_opengl_render.h**: OpenGL rendering backend
- **final_graphics.h**: Graphics utilities
- **final_fonts.h**: Embedded font data
- **font_kleeone_regular.h**: Embedded Klee One font data, japanese with all kanji
- **final_fontloader.h**: Font file loader

User Interface:
- **final_ui_adapter.h**: Bridges final_ui.h into the Final Framework (input, font, clipboard, allocator, render backend)
- **fui_font_stbtt.h**: Bakes a TrueType face with stb_truetype into a fuiFont, for a caller without the framework
- **fui_theme_fpl.h**: Picks the light or dark theme of final_ui.h from the theme of the desktop, asked through FPL

Game Framework:
- **final_game.h**: Game framework API
- **final_gameplatform.h**: Game framework implementation

Utilities:
- **final_math.h**: Vector math and geometric operations
- **final_geometry.h**: Geometric shapes and operations
- **final_buffer.h**: Buffer management
- **final_assets.h**: Asset management
- **final_core.h**: Core definitions
- **final_log.h**: Logging system
- **final_debug.h**: Debug utilities
- **final_random.h**: Random number generation
- **final_utils.h**: General utilities

## Utility Applications (apps/)

- **EnumToSwitchConverter**: C# GUI tool to convert enum definitions to switch/case statements
- **FontRendering**: C++ tool for font rendering using stb_truetype.h
- **fonttest**: C tests and benchmark for final_font.h, compared with final_fontloader.h
- **gamepaddbgen**: C tool for generating gamepad database
- **OpenGLExtParser**: C++ parser that processes OpenGL extension specifications
- **ProtParser**: C# tool to parse and generate prototype/function declarations
- **staticdatamaker**: C tool for generating static data headers
- **Win32WindowTest**: C++ Windows-specific window API testing

## Key Design Patterns

1. **Single Header Files**: All core libraries are header-only with optional implementation
2. **Cross-Platform Abstraction**: Platform-specific code is conditionally compiled
3. **Modular Architecture**: Each demo focuses on specific capabilities while using shared libraries
4. **Simple Integration**: Easy to include and use in new projects
5. **Runtime Linking**: Uses runtime by default, but can be statically or dynamically linked

## Implementation Details

- Uses C99 or C++/11 for maximum portability
- Conditional compilation for platform-specific features
- Memory allocation macros that can be overridden
- Extensive use of inline functions for performance
- Comprehensive error handling and assertions
