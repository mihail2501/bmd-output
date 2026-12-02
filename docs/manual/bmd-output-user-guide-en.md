# BMD Output — User Guide

This guide covers BMD Output 1.0. The illustrations are based on the dialog layouts.

BMD Output plays out video and audio through Blackmagic Design cards and external devices. It uses FFmpeg to read and decode local media files and supports a wide range of containers and codecs. For each playlist item, you can select an output mode, adjust video and audio processing, and add subtitles. To preview the processed picture without a card, select `Virtual output (Preview only)`.

## Contents

1. [Getting Started](#1-getting-started)
   - [System Requirements and Setup](#11-system-requirements-and-setup)
   - [First Playback](#12-first-playback)
2. [Output Devices](#2-output-devices)
3. [Playlists](#3-playlists)
4. [Playback Controls](#4-playback-controls)
5. [Playlist Item Settings](#5-playlist-item-settings)
   - [Video — Source and Processing](#51-video--source-and-processing)
   - [Video — Output](#52-video--output)
   - [Audio / Subtitles — Audio](#53-audio--subtitles--audio)
   - [Audio / Subtitles — Subtitles](#54-audio--subtitles--subtitles)
   - [WSS](#55-wss)
6. [Preview and Frame Inspection](#6-preview-and-frame-inspection)
   - [Preview](#61-preview)
   - [Diagnostic preview](#62-diagnostic-preview)
7. [Application Settings](#7-application-settings)
8. [Profiles and Portable Files](#8-profiles-and-portable-files)
9. [Troubleshooting](#9-troubleshooting)

- [Appendix A. Formats and Limits](#appendix-a-formats-and-limits)
- [Appendix B. Keyboard Shortcuts](#appendix-b-keyboard-shortcuts)
- [Appendix C. Command-Line Diagnostics](#appendix-c-command-line-diagnostics)

## 1. Getting Started

### 1.1 System Requirements and Setup

The primary platforms are **Windows 10 x64 (21H2 or later)** and **Windows 11 x64**. Hardware output requires a Blackmagic Desktop Video driver compatible with your card and version of Windows. Virtual output works without a card or driver. Download the driver from Blackmagic Design’s [Capture and Playback support page](https://www.blackmagicdesign.com/support/family/capture-and-playback).

Support for **Windows 7 SP1 x64** is experimental. Use the same BMD Output build. Windows needs KB2533623 or a superseding update to load the libraries. Install the Segoe MDL2 Assets font manually to display the button icons.

1. Extract the archive to a writable folder, keeping the folder structure intact. Run `bmd-output.exe` from the root of that folder. The application loads its engine from `app\bmd-output-engine.dll` and saves its settings alongside the executable.
2. Obtain **FFmpeg 6.1.1 Full Shared for Windows x64**. The FFmpeg libraries are distributed separately. Copy all DLLs from the build’s `bin` folder into the `ffmpeg` folder alongside `bmd-output.exe`. If you already have this build elsewhere, you can select its DLL folder in the application settings. Look for `ffmpeg-6.1.1-full_build-shared` in [Gyan’s 6.1.1 release](https://github.com/GyanD/codexffmpeg/releases/tag/6.1.1).

   FFmpeg 6.1.1 Full Shared for Windows x64 is the only FFmpeg build verified to work with BMD Output 1.0.

3. Start `bmd-output.exe`. If any required files are missing from the selected folder, the application displays [`Missing FFmpeg libraries`](#91-startup-and-device-selection) and lists the missing DLLs. Open `File` → `Settings...`. Under `FFmpeg libraries`, enter the path in `Folder:` or click `…` to browse.
4. Wait for the automatic check. If the libraries load successfully, the `FFmpeg` and `Engine` versions appear on two lines below the field. Click `OK` to apply the path. If the check fails, verify that the folder contains the full set of DLLs from a single FFmpeg 6.1.1 Shared x64 build.

![Settings showing the FFmpeg folder and the detected FFmpeg and engine versions](images/settings.png)

*The `Settings` dialog after a successful library check. The `Engine` version shown is an example.*

### 1.2 First Playback

For a first test, use the supplied `samples/wide_stereo.mp4` file and the `720p50` progressive output mode.

1. In the main window, open the `Device` list and select `Virtual output (Preview only)`.
2. Click `Add…` and select `samples/wide_stereo.mp4`. Select the new row and click `Settings…` below the `Playlist` table.

   ![BMD Output main window with the virtual device and wide_stereo.mp4 selected](images/main-first-playback.png)

   *The blue outlines mark the `Device` list, the `Settings…` button for the selected item, and the `Play` button.*

3. In `Playlist item settings`, find the `Output` group on the `Video` tab. Under `Resolution:`, select `1280 x 720`. Under `Frame rate/scan:`, select `720p50`. For the virtual device, `Connection:` is already set to `Driver default`. Click `OK`.

   ![Output settings with 1280 x 720 and 720p50 selected](images/output-720p50.png)

   *The `Output` group on the `Video` tab.*

4. In the main window, click `Preview…`, then `Play`. The processed picture appears in `Preview`. The test clip runs for four seconds. Click `Play` again to replay it.

Virtual output processes the audio track but does not play it through the computer’s speakers or send a signal to a physical output. To check the audio, [use a receiver connected to a Blackmagic card](#2-output-devices).

## 2. Output Devices

1. Connect the Blackmagic device and verify that Desktop Video recognizes it. Connect a monitor or other receiving equipment to the output you intend to use.
2. If playback is running, click `Stop`. Click `Refresh` and select the card in the `Device` list. The number beside the name identifies the device, for example `[0] Intensity Pro`. After you switch devices, `Play` starts the selected item from the beginning.
3. Click `Details…` to see the card identifier and the outputs reported by the driver. Click `Copy` to copy these details to the clipboard.
4. Select a playlist row and open `Settings…` → `Video` → [`Output`](#52-video--output). Leave `Connection:` set to `Driver default` to use the routing configured in Desktop Video Setup. You can also select a specific output, such as `HDMI` or `Component`, for the duration of the output session. Check `Resolution:` and `Frame rate/scan:`, click `OK`, then click `Play`.

For a physical card, the available modes depend on the device, the connection, and the capabilities reported by the driver. If a saved mode in `Playlist item settings` is marked `(unavailable)` after you change cards or outputs, select an available mode. Use `Preview` to inspect the processed picture. Check the physical signal and audio on the connected equipment.

## 3. Playlists

### 3.1 Adding Files

Click `Add…` below the `Playlist` table or choose `File` → `Add files...` (`Ctrl+O`). You can select multiple video files or images in the dialog. You can also drag files from File Explorer into the main window. For the extensions listed by the `Media files` filter, see [A.1 Source Files](#a1-source-files).

| Column | Description |
| --- | --- |
| `Num.` | Row number in the current playlist order. [An icon beside the number](#44-playback-status) indicates playback, subtitle preparation, or seeking. |
| `Name` | Source filename. |
| `Length` | Item duration with its current settings. To set how long still images are shown, open `File` → `Settings...` → [`Still image duration, s:`](#72-general). |
| `Mode` | Assigned output mode. `Not set` means a mode has yet to be selected. |
| `Skip` | `Yes` means the application skips this row when advancing automatically or when you click `Previous item` or `Next item`. |

Double-click a row. If `Mode` is `Not set`, this opens [`Playlist item settings`](#5-playlist-item-settings). If a mode is already assigned, playback starts at the beginning of the item. To edit its settings, click `Settings…` below the table.

### 3.2 Editing the Playlist

- To select a range, click the first row, hold down `Shift`, and click the last row. To select individual rows, hold down `Ctrl` and click each row you want. Drag any selected row to the insertion line. The selected rows move together as a block and keep their original order. Press `Esc` to cancel the drag.
- `Up` and `Down` also gather the selected rows into a single block in their original order. `Up` places the block before the row that was immediately above the first selected row. `Down` places it after the row that was immediately below the last selected row.
- `Remove` deletes all selected rows. Pressing `Delete` does the same when the table has focus. `Clear` removes all rows.
- `Skip` toggles the skip flag for the selected row. To play a skipped item manually, select it while playback is stopped and click `Play`, or double-click its row if it has an assigned output mode.

During playback, you can add, move, or remove rows and edit the settings of other items. If you move the item that is playing, playback follows the new order when it advances. If you remove that item, the current file plays to the end. The application then tries to continue with the item that took its place. `Clear` also lets the current file finish. Click `Stop` to stop immediately.

### 3.3 Saving and Loading

Choose `File` → `Save playlist...` (`Ctrl+S`) to save a `.bmdplaylist` file. It stores the row order, `Skip` flags, individual item settings, and source file paths. When [moving a playlist to another computer](#83-moving-settings-and-playlists), make sure the source files and any external files are accessible at the specified paths.

To open a saved playlist, stop playback and choose `File` → `Load playlist...` (`Ctrl+L`). The loaded playlist replaces the current one.

## 4. Playback Controls

![BMD Output playback controls with the seek bar and master volume slider highlighted](images/playback-controls.png)

*The blue outlines mark the seek bar on the left, the master volume slider on the right, and the `Play` button.*

### 4.1 Starting, Pausing, and Repeating

Select an item and click `Play`. If nothing is selected, playback starts at the first row without a `Skip` flag. During playback the same button becomes `Pause`. Click `Play` again to resume from the paused position. `Stop` ends the session and resets the playback position. `Previous item` and `Next item` move to the previous or next item, skipping rows marked `Skip`.

If `Mode` is `Not set`, the behavior of `Play` depends on [`Skip unplayable items`](#72-general). With the default setting (off), the application opens `Playlist item settings` for that row. Choose an output mode, click `OK`, then click `Play`. With skipping enabled, playback advances to the next row. The same rule applies when playback advances automatically to a row with no assigned mode.

The repeat button cycles through three modes. Hover over the button to see the current mode.

| Tooltip | Behavior |
| --- | --- |
| `Repeat: off` | Playback stops after the last playable item. |
| `Repeat: playlist` | Playback returns to the beginning of the list and skips rows marked `Skip`. |
| `Repeat: current item` | The current item repeats unless it is marked `Skip`. |

Pausing, seeking, or switching files stops hardware output. The application sets up the output again before playback resumes, so the receiver may briefly lose the signal. A still image plays continuously across repeats with `Repeat: current item`. The same applies to `Repeat: playlist` when the playlist contains just one still image and it is not marked `Skip`.

### 4.2 Seeking and Time Displays

Click the desired point on the seek bar or drag the slider. As you drag, a tooltip shows the target time in `HH:MM:SS` from the start of the playback segment. Playback moves to the selected time when you release the mouse button. With the seek bar in focus, `←` moves back five seconds and `→` moves forward five seconds. You can also seek while paused, then click `Play` to resume.

| Position | Click to switch between |
| --- | --- |
| Left display | Elapsed time and time remaining for the current item. |
| Right display | Duration of the current item and total duration of all playlist rows, including those marked `Skip`. |

### 4.3 Master Volume

The shorter slider sets the master volume from −96 to 0 dB and works during playback. As you drag it, the current level in dB appears above the slider. When either slider has focus, `↑` raises the volume by 1 dB and `↓` lowers it by 1 dB. At 0 dB, the master volume passes the signal at the [level set for the item](#53-audio--subtitles--audio).

### 4.4 Playback Status

During playback, the status bar shows `Playing` and the filename. A clock beside a playlist row can mean that subtitle extraction is queued or in progress. If playback is waiting for subtitles, a clock also appears on the `Play` button and the status bar reads [`Preparing subtitles...`](#subtitle-preparation-and-cache). During a seek, the clock appears beside the current row and on `Play`, and `Seeking to HH:MM:SS...` shows the target position. Click `Stop` to cancel the wait. Click `Log…` to open the log.

## 5. Playlist Item Settings

Select a playlist row and click `Settings…` below the table. In `Playlist item settings`, the `Video` tab contains the picture and output settings. The `Audio / Subtitles` tab contains the audio and subtitle settings. The `WSS` tab is also available for `625i50 PAL`.

Under `Source file`, `File:` shows the path to the source file. To replace the file, enter a new path or click `Browse…`. The line below shows the duration, resolution, frame rate, sample aspect ratio (`SAR`), display aspect ratio (`DAR`), scan type, and chroma subsampling, where available. For variable frame rate (`VFR`) video, the frame rate shown is an average. For a still image, `Still image` appears in place of the duration.

| Control | Description |
| --- | --- |
| `Defaults` | Restores the item’s default settings and clears its assigned output mode. The path in `File:` is retained. |
| `Preview…` | Opens [`Diagnostic preview`](#62-diagnostic-preview) to inspect processing frame by frame. Select a mode under `Output` first. |
| `OK` | Validates and saves the item settings. |
| `Cancel` | Closes the dialog and discards pending edits. Output settings already applied with [`Apply to all`](#applying-an-output-mode-to-the-playlist) stay in the playlist. |

The status bar shows the pixel format, video color matrix and range, scan type, and audio format. For interlaced output it also shows the field order. Hover over the text if it does not fit.

### 5.1 Video — Source and Processing

When preparing source material, match its resolution, display aspect ratio, frame rate, and scan type to the intended output mode where possible. This lets you choose the conversion algorithms in advance and reduces the processing needed during playback.

![Source video parameters and Filters groups with example Crop and Trim settings](images/video-source-filters.png)

*The `Video` tab with `Crop (px)` and `Trim` outlined in blue.*

#### Source Video Parameters

These settings determine how the application interprets the source video. For files with accurate metadata, `Auto` and `From file SAR` are usually sufficient.

| Control | Description |
| --- | --- |
| `Scan type:` | `Auto` uses the source scan type. `Progressive` treats the picture as progressive. `Interlaced TFF` sets top field first, and `Interlaced BFF` sets bottom field first. |
| `Color/range:` | `Auto` uses the source metadata. `BT.709`, `PAL`, and `NTSC` specify the input color matrix. Each is available with either `limited` or `full` range. |
| `Aspect ratio:` | `From file SAR` uses the pixel aspect ratio recorded in the file. `Square pixels` treats the pixels as square. Select `Custom DAR` to specify the display aspect ratio manually. |
| `Custom DAR:` | Numerator and denominator for `Custom DAR`. For example, enter `16` and `9` for a source intended for 16:9 display. |

#### Deinterlace Filter

`Deinterlace filter:` controls field processing before cropping and scaling. With `Scan type:` set to `Auto`, the application reads the scan type and field order from the file. Select `Interlaced TFF` or `Interlaced BFF` to set field order manually. The filter is unavailable when the resulting scan type is progressive. The top field contains the top line and every other line below it. The bottom field contains the intervening lines. Either field can come first in time.

The table describes each filter’s output before resizing or conversion to the frame rate selected under `Output`. For example, `50i` contains 25 frames, or 50 fields, per second.

| Option | Result and use |
| --- | --- |
| `BWDIF` | The default. Uses motion information to reconstruct missing lines and produces one full-height frame per field, for example `50i` → `50p`. Suitable for conventional interlaced footage with motion between fields. |
| `YADIF` | Reconstructs lines using neighboring lines and frames. Produces one full-height frame per field. Compare it with `BWDIF` if you see artifacts along moving edges. |
| `W3FDIF Simple` | The simpler variant of the Weston 3 Field deinterlacing filter. Uses neighboring fields to reconstruct missing lines and produces one full-height frame per field. |
| `W3FDIF Complex` | Uses the same method with a wider set of vertical samples. Output dimensions and frame rate are the same as for `W3FDIF Simple`. Compare the two on fine detail and moving edges. |
| `ESTDIF` | Reconstructs missing lines by following the direction of edges within each field. Produces one full-height frame per field. Compare it with `BWDIF` on diagonal lines and small text. |
| `IVTC (3:2)` | Inverse telecine for progressive material that was converted to interlaced video using a 3:2 cadence. Matches fields from the same original frame, then removes one frame in every five. Typical conversions are `59.94i` → `23.976p` and `60i` → `24p`. |
| `IVTC + BWDIF` | Use this variant when some frames still show interlacing artifacts after field matching. Before duplicate removal, `BWDIF` deinterlaces only the frames flagged as interlaced by the field matcher, preserving the frame rate at this step. The final frame rate is the same as for `IVTC (3:2)`. |
| `Separate fields` | Outputs each field as a half-height frame in its original temporal order. For example, `720 x 576` at `50i` becomes `720 x 288` at `50p`. Use it to inspect individual fields or scale them afterward. |
| `Keep top field` | Keeps only the top field of each frame. Output has half the original height and retains the source frame rate. For example, `720 x 576` at `50i` becomes `720 x 288` at `25p`. |
| `Keep bottom field` | Keeps only the bottom field of each frame. Output height and frame rate are the same as for `Keep top field`. Choose the field that contains the set of scan lines you want to keep. |
| `Bob (line doubling)` | Takes each field in turn and doubles every line to produce a frame at the original height. For example, `50i` becomes `50p`. Useful for checking motion from field to field. Diagonal edges can show stair-stepping. |
| `Off` | Keeps each original field pair together. If interlaced output requires a different rate, the application repeats or drops whole frames. On progressive output, the offset between lines from the two fields remains visible along moving edges. |
| `Weave (PsF)` | Use when the source is flagged as interlaced but both fields represent the same instant. The filter preserves the luma lines, picture height, and frame rate. Formats such as 4:2:0 have fewer lines of chroma than of luma. In this case the filter reconstructs the missing chroma samples according to the source frame’s field structure. It then marks the frame as progressive. For example, `25p` carried as progressive segmented frame (PsF) in a `50i` stream is processed as `25p` again. |

In the basic field extraction modes and in `Off`, the application processes chroma samples separately for each field of interlaced material. This prevents color from bleeding between fields during conversion from 4:2:0.

If successive fields were captured at different times, use a conventional deinterlacer such as `BWDIF`. With `50i` footage, each of the 50 fields captured per second contributes a separate output frame.

Both IVTC variants match fields automatically. At cuts, in mixed material (such as telecined and native interlaced footage), or where the cadence breaks, you may see combing along moving edges or uneven motion. Use [`Diagnostic preview`](#frame-navigation) to compare the results frame by frame.

#### Trim

Enable `Trim` and set the segment boundaries. Playback includes the frame at `From:` and stops just before the frame at `To:`. To play to the end of the video, leave `To:` blank or set it to zero. Under `Units:`, choose `Timecode` (`HH:MM:SS.mmm`), `Seconds`, or `Frames`. Frame numbering in `Frames` starts at zero. Changing units converts both boundaries. For `VFR` sources, time is generally more useful because conversion to frames uses the average frame rate.

If a time falls between two frames and timestamps are available, the application moves the boundary to the start of the next frame. For example, at 25 fps with timestamps starting at zero, entering `132.5` seconds in `From:` gives `132.52` seconds. The bottom of the dialog shows `Checking trim...` during the check. Embedded audio and both subtitle layers use the video boundaries. External audio has [its own `Trim`](#audio-trim-and-playback). For still images, `Trim` is unavailable on the `Video` tab.

#### Crop and Padding

Enable `Crop (px)`. The four fields correspond to the left, top, right, and bottom edges. A positive value crops that edge. A negative value adds black padding. For example, `12` on the left removes 12 columns, and `-8` at the top adds 8 lines. This step precedes scaling and `Fit`.

With `Precise` cleared, the step size depends on the chroma subsampling at this stage. For 4:2:0, the step is 2 pixels on both axes. For 4:2:2, it is 2 pixels horizontally and 1 vertically. If you enter a value between two allowed values, the application rounds it up. With a step of 2, for example, `3` becomes `4` and `-3` becomes `-2`. Enable `Precise` for single-pixel adjustments. The application resamples the chroma when necessary. This increases CPU load and can slow video processing on less powerful systems. To check the subsampling at each stage, see [the `Chroma` column in the diagnostic preview](#processing-stages).

#### Resize and Fit

`Resize filter:` selects the resampling method used to scale the picture.

| Option | Description |
| --- | --- |
| `Lanczos` | The default. Preserves fine detail but can accentuate ringing near high-contrast edges. |
| `Bicubic` | Uses cubic interpolation for a balance between sharpness and smoothing. |
| `Bilinear` | Uses linear interpolation between neighboring pixels for a softer picture. |
| `Spline` | Uses spline interpolation for smooth scaling while retaining detail. |
| `Area` | Averages pixels over the corresponding source area when downscaling. Useful for reducing shimmer in fine detail. |
| `Nearest` | Takes the nearest pixel without averaging. Useful for pixel art with sharp edges. |
| `None (1:1)` | Keeps the image at its size after `Crop (px)` and centers it. Edges that extend beyond the available area are cropped, and any unused space is filled with black. Placement assumes square pixels. `Aspect ratio:`, `Fit:`, and `SD aspect ratio:` are unavailable. |

`Fit:` controls placement in the active picture area. `Letterbox` preserves the aspect ratio and adds black bars where needed. `Stretch` fills the entire area and can change the proportions. `Crop` preserves the aspect ratio, centers the picture, and crops the edges that extend beyond the area.

For SD, `SD aspect ratio:` sets the intended display aspect ratio to `4:3` or `16:9`. `Output` sets the full raster dimensions, and [`SD active pixels per video line`](#74-sd-active-pixels-per-video-line) sets the active width to 720 or 704 pixels. For `720 x 486` output, the picture normally occupies the bottom 480 lines, with six black lines at the top. If exactly 486 lines remain after input deinterlacing and manual cropping, all 486 are used. Lines added by negative `Crop (px)` values do not count toward this check.

#### Logo

Enable `Logo`, then enter the path to a still PNG in `File:` or click `…` to browse. `X, px:` and `Y, px:` set the position of the logo’s top-left corner in the full output raster. The origin is at the top left. X increases to the right and Y increases downward. The application overlays the PNG at its original pixel dimensions after scaling and fitting the video. PNG transparency is preserved. Parts of the logo outside the frame are clipped.

#### Interlace Filter

In standard progressive-to-interlaced conversion, `Interlace filter:` forms a pair of fields from two successive pictures. For `50i` output, for example, the application first converts the video to 50 pictures per second. It then takes the lines for one field from the first picture and those for the other field from the next, producing 25 interlaced frames per second. The output mode determines which field comes first.

Select an interlaced mode under `Output` to choose a filter. The list is unavailable for progressive output, for [automatic telecine](#frame-rate-conversion) (for example `23.976p` → `59.94i`), and when an interlaced source retains its field pairs with `Deinterlace filter:` set to `Off`. In the option names, `VLPF` stands for vertical low-pass filter. For all five options, the `Output` mode determines the output rate.

| Option | Result and use |
| --- | --- |
| `Simple` | The default. Takes the lines for each field without vertical smoothing. Fine horizontal lines may flicker on an interlaced display. |
| `Linear VLPF` | FFmpeg’s linear vertical filter takes a weighted average of each line and its two neighbors before selecting the lines for a field. This reduces flicker in fine horizontal detail at the cost of a slightly softer picture. |
| `Complex FFMPEG` | An FFmpeg vertical filter with a different set of coefficients. Fine detail may look sharper than with `Linear VLPF`. The amount of flicker depends on the source picture. |
| `Linear VLPF (alt)` | BMD Output’s implementation uses the same three-line weights (`1:2:1`) as `Linear VLPF`. The results are similar, although rounding and edge handling can differ. |
| `Lanczos VLPF` | Filters the picture vertically using Lanczos3 and samples it at the line positions for each field. It samples more neighboring lines than `Linear VLPF` and can produce ringing near high-contrast edges. The `Resize filter:` setting is independent. |

To compare filters, select the `Interlace` stage in `Diagnostic preview` and enable [`Bob (preview)`](#frame-navigation). Inspect successive fields for differences in small text, horizontal lines, and high-contrast edges. To judge flicker during playback, use a connected interlaced monitor.

For the parameters of FFmpeg’s built-in filters, see the [FFmpeg Filters Documentation](https://ffmpeg.org/ffmpeg-filters.html).

#### Frame Rate Conversion

The application matches the video rate to `Frame rate/scan:` without changing playback speed or audio tempo. It chooses the conversion method using the rate after input processing. For example, if `BWDIF` converts `50i` to `50p`, rate conversion starts from `50p`.

**Automatic telecine** applies to progressive video with a known constant frame rate for the combinations below. The last column gives the number of fields taken from each successive source frame in one repeating cycle.

| Processed video | Output mode | Fields per source frame |
| --- | --- | --- |
| `23.976p` | `59.94i` | `2, 3` |
| `24p` | `60i` | `2, 3` |
| `24p` | `50i` | 2 fields from each of the first 11 frames, then 3 from the 12th. |
| `25p` | `60i` | `2, 3, 2, 3, 2` |

In this table, `23.976` stands for 24,000/1001 frames per second and `59.94` for 60,000/1001 fields per second. The application compares the exact fractions when choosing a cadence. For example, `24p` → `59.94i` and `23.976p` → `60i` use timestamp-based conversion. During telecine, the telecine filter assembles the fields itself, so `Interlace filter:` is unavailable.

**Timestamp-based conversion** applies to all other combinations, including sources with a variable or unknown frame rate. FFmpeg’s `fps` filter repeats or drops frames as needed.

- For progressive output, `fps` produces the requested number of frames per second.
- For ordinary interlaced output, the video is first converted to the output field rate. The selected `Interlace filter` then assembles pairs of fields. For example, in `25p` → `50i`, each source picture is supplied twice so that both fields of an output frame come from the same picture.
- For an interlaced source with `Deinterlace filter:` set to `Off`, conversion operates on whole frames, keeping each pair of fields together. For example, `50i` → `59.94i` changes the frame rate from 25 to approximately 29.97 frames per second.

### 5.2 Video — Output

Use the `Output` group to set the output mode for the selected item. The options depend on the device selected in the `Device` list in the main window.

| Control | Description |
| --- | --- |
| `Connection:` | `Driver default` uses the card’s current output routing. To select a specific output for this session, choose a connector reported by the driver. When output stops, the application releases the override and records the routing reported by the driver in the `Log`. For `Virtual output (Preview only)`, this field is fixed at `Driver default`. |
| `Resolution:` | Width and height of the full output raster. Selecting a resolution updates the `Frame rate/scan:` list. |
| `Frame rate/scan:` | Output rate and scan type. In `720p50`, 50 means 50 progressive frames per second. In `625i50 PAL`, it means 50 fields, or 25 full frames, per second. The mode determines the field order. |

The status bar shows the parameters of the selected mode. Video output is limited-range `UYVY 8-bit SDR`. The color matrix is `BT.601` for SD and `BT.709` for HD and UHD. Audio output is 16-bit `PCM 48 kHz, 2 ch`. For scaling and placement within the raster, see [5.1 Video — Source and Processing](#51-video--source-and-processing).

For a physical device, the application checks whether the selected connection supports the mode. `Virtual output (Preview only)` has [its own list of modes](#a2-output-formats). If the current mode is marked `(unavailable)` after you change the device or connection, select a supported mode for that item.

#### Applying an Output Mode to the Playlist

`Apply to all` copies only `Connection:`, `Resolution:`, and `Frame rate/scan:` to the target rows in the current playlist. Leave `Only not set` selected to apply the mode only to rows whose `Mode` is `Not set`. To apply it to the entire playlist, clear `Only not set` and confirm in the `Apply to all` dialog. The changes take effect immediately and remain in the playlist even if you later close the item settings with `Cancel`.

### 5.3 Audio / Subtitles — Audio

Under `Audio`, select one track for output. When `External` is cleared, `Track:` lists the audio tracks in the main file. For external audio, select `External`, enter a path in `File:` or click `Browse…`, then choose the track under `Track:`. The external source can be an audio file or a media container with one or more audio tracks.

![Audio / Subtitles tab with an embedded stereo track and an external SRT file selected](images/audio-subtitles-settings.png)

*The `Audio` group uses an embedded stereo track. `Primary (SRT / ASS)` uses an external SRT file.*

| Control | Description |
| --- | --- |
| `Track:` | `Auto` lets FFmpeg choose the track. To use a specific track, select its stream number. `None (silence)` outputs silence. The line below shows the codec, channel count, sample rate, and ReplayGain adjustment if available. |
| `Delay, ms:` | Shifts the audio relative to the picture by −60,000 to +60,000 ms. Positive values play the audio later, negative values earlier. The offset applies to the segment selected with `Trim`. |
| `ReplayGain` | Applies the loudness adjustment stored for the selected track (`Track Gain`). If present, the value appears below `Track:`, for example `RG -2 dB`. The checkbox is unavailable for tracks without `Track Gain`. |
| `Volume, dB:` | Adjusts the item’s audio level from −96 to +12 dB. The default is 0 dB. The application adds this gain, any enabled `ReplayGain` adjustment, and the [master volume setting in the main window](#43-master-volume), all in dB. |

#### Mixing

Audio output is 16-bit stereo PCM at 48 kHz. The `Mixing:` options depend on the channel count of the selected track.

| Option | Description |
| --- | --- |
| `Standard stereo` | Preserves the left and right channels of a stereo track. Applies a standard stereo downmix to a multichannel track. |
| `Front L/R only` | Uses only the front left and front right channels of a multichannel track. |
| `Mono - same on L/R` | Mixes to mono and sends the same signal to both output channels. |
| `Dolby Surround` | Produces a matrix-encoded stereo downmix of a multichannel track for a compatible Dolby Surround decoder. |
| `Dolby Pro Logic II` | Produces a matrix-encoded stereo downmix of a multichannel track for a compatible Dolby Pro Logic II decoder. |

For stereo input, the choices are `Standard stereo` and `Mono - same on L/R`. For mono, the application automatically duplicates the single channel. All five options are available for multichannel input.

#### Audio Trim and Playback

Embedded audio uses the boundaries set in [`Video` → `Trim`](#trim). For an external track, you can enable a separate `Trim` and set `From:` and `To:`. The application aligns the start of the selected audio segment with the start of the video segment, then applies `Delay, ms:`. Leave `To:` blank or set it to zero to play to the end of the audio file.

Changing `Units:` converts both `From:` and `To:`. Use `Timecode` for `HH:MM:SS.mmm` or `Seconds` for time in seconds. `Frames` uses the frame rate of the main video, and `Samples` uses the original sample rate of the selected audio track. For example, 48,000 samples at 48 kHz span one second. For `VFR` video, it is generally easier to enter a time.

The application reads and decodes audio in chunks during playback. It opens a separate input for audio even when audio and video share a container. When you seek, the application locates the audio position independently. It reads a short stretch of audio immediately before the target to initialize the decoder. For an embedded Matroska track, it may use the video index to locate that position. The `Seeking` status covers both the lookup and this preroll.

The item ends when the longer track finishes, after accounting for `Trim` and `Delay, ms:`. If the audio ends first, output continues with silence until the video ends. If the video ends first, the application holds the last frame or outputs black for the rest of the audio, depending on [`Hold last frame when video ends`](#72-general).

### 5.4 Audio / Subtitles — Subtitles

The `Subtitles` group supports two layers. `Primary (SRT / ASS)` accepts SRT and ASS/SSA. `Secondary (SRT only)` accepts SRT. Under `Track:`, select a subtitle track for each layer you want to use. Select `None` to turn a layer off. The list shows the supported text tracks found in the selected source.

For embedded subtitles, select a track from the main file. For external subtitles, select `External` for the appropriate layer, enter the path in `File:` or click `…` to browse, then check `Track:`. An external source can be a standalone text file or a container with supported subtitle tracks. Each layer remembers its embedded and external track selections separately.

#### Placement, Style, and Timing

ASS/SSA subtitles are rendered after input deinterlacing, before `Crop (px)` and scaling. The application honors the subtitle author’s styles, cue positions, and effects, and uses fonts embedded in the container. Subsequent cropping can cut off text near the picture edges.

SRT subtitles are rendered after `Fit:`. Primary SRT cues are centered at the bottom, and secondary SRT cues are centered at the top. The secondary layer is drawn over the primary layer, including when the primary layer uses ASS/SSA. SRT text is white with a black outline. The margin from the corresponding top or bottom edge is 8% of the active picture height. For SD output, rendering accounts for the display aspect ratio so the characters retain their shape on screen.

| Control | Description |
| --- | --- |
| `Font:` | Font family for SRT. Select an installed font from the list or enter its name. |
| `B` | Enables bold SRT text. The button is available when a bold face of the selected font family is installed. |
| `Size:` | SRT font size relative to a reference frame 1080 lines high. The range is 1 to 200, with a default of 48. The size scales in proportion to the actual frame height. |
| `Encoding:` | Character encoding of external subtitles. `Auto (UTF-8 / BOM)` handles UTF-8 and Unicode files with a byte order mark. For text in the corresponding legacy encoding, select `Windows-1251 (Cyrillic)` or `Windows-1252 (Western)`. |
| `Delay, ms:` | Shifts this layer alone by −60,000 to +60,000 ms. Positive values show cues later, negative values earlier. |

[`Trim` on the `Video` tab](#trim) sets the playback segment for both subtitle layers. An external subtitle file keeps its original timestamps. For example, if playback starts at `00:00:10.000`, a cue at the ten-second mark appears at the start of the segment. Use `Delay, ms:` to adjust a layer’s timing separately.

#### Subtitle Preparation and Cache

The application extracts embedded subtitles and subtitle tracks from external containers in advance and stores them in a temporary cache. Preparation starts when you select a track in the item settings. When you load a saved playlist, its configured subtitle sources enter the queue in playlist order. Standalone SRT and ASS/SSA text files are read directly when playback starts.

- The application processes one container at a time. With `Extract all embedded subtitle tracks` enabled, it extracts all supported subtitle tracks in a single pass. With the setting disabled, it extracts only the requested tracks. Selecting a different track later may require another pass.
- A clock beside a row means extraction is queued or in progress. If you click `Play` before preparation finishes, the file needed for playback takes priority in the queue. The status bar shows `Preparing subtitles...`. Playback starts when the selected tracks are ready. An item that does not need subtitles from a container can start immediately. `Diagnostic preview` can also request subtitle preparation.
- `Stop` cancels the pending playback request. Preparation of tracks still selected in the playlist can continue in the background. When you close the item settings, the application cancels unfinished work on a subtitle source if no playlist row still needs it. See the `Log` for progress and errors.
- The cache is reused when you seek, replay the same item, or change subtitle styling. The cache is in `temp/subtitles`, relative to the folder containing `bmd-output.exe`. On a normal exit, the application removes the cache for its session.

### 5.5 WSS

`WSS` (Wide Screen Signalling) tells a compatible receiver the picture format and other signal characteristics. The tab is available for `625i50 PAL` with a `720 x 576` raster. Select `Enable` to write the WSS signal into the first line of the output raster after picture processing and field assembly. This is line 23 of the PAL signal.

![WSS tab with signaling enabled and 16:9 Anamorphic selected](images/wss-settings.png)

*The `WSS` controls on their own tab.*

The remaining controls on this tab set only the WSS signaling bits. For example, `Teletext subtitles present` tells the receiver that teletext subtitles are available. To display them, the receiver also needs the actual teletext data in the signal.

#### Picture Format

Under `Aspect ratio:`, select the description that matches the picture you have prepared.

| Option | Picture format |
| --- | --- |
| `4:3 Full format` | A 4:3 picture fills the frame. |
| `14:9 Letterbox, centre` / `14:9 Letterbox, top` | A 14:9 picture letterboxed in a 4:3 frame, centered vertically or aligned to the top. |
| `16:9 Letterbox, centre` / `16:9 Letterbox, top` | A 16:9 picture letterboxed in a 4:3 frame, centered vertically or aligned to the top. |
| `>16:9 Letterbox, centre` | A picture wider than 16:9, letterboxed in the center of a 4:3 frame. |
| `4:3 Full format (protect 14:9 centre)` | A full 4:3 frame with important detail kept within the central 14:9 area. |
| `16:9 Anamorphic` | An anamorphic picture intended for 16:9 display. For anamorphic PAL, for example, set [`SD aspect ratio:`](#resize-and-fit) to `16:9` on the `Video` tab and select `16:9 Anamorphic` on the `WSS` tab. |

#### Additional Signal Flags

| Control | Description |
| --- | --- |
| `Source mode` | `Camera mode` is the default. `Film mode` is intended for film material and still images. |
| `PALplus colour coding` | Signals the presence of Colour Plus coding. In `Camera mode` this denotes Motion Adaptive Colour Plus. In `Film mode` it denotes fixed Colour Plus. |
| `PALplus modulated helper signal` | Signals the presence of the PALplus helper signal. Available for `16:9 Letterbox, centre` and `>16:9 Letterbox, centre`. For these formats, the standard allows a maximum of 430 active picture lines. Check that the picture height meets this limit. |
| `Open subtitles:` | Describes the position of subtitles already visible in the picture. Select `None` if there are none, or `Inside active image` if they lie entirely within the active picture. If any part extends beyond it, select `Outside active image`. |
| `Teletext subtitles present` | Signals that subtitles are available via teletext. This flag is independent of `Open subtitles:`. |
| `Surround sound` | Signals surround sound. When cleared, the flag gives no information about surround sound. |
| `Copyright asserted` | Signals that copyright has been asserted. When cleared, the status is unknown or copyright has not been asserted. |
| `Copying restricted` | Signals that copying is restricted. |

To inspect the signal, open [`Diagnostic preview`](#processing-stages) and select the `WSS` stage. The `Method` column shows the PAL line number and the hexadecimal WSS value. The value also appears in the `Log`. Check the receiver’s response on WSS-compatible equipment.

The signal is specified in [ETSI EN 300 294 V1.4.1](https://www.etsi.org/deliver/etsi_en/300200_300299/300294/01.04.01_60/en_300294v010401p.pdf).

## 6. Preview and Frame Inspection

In the main window, `Preview…` shows the finished output raster during playback. In `Playlist item settings`, the button of the same name opens `Diagnostic preview` to inspect the processing frame by frame.

### 6.1 Preview

Click `Preview…` in the main window and start playback. The window shows the processed output frame. With hardware output, a frame reaches `Preview` after the driver reports that its output is complete. With `Virtual output (Preview only)`, a software timer controls when each frame is shown. Under heavy load, `Preview` may skip frames. For hardware output, the `dropped` counter in the log tracks frame loss at the card. The preview displays each interlaced frame with both fields together, so moving edges can show an offset between lines from the two fields.

Right-click the picture to open the preview menu.

![Preview window with its context menu open](images/preview-menu.png)

*The `Preview` context menu over a frame from the sample clip.*

| Menu item | Description |
| --- | --- |
| `Stay on top` | Keeps the window above other windows. |
| `Keep aspect ratio` | Fits the picture inside the window at the selected aspect ratio. When cleared, the picture fills the window. |
| `Original aspect ratio` / `4:3` / `16:9` | Sets the display aspect ratio when `Keep aspect ratio` is enabled. `Original aspect ratio` uses the aspect ratio of the output picture, taking `SAR` into account. |
| `1:2` / `Original size` / `2:1` | Sets the viewing area’s width and height to 50%, 100%, or 200% of the output raster dimensions, respectively. For example, with PAL output, `Original size` sets the viewing area to `720 x 576` pixels. The window resizes automatically when the output resolution changes. |
| `Free` | Allows manual resizing. The window keeps its current size when the output resolution changes. |
| `Full screen` | Toggles full-screen mode. Double-clicking the picture does the same. Press `Esc` to return to windowed mode. |

Window size and picture aspect ratio are set independently. The preview applies smoothing when reducing the picture or enlarging it by a noninteger factor. At 1:1, or when enlarged by whole-number factors on both axes, pixels are displayed without smoothing. To move the window, drag its title bar or the picture itself with the left mouse button. Click `Preview…` again to close it.

### 6.2 Diagnostic preview

In `Playlist item settings`, choose a mode under `Output` and click `Preview…` beside `Defaults`. You can inspect the processed frame before saving the item settings. During playback, you can open the settings for another row and inspect its picture. To inspect the item that is playing, stop playback first.

![Diagnostic preview with the processing stage table, picture, and frame navigation controls](images/diagnostic-preview.png)

*The `Output raster` stage is selected.*

#### Processing Stages

Click a row in the table above the picture to see the output of that stage. `Source` shows the decoded source frame, taking any `Trim` settings into account. `Output raster` shows the final frame with its overlays, including the signaling line when [WSS](#55-wss) is enabled. The rows in between show the stages used with the current settings.

| Column | Description |
| --- | --- |
| `Stage` | Name of the processing stage. |
| `Raster` | Frame width and height in pixels. |
| `FPS / Fields` | Frame rate and, for interlaced stages, field rate. |
| `Scan` | Progressive scan (`Prog.`) or field order (`TFF` / `BFF`). |
| `SAR / DAR` | Pixel aspect ratio and display aspect ratio. |
| `Chroma` | Chroma subsampling at this stage. |
| `Method` | Algorithm or settings used at this stage. |

#### Frame Navigation

- Click the desired point on the seek bar or drag the slider. As you drag, the time from the start of the selected segment appears below the picture. The title bar shows `Seek position:` and the approximate target frame number. Rendering starts when you release the mouse button.
- Click `<` or `>` to step back or forward one frame. Use `<<` or `>>` to move ten frames at a time. When the `Zoom:` list is closed, press `←` to step back one frame or `→` to step forward one. Press `↓` to move back ten frames or `↑` to move forward ten. To jump to a specific frame, enter its number and click `Go to frame`. Numbering starts at 1. The title bar shows `Current position:` followed by the current frame number and the total frame count. A leading `~` marks an estimate. A `?` marks a value that is not yet known.
- `Bob (preview)` is available for interlaced stages. It shows each field in turn, doubling its lines. In this mode, a single navigation step advances one field, and `Top field` or `Bottom field` appears beside the time.

When you switch stages or refresh the settings, the application tries to display the frame closest to the previous time position. The frame number can change if the two stages have different frame rates.

#### Zoom and Refresh

`Zoom:` sets the magnification from `3:1` to `1:5`. At `1:1`, one raster pixel corresponds to one screen pixel. The preview applies smoothing when downscaling. `Fit` sizes the window to the picture at the current zoom, within the available screen space. It runs once when the window opens, after the first frame is ready. If the picture is larger than the viewing area, drag it with the left mouse button to pan. The mouse wheel pans vertically. Hold `Shift` and use the wheel to pan horizontally.

Changes to [`Crop (px)` and `Precise`](#crop-and-padding) appear automatically. For other changes, click `Refresh`. The status `Refresh required` means the open item settings contain changes that the diagnostic preview has yet to apply.

The status reads `Rendering...` while the application prepares a frame. With a constant frame rate and a usable seek index, decoding can begin near the target position. This also applies to the four automatic telecine combinations in [Frame Rate Conversion](#frame-rate-conversion). For `VFR`, inverse telecine, or sources with unreliable timestamps, the application may need to decode sequentially from the start of the selected segment. In that case, the farther into the segment you seek, the longer the wait.

## 7. Application Settings

Open `File` → `Settings...` to edit the [active profile’s settings](#8-profiles-and-portable-files). Click `OK` to apply the changes or `Cancel` to close the dialog.

![Settings dialog showing FFmpeg libraries, General, Button style, and SD active pixels per video line](images/settings.png)

*Application settings for the active profile.*

### 7.1 FFmpeg Libraries

Under `FFmpeg libraries`, `Folder:` specifies the folder containing the DLLs. Enter the path or click `…` to browse. A relative path is resolved from the folder containing `bmd-output.exe`. The default is the `ffmpeg` subfolder.

The application checks the libraries when you open `Settings`, when you select a folder with `…`, and when you leave the `Folder:` field after editing it manually. The `FFmpeg` and `Engine` versions appear beneath the field, or an error message explains why the check failed. See the `Log` for details. Click `OK` to save the new path.

### 7.2 General

| Setting | Description |
| --- | --- |
| `Skip unplayable items` | If an item has no output mode or fails to play, the application writes the reason to the `Log` and moves on to the next row. If it runs out of playable items, output stops even when repeat is enabled. The checkbox is cleared by default. With the default setting, attempting to play an item marked `Not set` opens its settings. A playback error stops output. |
| `Still image duration, s:` | Display time for a still image. The default is 10 seconds. Values must be greater than zero and at most 86,400 seconds. Use a period as the decimal separator. The up and down arrows change the value by one second, preserving the fractional part. |
| `Hold last frame when video ends` | Determines what to show when the audio outlasts the video. When enabled (the default), the last frame remains on screen. When disabled, the application outputs black. |
| `Extract all embedded subtitle tracks` | When enabled (the default), the application [prepares all supported subtitle tracks in a container in one pass](#subtitle-preparation-and-cache). When disabled, it prepares only the requested tracks. This also applies to external subtitle containers. |
| `Logging detail level:` | `Normal` records routine messages, warnings, and errors. `Debug` adds diagnostic information for troubleshooting. Click `Log…` to view the log. |

### 7.3 Button Style

Under `Button style`, select `Outline` for outlined playback icons or `Solid` for filled icons. The default is `Outline`.

### 7.4 SD Active Pixels per Video Line

`SD active pixels per video line` sets the active picture width for SD output.

| Option | Description |
| --- | --- |
| `720 (ITU-601)` | Uses all 720 pixels on each line for the picture. This is the default. |
| `704 (PC)` | Uses the central 704 pixels for the picture and adds 8 black pixels on each side to complete the 720-pixel raster. |

[`Fit:` and `SD aspect ratio:`](#resize-and-fit) use the selected active picture area. With `None (1:1)`, the picture is placed in this area at its original scale. The setting applies to all SD modes with a 720-pixel-wide raster in the active profile.

## 8. Profiles and Portable Files

A profile stores the application settings, selected device, current playlist and item settings, master volume, repeat mode, and window settings. Changes are saved to the active profile. The main window’s title bar shows the name of any user-created profile.

| Profile | File |
| --- | --- |
| `Default` | `settings.json` alongside `bmd-output.exe`. |
| Named profile | `profiles/<name>.json` in the application folder. The `profiles` folder is created on first use. |

### 8.1 Selecting and Creating Profiles

On a normal launch, the application opens the `Default` profile. If it is already in use, the next instance opens `Select Profile`. If no named profiles exist yet, `New Profile` opens instead. Canceling at this point closes the new instance.

![Select Profile dialog with Current and In use markers](images/select-profile.png)

*In `Select Profile`, `(Current)` marks the profile in this instance and `(In use)` marks a profile open in another instance.*

- **Open another profile.** Stop playback and choose `File` → `Switch Profile…`. In `Select Profile`, select an available profile and click `Open`.
- **Create a profile with an empty playlist.** In `Select Profile`, click `New Profile…`, enter a name, and click `Create`. The new profile uses the FFmpeg path from `Default`. The application prompts you to select a device.
- **Copy the current profile.** Choose `File` → `Save as New Profile…` and enter a name. `Create` saves a copy. `Create and Switch` saves it and switches this instance to the new profile. While playback is running or paused, you can still save a copy with `Create`. Stop playback to switch profiles.
- **Remove a profile.** In `Select Profile`, select a named profile that is not in use, click `Remove`, and confirm the deletion.

![Save as New Profile dialog with Create and Create and Switch buttons](images/save-as-new-profile.png)

*Copying the current profile with `Save as New Profile`.*

### 8.2 Running Multiple Instances

To use multiple outputs at the same time, run multiple instances of BMD Output. [Open a different profile](#81-selecting-and-creating-profiles) in each instance and select a separate card under `Device`. When output starts, the driver checks whether the selected card is available.

To open a specific profile from a shortcut, append `--profile "Intensity Pro"` to the path to `bmd-output.exe` in the shortcut target. Here, `Intensity Pro` is an example of an existing profile name. The profile must be available when the application starts.

### 8.3 Moving Settings and Playlists

Close all instances and copy the application folder, including `settings.json` and the `profiles` folder. The destination folder must be writable. After the move, check `Device` and the path under [`FFmpeg libraries`](#71-ffmpeg-libraries). Verify that the source files are accessible, especially if their paths are absolute.

A `.bmdplaylist` file created with `Save playlist...` contains the items, their settings, and references to their media files. To move a playlist separately from the application, copy the `.bmdplaylist` file and the associated media files. Relative paths in a saved playlist are resolved from the folder containing the playlist.

## 9. Troubleshooting

### 9.1 Startup and Device Selection

| Symptom or message | What to check |
| --- | --- |
| `Missing app\bmd-output-engine.dll` | Extract the entire application archive. The engine must be at `app\bmd-output-engine.dll` relative to the folder containing `bmd-output.exe`. |
| `Missing FFmpeg libraries` or `Cannot load DLLs` | Check `Folder:` in `File` → `Settings...`. The folder must contain the DLLs and dependencies from [a single FFmpeg 6.1.1 Full Shared x64 build](#11-system-requirements-and-setup). If loading fails, open `Log…` and record the Windows error code if one is shown. |
| Blackmagic device missing from `Device` | Check the connection and verify that Desktop Video Setup recognizes the card. Click `Refresh`. If the card is listed but output will not start, check whether another BMD Output instance or another application is using it. |
| `Mode` is `Not set`, or a `Frame rate/scan:` entry is marked `(unavailable)` | Open `Playlist item settings` and [assign a mode](#52-video--output) supported by the current `Device` and `Connection:`. If the list changed after you switched cards or ports, check `Resolution:` first, then `Frame rate/scan:`. |

### 9.2 Playback and Output

For a quick check of video processing, play `samples/wide_stereo.mp4` with `Virtual output (Preview only)` as described in [1.2 First Playback](#12-first-playback). To check the physical signal, switch to a Blackmagic card. If the picture appears in `Preview` but the connected monitor shows nothing, check the selected output and cable, and verify that the monitor supports the mode. Check audio on the connected equipment.

| Symptom or message | What to check |
| --- | --- |
| The card outputs a picture but no sound | Under [`Audio`](#53-audio--subtitles--audio), check `Track:` and, if `External` is selected, the file path. Check the item volume and the [master volume in the main window](#43-master-volume), then check the audio connection to the receiver. |
| [`Preparing subtitles...`](#subtitle-preparation-and-cache) | The application is extracting the selected subtitles from a container. Wait for preparation to finish or click `Stop` to cancel the playback request. The `Log` shows queue details and any errors. |
| Seeking or stepping to a frame takes time | During playback, `Seeking to ...` means the application is locating the target and starting the decoder. In `Diagnostic preview`, [`Rendering...`](#zoom-and-refresh) means a frame is being prepared. With variable frame rate material or inverse telecine, decoding may have to start at the beginning of the selected segment and proceed frame by frame. |
| `Decoder preroll timed out` or `Playback failed - see Log` | Open [`Log…`](#93-collecting-diagnostic-information) and look at the messages immediately before the error. Try the sample file in the same mode. If only one source fails, check that the file is accessible and verify its tracks and playlist item settings. |
| `No completed-frame callbacks received within the watchdog interval` | The driver did not report a single completed frame within the time allowed. Check that the card is connected and available, then try the sample file again. To test the card independently of the source file, [output a color bar test signal](#c2-sending-a-test-signal). |
| `late` or `dropped` counts increase in the `Log` | The driver is reporting late or dropped frames. Note the output mode, processing settings, and point in playback where the issue occurs. Check whether it recurs with the sample file in the same mode. |

### 9.3 Collecting Diagnostic Information

1. In `File` → `Settings...`, set `Logging detail level:` to `Debug` and click `OK`.
2. Open `Log…`. For a clean log, click `Clear` before reproducing the issue. Select and copy the messages from the start of the item through the error.
3. Click `Details…` for the selected `Device`, then click `Copy`. Record the BMD Output version from `Help` → `About...`, the Desktop Video version, and the Windows version. Include the selected `Connection:`, `Resolution:`, and `Frame rate/scan:`.
4. Describe what you expected, what happened, and the steps that reproduce the problem. If the playback position matters, specify whether the issue occurs when playing from the beginning, after applying `Trim`, or after seeking.

For commands that list devices and modes, see [Appendix C. Command-Line Diagnostics](#appendix-c-command-line-diagnostics).

## Appendix A. Formats and Limits

### A.1 Source Files

A playlist item can be a local file with a video stream or an image. The first two rows below list all video and image extensions in the `Media files` filter. If you do not see the extension you need, select `All files`. Playback depends on whether the installed FFmpeg build supports the file’s container and codecs.

| Input | Formats |
| --- | --- |
| Video | `.mkv`, `.mp4`, `.avi`, `.mov`, `.mpg`, `.mpeg`, `.vob`, `.ts`, `.m2ts` |
| Images | `.png`, `.jpg`, `.jpeg`, `.bmp`, `.tif`, `.tiff`, `.webp`, `.gif`, `.apng` |
| [External audio](#53-audio--subtitles--audio) | Examples include WAV, FLAC, MP3, AAC, and audio tracks in MKV, MP4, or other supported containers. |
| [Subtitles](#54-audio--subtitles--subtitles) | Text-based SRT and ASS/SSA, either standalone or in a container. The secondary layer accepts SRT only. |
| [`Logo`](#logo) | A still PNG with optional transparency. Maximum width and height are 8192 pixels each. The file size limit is 128 MiB. |

### A.2 Output Formats

Video output is SDR in `UYVY 8-bit` format (4:2:2, limited range). Audio output is 16-bit stereo PCM at 48 kHz. For PQ or HLG HDR material, prepare an SDR version in advance. With hardware output, the available modes depend on the device and connection.

`Virtual output (Preview only)` offers the following modes for checking video processing.

| Raster | Modes |
| --- | --- |
| `720 x 486` | `525i59.94 NTSC`, `525p23.976 NTSC`, `525p59.94 NTSC` |
| `720 x 576` | `625i50 PAL`, `625p50 PAL` |
| `1280 x 720` | `720p50`, `720p59.94`, `720p60` |
| `1920 x 1080` | `1080p23.98`, `1080p24`, `1080p25`, `1080p29.97`, `1080p30`, `1080p50`, `1080p59.94`, `1080p60`, `1080i50`, `1080i59.94`, `1080i60` |
| `3840 x 2160` | `2160p23.98`, `2160p24`, `2160p25`, `2160p29.97`, `2160p30` |

### A.3 Playback Limits

- WSS is available in `625i50 PAL`. For `720 x 486`, the active picture area follows the rules in [5.1 Video — Source and Processing](#51-video--source-and-processing).
- Each subtitle track is limited to 64 MiB of text and 1,000,000 events. Embedded fonts are limited to a combined 128 MiB per track.
- Hardware output restarts when switching items, pausing and resuming, or seeking. The connected receiver may briefly lose the signal.

## Appendix B. Keyboard Shortcuts

| Window or focus | Key | Action |
| --- | --- | --- |
| Main window | `Ctrl+O` | `Add files...` opens the file selection dialog. |
| Main window | `Ctrl+S` | `Save playlist...` saves the playlist. |
| Main window | `Ctrl+L` | `Load playlist...` opens a saved playlist. |
| Main window | `F1` | `Help` → `Manual` opens the help supplied with the application. |
| `Playlist` table in focus | `Delete` | Remove the selected rows from the playlist. |
| Dragging `Playlist` rows | `Esc` | Cancel the drag. |
| Seek bar in focus | `←` / `→` | Seek backward or forward five seconds. |
| Either main-window slider in focus | `↓` / `↑` | Lower or raise the master volume by 1 dB. |
| `Preview` | `Esc` | In full-screen mode, return to windowed mode. In windowed mode, close `Preview`. |
| `Diagnostic preview` with the `Zoom:` list closed | `←` / `→` | Step back or forward one frame. |
| `Diagnostic preview` with the `Zoom:` list closed | `↓` / `↑` | Step back or forward ten frames. |
| `Diagnostic preview` with the frame number field in focus | `Enter` | Run `Go to frame`. |
| `Diagnostic preview` or `Log` | `Esc` | Close the window. |

In the main window, use `Tab` or `Shift+Tab` to move focus to a slider. With [`Bob (preview)`](#frame-navigation) enabled, the frame navigation keys step through fields.

## Appendix C. Command-Line Diagnostics

### C.1 Checking Versions, Devices, and Files

Open PowerShell in the folder containing `bmd-output-cli.exe`. The utility uses the engine DLL in `app` and the FFmpeg path from the `Default` profile’s `settings.json`. If no path is set, it uses the `ffmpeg` subfolder.

```powershell
.\bmd-output-cli.exe --version
.\bmd-output-cli.exe devices
.\bmd-output-cli.exe modes --device 0 --all
.\bmd-output-cli.exe inspect --file ".\samples\wide_stereo.mp4"
```

| Command | Result |
| --- | --- |
| `--version` | Reports the BMD Output version, the version of FFmpeg loaded, and the version of the DeckLink SDK interfaces used to build the application. |
| `devices` | Lists the indices and names of Blackmagic devices. For each device, the list shows whether output is available and which ports the driver reports. The Desktop Video version appears at the top. |
| `modes` | Reports support for UYVY modes on the selected device. Add `--all` to include entries marked `NO` or `QUERY-ERROR`. For interlaced modes, the frame rate shown is half the field rate. |
| `inspect` | Reports the video and audio codecs, frame dimensions, and file duration from metadata. |

Replace `0` with the index of your card from `devices`. To check a specific port, add `--connection` to `modes`, for example `--connection component`. The command `.\bmd-output-cli.exe modes --device virtual` lists [the virtual device’s modes](#a2-output-formats) in JSON format.

### C.2 Sending a Test Signal

Stop output in other applications to free the card. In the `modes` listing, find the mode you need and check that it is marked `YES`. Pass its code to `--mode`. Use the case-sensitive four-character code or the hexadecimal identifier from the first column. The following command tests `525i59.94 NTSC` on device `0`.

```powershell
.\bmd-output-cli.exe test --device 0 --mode ntsc --pattern bars --seconds 10
```

The command outputs color bars without audio for 10 seconds over the card’s current connection. The console shows counts of completed, late, and dropped frames. Press `Ctrl+C` to end output early.

To test file processing without a card, use virtual output. Playback runs in real time, with progress shown in the console. In this mode, the CLI runs without a preview window and sends no audio to the computer’s speakers.

```powershell
.\bmd-output-cli.exe play --device virtual --mode Hp25 --file ".\samples\wide_stereo.mp4" --seconds 5
```

### C.3 Collecting a Report

Run `collect-info.cmd` with the index of the card you want to check. The default index is `0`.

```powershell
.\collect-info.cmd 0
```

The script writes `version.txt`, `devices.txt`, and `modes.txt` to the `diagnostics` folder alongside the script. These files contain both command output and errors. The script collects information without starting output or changing the card’s connection. Include the files with the log and the problem description from [9.3 Collecting Diagnostic Information](#93-collecting-diagnostic-information).
