#!/usr/bin/env bash
# Convert just the video. Keep the original and any existing chart audio.
set -eu
if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
    echo "Usage: $0 SOURCE [song_directory/video_1080p.mp4]" >&2
    exit 2
fi
# Never enlarge a small original. Pad non-16:9 sources to the display ratio.
# One reference, short keyframe intervals, no B frames or CABAC for PS4 CPU decoding.
ffmpeg -hide_banner -loglevel error -n -i "$1" -map 0:v:0 -an -sn -dn \
  -vf "fps=30,scale=w='min(1920,iw)':h='min(1080,ih)':force_original_aspect_ratio=decrease:force_divisible_by=2:flags=lanczos:out_color_matrix=bt709:out_range=tv,pad=ceil(max(iw\\,ih*16/9)/4)*4:ceil(max(ih\\,iw*9/16)/4)*4:(ow-iw)/2:(oh-ih)/2,setsar=1" \
  -c:v libx264 -preset veryfast -pix_fmt yuv420p -profile:v high -level:v 4.1 \
  -crf 17 -refs 1 -bf 0 -g 30 -coder vlc -x264-params weightp=0 -threads 5 \
  -maxrate 16M -bufsize 24M -colorspace bt709 -color_range tv -movflags +faststart \
  "${2:-video_1080p.mp4}"
