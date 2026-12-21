    void cover(const Song& song, int x, int y, int w) const {
        if (w <= 0) return;
        if (song.cover && song.size > 0) {
            // Sample the cached square at pixel centres, including its outermost texels.
            const int n = song.size;
            if (n == w) {
                for (int i=0;i<w;i++)
                    std::memcpy(fb+(y+i)*1920+x,song.cover+i*w,w*sizeof(Color));
                return;
            }
            auto sample = [n, w](int i) {
                int u = (i * 2 + 1) * n * 128 / w - 128;
                return u < 0 ? 0 : u >= n * 256 ? n * 256 - 1 : u;
            };
            for (int j = 0; j < w; ++j) {
                const int v = sample(j), row = v >> 8;
                const Color* a = song.cover + row * n;
                const Color* b = row + 1 < n ? a + n : a;
                Color* out = fb + (y + j) * 1920 + x;
                for (int i = 0; i < w; ++i) {
                    const int u = sample(i), p = u >> 8, q = p + 1 < n ? p + 1 : p;
                    out[i] = mix(mix(a[p], a[q], u & 255), mix(b[p], b[q], u & 255), v & 255);
                }
            }
            return;
        }

        unsigned hash = 2166136261u;
        for (unsigned char c : song.artist) hash = (hash ^ c) * 16777619u;
        for (unsigned char c : song.name) hash = (hash ^ c) * 16777619u;
        const Color vinyl = mix(night, ink, 108);
        const Color dye = buttons[hash % 5];
        const Color sleeve = mix(night, dye, 82);
        const Color stripe = mix(dye, buttons[(hash % 5 + 2) % 5], 100);
        box(x, y, w, w, sleeve);
        for (int j = 0; j < w; ++j) {
            float start = x + (w-j-.5f)*.375f;
            span(start,start+w/12.f,y+j,dye);
            span(start+w/10.f,start+w/10.f+w/37.f,y+j,stripe);
            span(start+w*.4f,start+w*.6f,y+j,stripe);
        }
        const int cx = x + w / 2, cy = y + w / 2, r = w * 43 / 100;
        disc(cx + w / 45, cy + w / 37, r, r, night, 138);
        disc(cx, cy, r, r, vinyl);
        for (int i = 0; i < 8; ++i) {
            int radius = r * (94 - i * 8) / 100;
            disc(cx, cy, radius, radius, mix(vinyl, text, i % 3 ? 18 : 31));
            disc(cx, cy, radius - 1, radius - 1, vinyl);
        }
        disc(cx, cy, r / 3, r / 3, dye);
        disc(cx, cy, r / 12, r / 12, vinyl);
        disc(cx, cy, r / 26, r / 26, text);
    }

    void library(const Library& b) const {
        string count = to_string(b.total ? b.index + 1 : 0) + " / " + to_string(b.total);
        if (b.marked) count += "     " + to_string(b.marked) + " marked";
        head("QUICKPLAY", count + "     " + sorting[b.sort]);
        if (!b.total) {
            cover(b.pick, 275, 318, 390);
            label(748, 383, "ADD YOUR FIRST SONG", Title, text, 1020);
            label(750, 503, "Copy song folders or .sng files to /data/GH/.", Loud, text, 1010);
            label(750, 578, "Press yellow to rescan, or open a song store from Home.", Body, secondary, 1010);
            foot({{1,"Home"},{2,"Rescan"}}, "");
            return;
        }

        if (b.grid) {
            for (int i = 0; i < 12 && b.first + i < b.total; ++i) {
                const Song& s = b.list[i];
                const int x = 90 + 302 * (i % 4), y = 190 + 222 * (i / 4);
                const bool selected = b.index == b.first + i;
                const Color fg = selected ? contrast(accent) : text;
                const Color sub = selected ? mix(fg, accent, 46) : secondary;
                box(x, y, 284, 209, selected ? accent : panel);
                cover(s, x + 14, y + 12, 126);
                right(x + 267, y + 33, s.length.empty() ? "--:--" : s.length, Body, fg, 109);
                if (s.fc) right(x + 267, y + 74, "FC", Small, selected ? fg : gold, 109);
                if (s.marked) {
                    box(x + 156, y + 103, 114, 34, blue);
                    center(x + 213, y + 120, "MARKED", Small, contrast(blue), 108);
                }
                label(x + 14, y + 163, s.name, Small, fg, 256);
                label(x + 14, y + 189, s.artist, Small, sub, 256);
            }
        } else {
            label(109, 208, "TITLE", Small, secondary, 487);
            label(649, 208, "ARTIST", Small, secondary, 368);
            right(1240, 208, "LENGTH", Small, secondary, 152);
            for (int i = 0; i < 8 && b.first + i < b.total; ++i) {
                const Song& s = b.list[i];
                const int y = 277 + i * 74;
                const bool selected = b.index == b.first + i;
                if (selected) focus(82, y - 33, 1180, 66);
                else box(90, y - 33, 1170, 66, panel);
                const Color fg = selected ? contrast(accent) : text;
                const Color sub = selected ? fg : secondary;
                label(109, y, s.name, Body, fg, 510);
                label(649, y, s.artist, Body, sub, 356);
                if (s.marked) right(1118, y, "MARKED", Small, selected ? fg : blue, 103);
                right(1240, y, s.length.empty() ? "--:--" : s.length, Body, fg, 107);
            }
        }

        box(1319, 190, 512, 654, panel);
        cover(b.pick, 1399, 214, 352);
        center(1575, 623, b.pick.name, Loud, text, 466);
        center(1575, 679, b.pick.artist, Body, secondary, 462);
        box(1351, 729, 448, 2, line);
        label(1351, 787, "BEST SCORE", Small, secondary, 147);
        if (b.pick.fc) center(1541, 787, "FC", Body, gold, 53);
        right(1799, 787, comma(b.pick.score), Label, b.pick.fc ? gold : text, 220);

        for (int i = 0; i < 28; ++i) {
            const int x = 104 + i * 63;
            const bool here = b.group == i;
            const string key(1, i == 0 ? '#' : i == 27 ? '?' : char('A' + i - 1));
            if (here) slash(x - 26, 863, 52, 52, accent, 8);
            const Color fg = here ? contrast(accent) : b.buckets[i] ? text : mix(night, secondary, 111);
            center(x, 889, key, Body, fg, 46);
        }
        if (b.jump) foot({{0,"Select"},{1,"Back"}}, "Strum to jump by artist");
        else foot({{0,"Play"},{1,"Home"},{2,"Rescan"},{3,"Mark"},{5,"Song options"},{7,"Sort"}},
                  "Left edge for A-Z");
    }
