// Five-fret scoring for the PS4 Riffmaster build.
#pragma once
#include "miss_audio.h"
#include "encore.h"
#include <vector>
#include <string>
#include <cmath>
#include <algorithm>

struct Note {
    double time = 0.0;
    int mask = 0;         // bits 0..4 = Green..Orange, bit 5 = Open Note
    double sustain = 0.0;
    bool isHopo = false;
    bool isStarPower = false;
    int spPhraseId = 0;
    bool hit = false;
    bool missed = false;
    bool sustainActive = false;
    bool isTap = false;
};

struct Section {
    double time = 0.0;
    std::string name;
};

struct LyricWord {
    double time = 0.0;
    std::string text;
};

struct LyricLine {
    double time = 0.0;
    double endTime = 0.0;
    std::string text;
    std::vector<LyricWord> words;
};

struct BeatSegment {
    double time, beat, bpm; // absolute seconds and quarter notes at this tempo change
};
struct Chart {
    std::vector<BeatSegment> tempos;
    std::vector<Note> notes;
    std::vector<Section> sections;
    std::vector<LyricLine> lyrics;
    double bpm = 120.0;
    double duration = 180.0;
    int baseScore = 10000;
    std::string title = "Unknown Track";
    std::string artist = "Unknown Artist";
    std::string charter = "";
};

// Only actual strokes on required strum notes measure the player's timing.
// HOPOs can auto-hit at the window edge. A buffered stroke keeps its original
// timestamp even when the last fret arrives several milliseconds later.
struct StrumTiming {
    static constexpr int range = 150;
    int bins[2 * range + 1]{};
    int count = 0, early = 0, late = 0;
    void record(const Note& n, double stroke, bool allTaps) {
        if (n.isHopo || n.isTap || allTaps) return;
        int ms = std::clamp(int(std::round(1000 * (stroke - n.time))), -range, range);
        ++bins[ms + range];
        ++count;
        if (ms < -15) ++early;
        if (ms > 15) ++late;
    }
    int median() const {
        if (!count) return 0;
        int seen = 0, low = -range;
        for (int i = 0; i <= 2 * range; ++i) {
            seen += bins[i];
            if (seen < (count + 1) / 2) continue;
            if (seen > count / 2) return i - range;
            low = i - range;
            while (++i <= 2 * range && !bins[i]) {}
            return (low + i - range) / 2;
        }
        return 0;
    }
};

struct Game {
    Chart* ch = nullptr;
    size_t first = 0;
    int score = 0;
    int combo = 0;
    int maxCombo = 0;
    int notesHit = 0;
    int misses = 0;
    int overstrums = 0;
    int rockMeter = 70;
    miss::Gate feedback;
    StrumTiming timing;
    encore::Performance performance;

    // Star Power / Overdrive state (Clone Hero / YARG exact 0..100% bar with active recharge)
    double starPower = 0.0;       // 0.0 .. 100.0
    bool spActive = false;
    double spEndTime = 0.0;
    double sustainScoreCarry = 0.0;
    double lastSpPhraseAwardTime = -10.0;

    // Per-lane hit flame timers (lanes 0..4) & overstrum flash timer
    double laneFlameTime[5] = {-10.0, -10.0, -10.0, -10.0, -10.0};
    double lastHitTime = -10.0;
    double lastOverstrumTime = -10.0;
    int lastHitMask = 0;
    double lastUpdateTime = 0.0;

    // Timing is independent of both calibration and visual scroll speed.
    struct Pending { int index = -1; double until = 0, stroke = 0; bool allTaps = false; } pending;
    double fretGrace = .032, followGrace = .045, coveredUntil = -10;
    int previousHeld = 0, normalHeld = 0, soloHeld = 0;
    double soloGrace = .035, lastSolo = -10;
    bool articulated = false;
    static double windowFor(int diff, int profile) {
        constexpr int base[] = {85,78,74,70};
        constexpr int extra[] = {0,10,20};
        return .001 * (base[std::clamp(diff,0,3)] + extra[std::clamp(profile,0,2)]);
    }
    void clearInput() {
        pending = {};
        coveredUntil = -10;
        previousHeld = normalHeld = soloHeld = 0;
        lastSolo = -10;
        articulated = false;
    }
    double hitWindow = 0.070;
    double missWindow = 0.070;
    int difficulty = 1; // 0=Easy, 1=Medium, 2=Hard, 3=Expert

    bool presetFollow = true;
    void setTiming(int diff, int profile, int windowMs = 0, int fretGraceMs = -1, int followGraceMs = -1) {
        constexpr int fret[] = {20, 32, 40}, follow[] = {30, 45, 55};
        difficulty = std::clamp(diff, 0, 3);
        profile = std::clamp(profile, 0, 2);
        hitWindow = missWindow = windowMs == 0 ? windowFor(difficulty, profile)
                                                : .001 * std::clamp(windowMs, 40, 150);
        fretGrace = .001 * (fretGraceMs == -1 ? fret[profile] : std::clamp(fretGraceMs, 0, 100));
        presetFollow = followGraceMs == -1;
        followGrace = .001 * (presetFollow ? follow[profile] : std::clamp(followGraceMs, 0, 100));
        // Discard assistance from previous settings without changing the score or held frets.
        pending = {};
        coveredUntil = -10;
    }

    void reset(Chart* chartPtr, int diff, int profile = 1) {
        ch = chartPtr;
        performance = {};
        first = 0;
        score = 0;
        combo = 0;
        maxCombo = 0;
        notesHit = 0;
        misses = 0;
        overstrums = 0;
        rockMeter = 70;
        timing = {};
        feedback.clear();
        starPower = 0.0;
        spActive = false;
        spEndTime = 0.0;
        sustainScoreCarry = 0.0;
        lastSpPhraseAwardTime = -10.0;
        for (int i = 0; i < 5; i++) laneFlameTime[i] = -10.0;
        lastHitTime = -10.0;
        lastOverstrumTime = -10.0;
        lastHitMask = 0;
        lastUpdateTime = 0.0;
        clearInput();
        setTiming(diff, profile);

        if (ch) {
            double maxEnd = 10.0;
            int totalPts = 0;
            for (auto& n : ch->notes) {
                n.hit = false;
                n.missed = false;
                n.sustainActive = false;
                double endT = n.time + n.sustain;
                if (endT > maxEnd) maxEnd = endT;
                int gems = 0;
                for (int l = 0; l < 5; l++) if (n.mask & (1 << l)) gems++;
                if (n.mask & 32) gems = 1;
                totalPts += 50 * std::max(1, gems) + (int)(n.sustain * 25.0 * std::max(1, gems));
            }
            ch->duration = maxEnd;
            ch->baseScore = std::max(500, totalPts);
        }
    }

    void seekTo(double targetTime, bool skipRest=false) {
        performance.seek(skipRest);
        if (!ch) return;
        first = 0;
        combo = 0;
        feedback.clear();
        sustainScoreCarry = 0.0;
        clearInput();
        lastHitTime = lastOverstrumTime = -10;
        for (auto& flame : laneFlameTime) flame = -10;
        lastUpdateTime = targetTime;
        for (size_t i = 0; i < ch->notes.size(); i++) {
            if (targetTime - ch->notes[i].time > missWindow + 1e-8) {
                ch->notes[i].hit = true;
                ch->notes[i].missed = false;
                ch->notes[i].sustainActive = false;
                first = i + 1;
            } else {
                ch->notes[i].hit = false;
                ch->notes[i].missed = false;
                ch->notes[i].sustainActive = false;
            }
        }
    }

    // Clone Hero / YARG Full Combo (FC) state: true as long as 0 misses and 0 overstrums
    bool isFullCombo() const {
        return (misses == 0 && overstrums == 0);
    }

    bool earnedFC() const {
        return ch && !ch->notes.empty() && size_t(notesHit)==ch->notes.size() &&
               isFullCombo() && performance.eligible && !performance.autoPlayed;
    }

    // Clone Hero / YARG Base Multiplier: 1x (0-9), 2x (10-19), 3x (20-29), 4x (30+)
    int baseMultiplier() const {
        if (combo >= 30) return 4;
        if (combo >= 20) return 3;
        if (combo >= 10) return 2;
        return 1;
    }

    int multiplier() const {
        return baseMultiplier();
    }

    // Clone Hero / YARG 0..10 sub-multiplier progress pips (10 when at max 4x)
    int multiplierPips() const {
        if (combo >= 30) return 10;
        return combo % 10;
    }

    int activeMultiplier() const {
        return baseMultiplier() * (spActive ? 2 : 1);
    }

    int mult() const {
        return activeMultiplier();
    }

    // Clone Hero Star Rating (0 to 7 stars + fractional progress 0.0..1.0 to next star)
    int getStarRating(double* outProgress = nullptr) const {
        if (!ch || ch->baseScore <= 0) {
            if (outProgress) *outProgress = 0.0;
            return 0;
        }
        // Authentic Clone Hero / Rock Band average multiplier thresholds for 1..7 stars
        const double multThresholds[8] = {0.0, 0.20, 0.55, 1.00, 1.60, 2.20, 2.80, 3.60};
        double avgMult = (double)score / (double)ch->baseScore;
        int stars = 0;
        for (int s = 1; s <= 7; s++) {
            if (avgMult >= multThresholds[s]) stars = s;
            else {
                if (outProgress) {
                    double span = multThresholds[s] - multThresholds[s - 1];
                    *outProgress = (span > 0.0) ? std::clamp((avgMult - multThresholds[s - 1]) / span, 0.0, 1.0) : 0.0;
                }
                return stars;
            }
        }
        if (outProgress) *outProgress = 1.0;
        return 7;
    }

    void activateStarPower(double now) {
        if (!spActive && starPower >= 50.0) {
            spActive = true;
            double bpm = (ch && ch->bpm > 20.0) ? ch->bpm : 120.0;
            double fullDrainSec = 32.0 * (60.0 / bpm); // 8 measures (32 beats)
            spEndTime = now + (starPower / 100.0) * fullDrainSec;
        }
    }

    static bool matchesFrets(int noteMask, int held, int justPressed, bool isTapEvent, int difficulty) {
        int noteLanes = noteMask & 0x1F;
        bool isOpen = (noteMask & 32) != 0;
        if (isOpen) {
            return (held & 0x1F) == 0;
        }
        bool isSingle = (noteLanes & (noteLanes - 1)) == 0;
        if (isSingle) {
            int lane = 0;
            for (int l = 0; l < 5; l++) if (noteLanes & (1 << l)) lane = l;
            int higherMask = ~((1 << (lane + 1)) - 1) & 0x1F;
            if (isTapEvent) {
                bool laneActive = ((justPressed & (1 << lane)) != 0) || ((held & (1 << lane)) != 0);
                return laneActive && ((held & higherMask) == 0);
            } else {
                // Clone Hero single-note anchoring: lower frets can be held, higher frets cannot
                if (difficulty == 0) return (held & (1 << lane)) != 0;
                return ((held & (1 << lane)) != 0) && ((held & higherMask) == 0);
            }
        } else {
            // Chord: STRICT EXACT FRET MATCH REQUIRED across all difficulties and modes!
            // If the chord is Green + Yellow, ONLY Green and Yellow can be held.
            // Absolutely no extra frets (lower, between, or higher) allowed!
            if ((held & 0x1F) != noteLanes) return false;
            if (isTapEvent && justPressed != 0) {
                // In Tap Mode, at least one of the chord's frets must be newly tapped
                return (justPressed & noteLanes) != 0;
            }
            return true;
        }
    }

    // O(1) localized check if this note completes a Star Power phrase (supports active SP overlap/recharge!)
    void registerHit(Note& n, size_t noteIdx, double t) {
        pending = {};
        coveredUntil = -10;
        articulated = false;
        n.hit = true;
        n.sustainActive = (n.sustain > 0.05);
        notesHit++;
        combo++;
        if (combo > maxCombo) maxCombo = combo;
        feedback.hit();

        int mult = activeMultiplier();
        int chordCount = 0;
        for (int l = 0; l < 5; l++) {
            if (n.mask & (1 << l)) {
                chordCount++;
                laneFlameTime[l] = t;
            }
        }
        if (n.mask & 32) {
            chordCount = 1;
            for (int l = 0; l < 5; l++) laneFlameTime[l] = t;
        }

        const int points = 50 * std::max(1, chordCount) * mult;
        score += points;
        performance.strike(t,n.mask,points,mult);
        rockMeter = std::min(100, rockMeter + 2);
        lastHitTime = t;
        lastHitMask = n.mask;

        if (n.isStarPower && n.spPhraseId > 0 && ch) {
            int pid = n.spPhraseId;
            bool moreInPhrase = false;
            size_t limit = std::min(ch->notes.size(), noteIdx + 64);
            for (size_t k = noteIdx + 1; k < limit; k++) {
                const Note& other = ch->notes[k];
                if (other.spPhraseId == pid && !other.hit && !other.missed) {
                    moreInPhrase = true;
                    break;
                }
                if (other.spPhraseId > pid) break;
            }
            if (!moreInPhrase) {
                size_t backStart = (noteIdx > 64) ? (noteIdx - 64) : 0;
                for (size_t k = backStart; k < noteIdx; k++) {
                    const Note& other = ch->notes[k];
                    if (other.spPhraseId == pid && !other.hit && !other.missed) {
                        moreInPhrase = true;
                        break;
                    }
                }
            }
            if (!moreInPhrase) {
                // Clone Hero / YARG: Completing an SP phrase awards +25% SP even if SP is currently active!
                starPower = std::min(100.0, starPower + 25.0);
                lastSpPhraseAwardTime = t;
                if (spActive) {
                    double bpm = (ch && ch->bpm > 20.0) ? ch->bpm : 120.0;
                    double fullDrainSec = 32.0 * (60.0 / bpm);
                    spEndTime = t + (starPower / 100.0) * fullDrainSec;
                }
            }
        }
    }

    // O(1) localized Star Power phrase cancellation on miss
    void cancelStarPowerPhrase(size_t noteIdx, int phraseId) {
        if (!ch || phraseId <= 0) return;
        size_t startIdx = (noteIdx > 64) ? (noteIdx - 64) : 0;
        size_t endIdx = std::min(ch->notes.size(), noteIdx + 64);
        for (size_t k = startIdx; k < endIdx; k++) {
            if (ch->notes[k].spPhraseId == phraseId) {
                ch->notes[k].isStarPower = false;
            }
        }
    }

    void overstrum(double t) {
        combo = 0;
        overstrums++;
        feedback.error(t);
        rockMeter = std::max(0, rockMeter - 2);
        lastOverstrumTime = t;
        coveredUntil = -10;
    }

    // Settle a strum against the original target only. A second physical
    // stroke is a new event, never another attempt at the same buffered hit.
    bool strumMatches(int mask, int held) const {
        if (matchesFrets(mask, held, 0, false, difficulty)) return true;
        if (!soloGrace || !soloHeld || !normalHeld || (mask & 32)) return false;
        return matchesFrets(mask, soloHeld, 0, false, difficulty) ||
               matchesFrets(mask, normalHeld, 0, false, difficulty);
    }

    bool settle(double t, int held, bool newStroke) {
        if (pending.index < 0) return false;
        const int idx = pending.index;
        Note& n = ch->notes[idx];
        if (newStroke || t > pending.until + 1e-8) {
            const double expired = pending.until;
            pending = {};
            overstrum(std::min(t, expired));
            return false;
        }
        if (strumMatches(n.mask, held)) {
            timing.record(n, pending.stroke, pending.allTaps);
            registerHit(n, idx, t);
        }
        return true;
    }

    void judge(double t, int held, bool stroke, bool allTaps, int normal = -1, int solo = 0) {
        if (!ch) return;
        held &= 31;
        // Keep both edges, even when the same colour is still held on the other row.
        if (normal < 0) normal = held;
        int soloDown = solo & ~soloHeld;
        int normalDown = normal & ~normalHeld;
        if (soloDown) lastSolo = t;
        normalHeld = normal;
        soloHeld = solo;
        if (held != previousHeld || (normalDown & solo)) articulated = true;
        previousHeld = held;
        if (settle(t, held, stroke)) return;

        // Front-to-back order prevents a transition from collecting later
        // notes while an earlier strum is still unresolved.
        int target = -1;
        for (size_t i = first; i < ch->notes.size(); ++i) {
            Note& n = ch->notes[i];
            if (n.hit || n.missed) continue;
            // A fresh matching solo edge can play a strum gem. An unrelated
            // row cannot supply a missing chord finger or fake an open note.
            bool soloMatch = soloGrace > 0 && (soloDown & n.mask) &&
                (matchesFrets(n.mask, solo, soloDown, true, difficulty) ||
                 matchesFrets(n.mask, held, soloDown, true, difficulty));
            if (n.time > t + hitWindow + (soloMatch ? soloGrace : 0) + 1e-8) break;
            // Expire earlier notes before processing the next input, even if
            // both were queued during a slow frame. A miss breaks a HOPO chain.
            if (t >= 0 && t - n.time > missWindow + 1e-8 &&
                !(soloMatch && t - n.time <= missWindow + soloGrace + 1e-8)) {
                // Keep the late edge open during a solo run only. Never let
                // this block a real strum aimed at the next note.
                if (!stroke && !soloDown && !(n.mask & 32) && t-lastSolo < 1.0 &&
                    t-n.time <= missWindow + soloGrace + 1e-8) return;
                n.missed = true;
                combo = 0;
                misses++;
                feedback.error(t);
                coveredUntil = -10;
                rockMeter = std::max(0, rockMeter - 3);
                if (n.isStarPower) cancelStarPowerPhrase(i, n.spPhraseId);
                continue;
            }
            if (soloMatch && (!stroke || std::abs(t-n.time) > hitWindow)) {
                registerHit(n, i, t);
                // A near-simultaneous strum and tap count as one gesture.
                if (!stroke && followGrace > 0) coveredUntil = t + followGrace;
                return;
            }
            if (t - n.time <= missWindow + 1e-8) target = static_cast<int>(i);
            break;
        }
        if (target >= 0) {
            Note& n = ch->notes[target];
            if (matchesFrets(n.mask, held, 0, false, difficulty) ||
                (stroke && strumMatches(n.mask, held)) ||
                (soloGrace && solo && (normalDown & n.mask) &&
                 matchesFrets(n.mask, normal, normalDown, true, difficulty))) {
                if (stroke) {
                    timing.record(n, t, allTaps);
                    registerHit(n, target, t);
                    return;
                }
                const bool canLegato = n.isTap || allTaps || (n.isHopo && combo > 0);
                // Holding a repeated note never farms a trill. Pull-offs,
                // including releases to an open string, are real transitions.
                if (canLegato && articulated) {
                    registerHit(n, target, t);
                    // Presets accept an on-beat strum after pre-fretting.
                    // A manual interval counts strictly from the hit.
                    if (followGrace > 0)
                        coveredUntil = presetFollow ? std::max(t + followGrace, n.time + .012)
                                                   : t + followGrace;
                }
                return;
            }
        }
        if (!stroke) return;
        // A strum immediately following a legato hit can finish that gesture
        // once. A valid next note always takes precedence, even in fast runs.
        if (t <= coveredUntil + 1e-8 && strumMatches(lastHitMask, held)) {
            coveredUntil = -10;
            return;
        }
        if (target >= 0 && fretGrace > 0) pending = {target, t + fretGrace, t, allTaps};
        else overstrum(t);
    }

    void strum(double t, int held, int /*justPressed*/ = 0, bool isTapEvent = false) {
        judge(t, held, !isTapEvent, isTapEvent);
    }

    void update(double now, int held = 0, bool tapMode = false, float whammyAmt = 0.0f) {
        if (!ch) return;
        if (held == previousHeld) judge(now, held, false, tapMode, normalHeld, soloHeld);
        else judge(now, held, false, tapMode);
        // Skip sustain scoring and meter drain during the lead-in.
        if (now < -0.05) {
            lastUpdateTime = now;
            return;
        }
        double dt = (lastUpdateTime > 0.0 && now > lastUpdateTime) ? (now - lastUpdateTime) : 0.0;
        lastUpdateTime = now;

        // Clone Hero / YARG Beat-Synchronized Star Power Drain (8 measures = 32 beats)
        if (spActive) {
            double bpm = (ch->bpm > 20.0) ? ch->bpm : 120.0;
            double fullDrainSec = 32.0 * (60.0 / bpm);
            double drainPerSec = 100.0 / std::max(4.0, fullDrainSec);
            starPower -= dt * drainPerSec;
            if (starPower <= 0.0) {
                starPower = 0.0;
                spActive = false;
            } else {
                spEndTime = now + (starPower / 100.0) * fullDrainSec;
            }
        }

        const size_t totalNotes = ch->notes.size();

        // At Easy 75%, a missed gem needs up to .83s to clear the bottom.
        // Keep it drawable until its trailing edge is offscreen.
        while (first < totalNotes) {
            const Note& fn = ch->notes[first];
            if ((fn.hit || fn.missed) && !fn.sustainActive && (now - (fn.time + fn.sustain)) > (fn.missed ? .85 : .28)) {
                first++;
            } else {
                break;
            }
        }

        // Only iterate over notes near the strikeline — break immediately once n.time > now + 0.15!
        for (size_t i = first; i < totalNotes; i++) {
            Note& n = ch->notes[i];
            double diff = n.time - now;

            if (diff > 0.15) break;

            // Sustain tail scoring & early-release handling (releasing sustain early does NOT break combo!)
            if (n.hit && n.sustainActive) {
                if (now < n.time) continue;
                if (now <= n.time + n.sustain) {
                    int noteLanes = n.mask & 0x1F;
                    bool stillHeld = (n.mask & 32) ? (held == 0) : ((held & noteLanes) == noteLanes);
                    if (stillHeld) {
                        int gems = 0;
                        for (int l = 0; l < 5; l++) if (noteLanes & (1 << l)) gems++;
                        if (n.mask & 32) gems = 1;
                        double bpm = (ch->bpm > 20.0) ? ch->bpm : 120.0;
                        double ptsPerSec = 25.0 * (bpm / 120.0) * std::max(1, gems) * activeMultiplier();
                        const double heldSec = std::min(dt, now - std::max(n.time, 0.0));
                        sustainScoreCarry += heldSec * ptsPerSec;
                        if (sustainScoreCarry >= 1.0) {
                            int pts = (int)sustainScoreCarry;
                            score += pts;
                            sustainScoreCarry -= pts;
                        }
                        if (n.isStarPower) {
                            double spRate = 3.5 + (double)std::clamp(whammyAmt, 0.0f, 1.0f) * 8.5;
                            starPower = std::min(100.0, starPower + heldSec * spRate);
                        }
                    } else if (now - n.time > 0.10) {
                        // Letting off an already-hit extended note early ONLY stops extra tail points;
                        // it NEVER mutes the guitar audio or penalizes the player!
                        n.sustainActive = false;
                    }
                } else {
                    n.sustainActive = false;
                }
            }
        }
    }
};
