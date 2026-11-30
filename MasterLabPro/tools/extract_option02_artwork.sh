#!/usr/bin/env bash
set -euo pipefail

project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
source_png="$project_root/docs/gui/masterlabpro-approved-02.png"
artwork_dir="$project_root/MasterLabPro/assets/option02"
expected=7fb9c131cff08c2bbbbf9b31bbff8cc26649bdf4cfbb115509f02947fc7c1c35
actual="$(sha256sum "$source_png" | cut -d ' ' -f1)"
if [[ "$expected" != "$actual" ]]; then
    printf 'Unexpected GUI 02 master image hash: %s\n' "$actual" >&2
    exit 1
fi

mkdir -p "$artwork_dir"

# Keep only the rendered rims. Removing the entire interior also removes
# illustrative controls, readouts, type and plot pixels from installed artwork.
rim() {
    local name="$1" crop="$2" interior="$3"
    magick "$source_png" -crop "$crop" +repage -alpha set \
        -region "$interior" -channel RGBA -evaluate set 0 +channel +region \
        -strip -define png:color-type=6 "$artwork_dir/$name.png"
}

rim header 1580x83+1+1 1550x65+15+9
rim rail 258x834+3+99 242x816+8+9
rim analyzer 735x614+266+99 715x596+10+9
rim curtain 735x214+266+716 715x196+10+9
rim module 330x834+1008+99 310x816+10+9
rim meters 237x834+1344+99 217x816+10+9
magick "$source_png" -crop 1586x47+0+945 +repage -strip "$artwork_dir/finish.png"

# Three label-free slices of the empty slot plate. Compose each instance with
# its actual number, module name, power status and selection state in JUCE.
magick "$source_png" -crop 8x55+20+476 +repage \
    \( "$source_png" -crop 56x55+93+476 +repage \) \
    \( "$source_png" -crop 18x55+230+476 +repage \) \
    +append -strip "$artwork_dir/slot-plate.png"
