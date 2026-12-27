#!/usr/bin/env bash
# Generate the README tour from the WineGUI screenshots.
# By: Melroy van den Berg
set -euo pipefail
cd "$(dirname "$0")/../misc"

# Hold the overview longer and briefly preview dark mode in Preferences.
convert -delay 450 screenshots/winegui_screenshot0.png \
        -delay 300 screenshots/winegui_screenshot{1..4}.png \
        -delay 150 screenshots/winegui_screenshot5.png \
        -delay 350 screenshots/winegui_screenshot6.png \
        +dither -colors 256 -layers Optimize -loop 0 winegui_screenshots.gif
