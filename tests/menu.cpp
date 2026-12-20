// Exercise the same settings model and song grid as the console.
#include "../menu_options.h"
#include <cassert>
#include <climits>
#include <cstdio>
#include <set>
#include <string>

using namespace menu;

static void navigation() {
    Cursor c;
    assert(!c.inside && !c.back());
    bool visited[ItemCount]{};
    for (int g = 0; g < groupCount; ++g) {
        assert(c.group == g && !c.inside);
        c.enter();
        assert(c.inside && c.count() > 0);
        for (int row = 0; row < c.count(); ++row) {
            assert(c.group == g && c.row == row);
            Item key = c.key();
            assert(key >= 0 && key < ItemCount && !visited[key]);
            visited[key] = true;
            const Spec& s = spec[key];
            assert(s.label && *s.label && s.description && *s.description);
            c.move(-1);
            assert(c.row == (row + c.count() - 1) % c.count());
            c.move(1);
            assert(c.key() == key);
            c.move(1);
        }
        assert(c.row == 0 && c.back() && !c.inside && c.group == g);
        c.move(1);
    }
    for (bool shown : visited) assert(shown);
    assert(c.group == 0);
    c.move(-1);
    assert(c.group == groupCount - 1);
    puts("PASS   every settings group, row, wrap, description and back action");
}

static void adjustments() {
    for (Item key : {Speed, Offset, Volume, Cooldown}) {
        const Spec& s = spec[key];
        assert(step(key, s.low, -1) == s.low && step(key, s.high, 1) == s.high);
        assert(step(key, s.low, 1) == s.low + s.increment);
        assert(step(key, s.high, -1) == s.high - s.increment);
    }
    for (Item key : {AllTaps, Bot, Shuffle}) {
        for (int dir : {-1, 1})
            assert(step(key, 0, dir) == 1 && step(key, 1, dir) == 0);
    }
    assert(step(Window, 0, 1) == 40 && step(Window, 40, -1) == 0);
    assert(step(Tilt, 0, 1) == 140 && step(Tilt, 140, -1) == 0);
    for (Item key : {FretGrace, FollowGrace})
        assert(step(key, -1, 1) == 0 && step(key, 0, -1) == -1);
    assert(step(Difficulty, 3, 1) == 0 && step(Difficulty, 0, -1) == 3);
    puts("PASS   numeric limits, increments, preset/off transitions, cycles and toggles");
}

static void persistence() {
    Options source, loaded;
    assert(source.read("hit_window_ms", 1) && source.get(Window) == 40);
    assert(source.read("tilt_threshold", 139) && source.get(Tilt) == 140);
    source = Options{};
    std::set<std::string> keys;
    for (int i = 0; i < ItemCount; ++i) {
        const Item key = static_cast<Item>(i);
        const Spec& s = spec[i];
        if (!s.ini) continue;
        assert(*s.ini && keys.insert(s.ini).second);
        assert(source.get(key) == s.initial);
        assert(s.low <= s.initial && s.initial <= s.high);
        assert(source.read(s.ini, INT_MIN) && source.get(key) == s.low);
        assert(source.read(s.ini, INT_MAX) && source.get(key) == s.high);
        if (s.initial == s.high) assert(source.read(s.ini, s.low));
    }
    assert(!keys.empty() && !source.read("unknown_option", 7));
    FILE* out = std::tmpfile();
    assert(out);
    source.write(out);
    std::rewind(out);
    char line[256], name[128];
    int value;
    while (std::fgets(line, sizeof(line), out)) {
        assert(std::sscanf(line, "%127[^=]=%d", name, &value) == 2);
        assert(keys.erase(name) == 1 && loaded.read(name, value));
    }
    assert(!std::ferror(out) && keys.empty());
    std::fclose(out);
    for (int i = 0; i < ItemCount; ++i) {
        const Item key = static_cast<Item>(i);
        assert(source.get(key) == loaded.get(key));
    }
    puts("PASS   settings defaults, clamping, unknown keys and INI round trip");
}

static void grid() {
    assert(gridStep(0, 1, 0) == 0 && gridStep(0, -1, 0) == 0);
    for (int count = 1; count <= 256; ++count) {
        for (int i = 0; i < count; ++i) {
            const int down = gridStep(i, 1, count);
            const int up = gridStep(i, -1, count);
            assert(down >= 0 && down < count && up >= 0 && up < count);
            assert(down == (i + 4 < count ? i + 4 : i % 4));
            assert(gridStep(down, -1, count) == i);
            assert(gridStep(up, 1, count) == i);
        }
    }
    puts("PASS   reversible song navigation for 1 to 256 songs including partial rows");
}

int main() {
    navigation();
    adjustments();
    persistence();
    grid();
}
