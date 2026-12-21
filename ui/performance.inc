    static constexpr menu::Item quick[] = {
        menu::Speed, menu::Size, menu::Flames, menu::Timing, menu::Offset,
        menu::Feedback, menu::Volume, menu::Cooldown, menu::Crowd
    };

    void pause(const string& song, const string& artist, int score, int cursor,
               int diff, bool taps, bool bot, const string& section,
               const string& offset, const Display* tune = nullptr, bool video = true) const {
        // An opaque surface independent of font colours and the paused frame.
        box(915, 0, 1005, 944, night, 143);
        box(0, 0, 915, 944, night);
        box(0, 0, 911, 282, panel);
        box(911, 0, 4, 944, accent);
        label(92, 95, tune ? "QUICK SETTINGS" : "PAUSED", tune ? Label : Title, text, 495);
        right(792, 95, comma(score), Body, accent, 197);
        label(94, 191, song, Loud, text, 700);
        label(94, 246, artist, Body, secondary, 700);
        box(92, 282, 700, 2, line);
        const char* rows[] = {"Resume", "Restart song", "Difficulty", "All-taps",
                              "Audio offset", "Practice section", "Autoplay",
                              "Quick settings", "Quit to Quickplay"};
        const string values[] = {"", "", difficulty[diff], taps ? "On" : "Off",
                                 offset, section, bot ? "On" : "Off", "", ""};
        for (int i = 0; i < 9; ++i) {
            const int y = 333 + i * 67;
            const bool active = cursor == i;
            if (active) focus(78, y - 30, 730, 60);
            label(111, y, tune ? menu::spec[quick[i]].label : rows[i], Body,
                  active ? contrast(accent) : text, 335);
            right(782, y, tune ? tune->value[quick[i]] : values[i], Body,
                  active ? contrast(accent) : accent, 335);
        }
        if (tune) {
            foot({{6,"Move"},{0,"Change"},{1,"Back"},{2,"Previous"},{3,"Next"},{5,"Resume"}});
        } else if (cursor == 5 && section == "No sections") {
            if(video)foot({{6,"Move"},{1,"Resume"},{3,"Next video"},{5,"Resume"}});
            else foot({{6,"Move"},{1,"Resume"},{5,"Resume"}});
        } else if (cursor >= 2 && cursor <= 6) {
            const char* action = cursor == 4 ? "Reset" : cursor == 5 ? "Jump" :
                                 cursor == 2 ? "Change" : "Toggle";
            foot({{6,"Move"},{0,action},{1,"Resume"},{2,"Previous"},{3,"Next"},{5,"Resume"}});
        } else {
            if(video)foot({{6,"Move"},{0,"Select"},{1,"Resume"},{3,"Next video"},{5,"Resume"}});
            else foot({{6,"Move"},{0,"Select"},{1,"Resume"},{5,"Resume"}});
        }
    }

    void results(const string& song, const string& artist, int played, int replay,
                 int cursor, const Report& r) const {
        const bool fc = r.eligible && r.hits > 0 && r.misses == 0 && r.over == 0;
        head(fc ? "FULL COMBO" : "RESULTS", difficulty[played]);
        label(88, 235, song, Title, text, 1744);
        label(92, 319, artist, Body, secondary, 1740);

        box(88, 386, 868, 389, panel);
        box(88, 386, 6, 389, accent);
        label(140, 445, "SCORE", Loud, secondary, 750);
        label(132, 549, comma(r.score), Hero, text, 778);
        box(140, 640, 760, 2, line);
        for (int i = 0; i < 7; ++i)
            slash(149 + i * 70, 683, 58, 35, i < r.stars ? gold : line);
        right(898, 701, to_string(r.stars) + " / 7 STARS", Label, gold, 300);

        const int judged = r.hits + r.misses;
        const string metrics[] = {
            judged ? to_string(int(100LL * r.hits / judged)) + "%" : "--",
            comma(r.streak), comma(r.misses), comma(r.over)
        };
        const char* captions[] = {"Accuracy", "Best streak", "Misses", "Overstrums"};
        for (int i = 0; i < 4; ++i) {
            const int x = 1013 + i * 213;
            label(x, 423, captions[i], Small, secondary, 180);
            label(x, 486, metrics[i], Label, i == 0 ? accent : text, 180);
        }
        box(1013, 542, 819, 2, line);
        label(1013, 593, "STRUM TIMING", Loud, text, 370);
        if (r.total > 0) {
            right(1832, 593, comma(r.total) + " strums", Small, secondary, 414);
            const int counts[] = {r.early, r.total - r.early - r.late, r.late};
            const char* bins[] = {" early", " within 15 ms", " late"};
            const Color colors[] = {blue, green, coral};
            int sum = 0, start = 0;
            for (int i = 0; i < 3; ++i) {
                sum += counts[i];
                const int end = int(819LL * sum / r.total);
                if (end > start) box(1013 + start, 632, end - start, 18, colors[i]);
                start = end;
                label(1013 + i * 283, 685, comma(counts[i]) + bins[i], Small, colors[i], 253);
            }
            const string timing = r.median == 0 ? "On time" :
                to_string(r.median < 0 ? -r.median : r.median) + (r.median < 0 ? " ms early" : " ms late");
            label(1013, 746, "Median    " + timing, Body, text, 819);
        } else {
            label(1013, 662, "No manual strums recorded", Body, secondary, 819);
            label(1013, 709, "Only hits that require a strum count here.", Small, secondary, 819);
        }

        const string actions[] = {"Quickplay", "Replay", string("Difficulty    ") + difficulty[replay]};
        for (int i = 0; i < 3; ++i) {
            const int x = 92 + i * 589;
            if (i == cursor) focus(x, 829, 536, 74);
            else slash(x, 829, 536, 74, panel);
            center(x + 268, 866, actions[i], Body, i == cursor ? contrast(accent) : text, 488);
        }
        foot({{6,"Move"},{0,cursor == 2 ? "Next difficulty" : "Select"},{1,"Quickplay"},{3,"Replay"}});
    }
