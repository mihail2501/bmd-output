# Third-party notices

Original BMD Output code is licensed under the GNU General Public License,
version 3. See LICENSE for the full text. The notices below apply to the
respective third-party components.

`vendor/decklink/DeckLinkAPI*.idl` and `DeckLinkAPIVersion.h` are Blackmagic Design
SDK interface definitions, published in the OBS Studio repository. Their original
copyright and permissive license notices are preserved in each source file.
The generated `DeckLinkAPI_h.h` and `DeckLinkAPI_i.c` derive from these definitions;
the same Blackmagic license notice applies to those generated files.

See `vendor/decklink/BLACKMAGIC_LICENSE.txt` for the full notice and
`vendor/decklink/provenance.json` for the pinned source revision and hashes.
No OBS implementation source or libobs binary is included or linked.
No VLC source, plugin or binary is included or linked.

The Windows executable was compiled using MinGW-w64 GCC 14 and statically linked
with the GCC runtime, libstdc++ and winpthreads. The GCC runtime components are
covered by their respective licenses and the GCC Runtime Library Exception.
MinGW-w64 winpthreads uses its permissive license. References and the applicable
notices are in `licenses/`.

Blackmagic Desktop Video runtime and drivers are installed separately by the user.

FFmpeg development headers and import libraries are copied unchanged from the
Gyan Windows x64 full shared 6.1.1 package. Runtime DLLs are not redistributed
in this application archive. The publisher identifies that build as GPL v3;
its original license is retained in licenses/FFMPEG_LICENSE.txt and
vendor/ffmpeg/LICENSE. Header copyright notices remain intact.
Exact package identity and SHA256 are in vendor/ffmpeg/provenance.json.
Source information is in vendor/ffmpeg/SOURCE.md and README.txt.
The user supplies a coherent Windows x64 FFmpeg 6.1.1 shared runtime separately.
No FFmpeg executable is needed by this application.

The GUI uses nlohmann/json under the MIT license. See `licenses/NLOHMANN_JSON.txt`.
