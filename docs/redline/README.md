# Redline

[Watch the 28-second launch film](Redline.mp4) · [Check the measurements](comparison/README.md)

The processor, gauges, animated traces and typography are drawn in Blood using Bloodshot. The dashboard, replay and overlay captures show a simulated workstation. The trace uses all 44 GPU junction readings in [example.ndjson](example.ndjson). The two alert sounds mark entries into the 85 °C warning region. Reproduce the alerts with `bwinfo --replay example.ndjson --tab 5`.

The 76.77% comparison covers the byte lengths of two specific Windows x64 executables. The 4.40× and 77.3% cards describe the same 100-sample Linux VM benchmark of the original 0.0.1 build. It compared monitored refresh with a full device scan. No Windows speed comparison with HWiNFO has been made.

## Sound

OpenAI Sound generated an instrumental score, mechanical effects and a three-note glass motif. The edit places the logo at 1.5 and 25 seconds, the motor acceleration into the 10-second drop and the two alert cues at 16.59 and 18.42 seconds. The stereo master is 48 kHz. [Bloodshot preflight](preflight.json) covers the uncompressed master and all 840 frames. The MP4 carries a 320 kb/s AAC mix.

## Render from source

The scene uses Bloodshot’s own pinned toolchain, independent of the desktop application. Run the following in this directory on Linux with the Bloodshot build dependencies and an FFmpeg build that supports H.264 and AAC. The source has the `.in` suffix to keep it outside the BWinfo package. The soundtrack is extracted from the finished film so that the repository holds a single copy. To use the lossless master, put it in `assets/redline.wav` in the checkout instead of extracting AAC.

```sh
set -eu
work=$(mktemp -d)
git clone https://github.com/anomalyco/bloodshot.git "$work/bloodshot"
git -C "$work/bloodshot" checkout c5612c0df46951f28f5bdbe543177db1345400e1
cp redline.blood.in "$work/bloodshot/src/examples/flagship/redline.blood"
cp assets/*.png "$work/bloodshot/assets/"
ffmpeg -v error -i Redline.mp4 -map 0:a:0 -ar 48000 -ac 2 -t 28 -c:a pcm_s16le "$work/bloodshot/assets/redline.wav"
cd "$work/bloodshot"
./scripts/bloodshot setup
./scripts/bloodshot build redline
export FONTCONFIG_FILE="$PWD/scripts/fonts-linux.conf"
target/redline --lint --shutter-samples 1 --json
target/redline --render rebuilt.mp4 --backend ffmpeg --shutter-samples 1 --crf 16
```
