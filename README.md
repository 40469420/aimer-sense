# Aimer Sense

Automatic highlight capture for OBS Studio on Windows. Aimer Sense watches the gameplay in your OBS Program output and uses Replay Buffer to save highlights locally.

**Experimental launch** · Apex Legends is the first and currently only supported game. The detector expects the English HUD.

[Download the latest release](https://github.com/40469420/aimer-sense/releases/latest) · [Report a problem](https://github.com/40469420/aimer-sense/issues)

## What it captures

- Likely One-Clip, Clean Tracking and Sustained Burst, each with its own toggle
- Fast damage bursts with a fresh personal knock or kill, including cases where another notification covers the banner
- Configurable selectivity, pre-roll, post-roll and fight end delay
- A standalone window or an OBS dock with recent clips and session diagnostics

## Setup
1. Close OBS Studio. Copy aimer-sense.dll to the OBS installation under obs-plugins\64bit. Replace the previous DLL if upgrading.
2. Start OBS. Enable Replay Buffer under Settings > Output and start it from Controls. Allow enough buffer time for the fight and both rolls.
3. Open Tools > Aimer Sense. Choose the active gameplay source and an existing output folder, then enable capture. Choose Dock to attach the panel to OBS or Window to detach it.
4. Keep gameplay centered and visible in the NV12 Program output. Disable capture when spectating or replaying footage.

## Requirements and limitations
Tested on Windows x64 with OBS Studio 33.0.3. Requires Windows English (US) OCR and ffmpeg.exe and ffprobe.exe on PATH. These dependencies are not included. Keep at least 3 GiB free on replay and highlight drives. OBS keeps its original replay files.

Detection runs locally and can miss highlights or misread HUD elements. The experimental Apex Legends profile checks personal knock or elimination evidence and damage before scoring aim. Almost Clips only changes the score cutoff. Use Activity to check detection status. Double-click an entry in Clips to play it or right-click to locate it.


## Updates
Aimer Sense checks the public GitHub repository 40469420/aimer-sense for a newer stable release once after OBS starts. No footage or settings are sent. Disable automatic checks under Activity or use Check for updates in the footer. Automatic prompts wait during OBS recording or streaming. Later dismisses the prompt for this startup. Skip this version suppresses that version until you check manually.

Choose Install update to download the DLL. After verification the plugin replaces its file and keeps the prior DLL as aimer-sense.dll.previous. Restart OBS when convenient. For rollback, close OBS, move the new DLL aside and rename the backup to aimer-sense.dll. If the folder is protected or only a ZIP is available, use the release page to update manually.

<details>
<summary>Preview the update prompt</summary>

![Example of an update notification using a simulated release](docs/update-preview.png)

</details>

## Building and testing

See [Build instructions](BUILD.md) and [Publishing updates](PUBLISHING.md).
