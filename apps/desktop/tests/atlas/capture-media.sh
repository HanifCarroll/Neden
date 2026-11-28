#!/usr/bin/env bash
# Called from the worktree root with a fresh fixture directory.
set -euo pipefail
media=$1
cp apps/desktop/tests/fixtures/white-smoke.mp4 "$media/Fixture lesson.mp4"
printf 'Not a video.\n' > "$media/Unreadable.mp4"
cat > "$media/Turkish.srt" <<'SRT'
1
00:00:00,000 --> 00:00:02,000
Bu kısa bir deneme.

2
00:00:02,000 --> 00:00:22,000
Ben televizyona dalmışım ya.

3
00:00:22,000 --> 00:00:29,900
Biraz daha kalalım.
SRT
cat > "$media/English.srt" <<'SRT'
1
00:00:00,000 --> 00:00:02,000
This is a short test.

2
00:00:02,000 --> 00:00:22,000
I got absorbed in the TV.

3
00:00:22,000 --> 00:00:29,900
Let's stay a little longer.
SRT
