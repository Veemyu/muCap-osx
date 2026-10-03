# Constant frame rate policy and timing research

## Requirement

**All recordings and exports are CFR. No VFR mode is supported.**
Native and Auto mean a fixed rational rate discovered from the selected display,
not a varying per-frame rate. Explicit integer FPS, e.g.60, means a constant
60/1 output grid. Auto currently selects the native fixed rate; it does not
silently round the display to an integer.

The prototype records the main display. Per-display selection and external-
display qualification are still future work; native timing must be discovered
for the actual selected display, not reused from the internal panel.

## Three different clocks/rates

1. The display's physical refresh rate controls which images can be presented.
2. Capture cadence controls acquisition. It is at most the display's native
   fixed rate, and at most the requested output rate.
3. The output cadence controls CFR PTS, frame durations and encoder timing.
   It may differ from the display/capture cadence.

On the tested Mac, CoreVideo reports119000000/1987200, reduced to74375/1242,
or **59.883252818 Hz**, even though the mode is normally called60 Hz.
That measurement does not authorize changing the display's timing.

### Native/Auto

Capture and output use74375/1242 on this panel. One output frame occupies
1242/74375 seconds. This is constant, not VFR, and avoids systematic rate-
conversion repeats when capture keeps up.

### Integer60

Capture remains native while output uses60/1. Images are placed on the fixed
output timeline; previous content can be held when no new source image belongs
to a slot. The rate difference alone requires approximately one repeated image
every1/(60-59.883252818), or8.57 seconds. Endpoint rounding changes the exact
count in short clips.

The prototype retains a previous image in bounded storage and reports
`cfr_repeated_frames`, `cfr_cadence_skips`, acquisition count, deadline skips and
queue/age loss separately. A CFR file having3600 frames does **not** prove
3600 successful independent acquisitions.

Native input timestamps are mapped first to their fixed capture grid, then
to the output grid. Actual monotonic capture times remain available for latency
and overload checks. This avoids allowing ordinary scheduler jitter to change
the output's timebase or spuriously discard an input at a conversion boundary.

## OBS source findings

The inspected OBS source uses rational `fps_num`/`fps_den` output settings.
`video_output_open` calculates a fixed frame time from those values.
`video_output_cur_frame` advances timestamps by that fixed interval and can
output cached content more than once through the frame's `count`. When the
cache is exhausted, `video_output_lock_frame` increments counts/skipped
statistics instead of speeding up the media.

OBS' graphics pipeline also stages an older GPU texture while rendering a newer
one. This is useful prior art for overlapped readback, not a promise that every
OpenGL driver behaves asynchronously.

These findings support CFR output on an independent output clock with explicit
cadence accounting. They do **not** justify calling duplicated content a new
capture frame or suppressing lag statistics. No OBS source is bundled here.

- [OBS video-io.c: fixed cadence, cached counts, skipped statistics](https://github.com/obsproject/obs-studio/blob/master/libobs/media-io/video-io.c)
- [OBS obs-video.c: rendering/staging previous textures and graphics timing](https://github.com/obsproject/obs-studio/blob/master/libobs/obs-video.c)
- [Apple texture guide: readback, synchronization and double buffering](https://developer.apple.com/library/archive/documentation/GraphicsImaging/Conceptual/OpenGL-MacProgGuide/opengl_texturedata/opengl_texturedata.html)

## Audio synchronization

Retiming by changing playback speed is not the same as CFR resampling.
Reinterpreting59.883252818 as60 speeds video up by about0.195%, approximately
1.17 seconds over ten minutes. Keeping audio unchanged would create drift.

The chosen policy preserves real duration on a shared monotonic epoch and changes
which image occupies an output slot, not the speed of the recording. Future
CoreAudio timestamps/sample counts must be mapped to that epoch; independent
device-clock drift will still need measured resampling/correction. CFR alone
does not solve audio-device drift.

Audio capture and A/V qualification are **not implemented/claimed** yet.
The export script always outputs CFR and keeps the input timeline; it does not
perform a video-only speed reinterpretation. Audio, if present, is converted
normally to AAC without deliberate speed changes.

## SwitchResX and external displays

Forcing an exact60.000-Hz mode is not required for correct CFR60 files.
Whether this internal panel/driver accepts a custom timing is not verified.
No SwitchResX installation, custom mode, EDID override or display change has
been performed. The vendor's current FAQ site returned only an application shell
to the documentation fetch, so no unverified hardware-support claim is made.

Any future timing experiment needs explicit approval, compatible vendor/Apple
documentation, a known revert path and confirmation of the resulting rate from
CoreVideo, not merely a rounded UI label. An external display may expose60,
60000/1001 or another rate; query it independently.

## Current evidence and limits

- Native CFR,1680x1050,H.264:3600 acquired/encoded over roughly one minute,
  zero pipeline drops/repeats and3600 consecutive decoded visible scene IDs.
- Integer60 CFR,30 seconds:1797 native acquisitions, zero capture/queue/age
  loss,1800 output frames, four explicitly counted cadence repeats, and a
  moving scene whose decoded IDs show four repeats but no unobserved IDs.
- An earlier integer one-minute run also exposed missed updates in the test
  scene itself; this is not relabeled as a perfect image-content result.

The result qualifies the controlled Quartz/Cocoa animation on this target.
It does not qualify every exclusive-fullscreen game, GPU switch, external
display or audio device. See `target-results.md` for the implementation history.
