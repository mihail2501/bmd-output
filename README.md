# BMD Output

BMD Output is a portable Windows application for playing local video and audio through Blackmagic Design DeckLink and Intensity devices. It supports playlists with per-item output settings and a software preview for checking playback without a Blackmagic device.

**[Download BMD Output for Windows x64](https://github.com/mihail2501/bmd-output/releases/latest)** · [English user guide](docs/manual/bmd-output-user-guide-en.md) · [Руководство на русском](docs/manual/bmd-output-user-guide-ru.md)

![BMD Output with a clip selected in the playlist](docs/manual/images/main-first-playback.png)

## Requirements

- Windows 10 21H2 or later (x64), or Windows 11 (x64). Windows 7 SP1 x64 support is experimental. See the [setup section](docs/manual/bmd-output-user-guide-en.md#11-system-requirements-and-setup) for details.
- FFmpeg 6.1.1 Full Shared for Windows x64, the only FFmpeg build verified with BMD Output 1.0. Download `ffmpeg-6.1.1-full_build-shared.zip` from the [Gyan 6.1.1 release](https://github.com/GyanD/codexffmpeg/releases/tag/6.1.1). The application package contains a folder for these DLLs.
- A Blackmagic output device and a compatible Blackmagic Desktop Video driver for hardware output. To try the application without either, select **Virtual output (Preview only)**.

## First playback

1. Download `bmd-output_1.0_win64.zip` from **Releases** and extract it to a writable folder.
2. Copy the DLLs from the FFmpeg archive’s `bin` folder into `ffmpeg` alongside `bmd-output.exe`. You can also select an existing DLL folder through **File → Settings**.
3. Run `bmd-output.exe`, select **Virtual output (Preview only)**, and add `samples/wide_stereo.mp4`. Set the playlist item to **1280 x 720** and **720p50**, then open **Preview** and press **Play**.

The full [first-playback walkthrough](docs/manual/bmd-output-user-guide-en.md#12-first-playback) includes illustrations. The Windows package also includes both CHM guides. Press **F1** in the application to open the English guide.

## Build from source

Build with CMake 3.20 or later and a Windows x64 C++ toolchain. Run `build_mingw.cmd` from a MinGW-w64 environment, or `build_msvc.cmd` with Visual Studio C++ build tools installed. The source tree includes the FFmpeg headers and import libraries used by the build. Use the separately downloaded FFmpeg DLLs at runtime.

## Report a problem

Open a [GitHub issue](https://github.com/mihail2501/bmd-output/issues) with the BMD Output version, Windows version, selected device and output mode, and steps to reproduce the problem. Include the relevant lines from **Log**. For details, see [Collecting Diagnostic Information](docs/manual/bmd-output-user-guide-en.md#93-collecting-diagnostic-information).

## License

BMD Output is licensed under the [GNU General Public License v3.0](LICENSE). See [Third-party notices](THIRD_PARTY_NOTICES.md) for bundled dependencies.

© 2026 mihail2501. Developed with assistance from ChatGPT.
