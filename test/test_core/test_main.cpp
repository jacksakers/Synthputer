#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

#include <controller.h>
#include <keymatrix.h>
#include <midi_export.h>

namespace {

// 120 BPM makes a sixteenth note exactly 4000 samples.
constexpr int STEP = 4000;

std::vector<int16_t> render(Looper &looper, size_t samples) {
    std::vector<int16_t> out(samples);
    looper.render(out.data(), samples);
    return out;
}

int peak(const std::vector<int16_t> &audio) {
    int max = 0;
    for (int16_t s : audio) max = std::max(max, std::abs(static_cast<int>(s)));
    return max;
}

void test_sequenced_note_starts_on_its_step() {
    static Looper looper;
    looper.setBpm(120);
    looper.addNote(DRUMS, 2, 0, 1);
    looper.play();
    TEST_ASSERT_EQUAL(0, peak(render(looper, 2 * STEP)));
    TEST_ASSERT_GREATER_THAN(8000, peak(render(looper, 500)));
}

void test_loop_wraps_and_stays_in_time() {
    static Looper looper;
    looper.setBpm(120);
    looper.setSwing(66);
    looper.addNote(DRUMS, 0, 6, 1);
    looper.play();
    render(looper, 16 * STEP - 1);
    TEST_ASSERT_EQUAL(15, looper.playStep());
    TEST_ASSERT_GREATER_THAN(1000, peak(render(looper, 200)));
    TEST_ASSERT_EQUAL(0, looper.playStep());
}

void test_every_sound_is_audible_and_dies_away() {
    static Synth synth;
    std::vector<float> out(SAMPLE_RATE * 4);
    for (int track = 0; track < TRACK_COUNT; ++track) {
        const int variants = track == DRUMS ? DRUM_COUNT : SOUND_COUNT;
        for (int v = 0; v < variants; ++v) {
            SoundParams params;
            params.sound = v;
            synth.noteOn(static_cast<TrackId>(track), track == DRUMS ? v : 48, SAMPLE_RATE / 4, params);
            std::fill(out.begin(), out.end(), 0.0f);
            synth.render(out.data(), out.size());
            float max = 0;
            for (float s : out) max = std::max(max, std::fabs(s));
            TEST_ASSERT_TRUE_MESSAGE(max > 0.05f && max < 2.0f, track == DRUMS ? drumName(v) : "melodic");
            TEST_ASSERT_EQUAL(0, synth.activeVoices());
        }
    }
}

void test_recording_quantizes_to_what_was_heard() {
    static Looper looper;
    looper.setBpm(120);
    looper.setLatency(1000);
    looper.play();
    // The engine is just past step 3, but the player still hears slightly before it.
    render(looper, 3 * STEP + 200);
    looper.press(DRUMS, 1, true);
    TEST_ASSERT_GREATER_OR_EQUAL(0, looper.song.tracks[DRUMS].find(3, 1));
}

void test_note_recorded_ahead_of_playhead_is_not_retriggered() {
    static Looper looper;
    looper.setBpm(120);
    looper.play();
    render(looper, 2 * STEP - 300);
    looper.press(DRUMS, 6, true);
    render(looper, 200);  // the live rim shot has decayed by the time step 2 arrives
    render(looper, 100);
    const auto atStep = render(looper, STEP / 2);
    TEST_ASSERT_LESS_THAN(3000, peak(atStep));
    // It plays on the next pass.
    render(looper, 16 * STEP - STEP / 2 - 100);
    TEST_ASSERT_GREATER_THAN(3000, peak(render(looper, 600)));
}

void test_held_note_records_its_length() {
    static Looper looper;
    looper.setBpm(120);
    looper.play();
    render(looper, 10);
    looper.press(LEAD, 60, true);
    render(looper, 3 * STEP);
    looper.release(LEAD, 60);
    const Track &lead = looper.song.tracks[LEAD];
    TEST_ASSERT_EQUAL(1, lead.count);
    TEST_ASSERT_EQUAL(3, lead.notes[0].len);
}

void test_keys_edit_move_and_extend() {
    static Looper looper;
    static Controller keys(looper);

    keys.keyDown('2', false, 0);
    keys.keyDown('d', false, 0);  // audition E2
    keys.keyUp('d');
    keys.keyDown(KEY_CH_ENTER, false, 0);
    keys.keyDown(';', false, 0);
    keys.keyUp(';');
    keys.keyDown('/', true, 0);
    keys.keyUp('/');
    keys.keyDown('\'', false, 0);

    const Track &bass = looper.song.tracks[BASS];
    TEST_ASSERT_EQUAL(1, bass.count);
    TEST_ASSERT_EQUAL(1, bass.notes[0].step);
    TEST_ASSERT_EQUAL(41, bass.notes[0].pitch);
    TEST_ASSERT_EQUAL(2, bass.notes[0].len);
}

void test_longer_loop_repeats_existing_bars() {
    static Looper looper;
    looper.addNote(BASS, 4, 40, 2);
    looper.setBars(4);
    TEST_ASSERT_EQUAL(4, looper.song.tracks[BASS].count);
    TEST_ASSERT_GREATER_OR_EQUAL(0, looper.song.tracks[BASS].find(52, 40));
}

void test_midi_file_structure() {
    static Looper looper;
    looper.setBpm(120);
    looper.addNote(DRUMS, 0, 0, 1);
    const auto midi = exportMidi(looper.song);

    TEST_ASSERT_EQUAL_MEMORY("MThd", midi.data(), 4);
    size_t at = 14;
    for (int chunk = 0; chunk < 4; ++chunk) {
        TEST_ASSERT_EQUAL_MEMORY("MTrk", &midi[at], 4);
        const size_t length = (midi[at + 4] << 24) | (midi[at + 5] << 16) | (midi[at + 6] << 8) | midi[at + 7];
        at += 8 + length;
        const uint8_t end[] = {0xFF, 0x2F, 0x00};
        TEST_ASSERT_EQUAL_MEMORY(end, &midi[at - 3], 3);
    }
    TEST_ASSERT_EQUAL(midi.size(), at);

    const uint8_t kick[] = {0x00, 0x99, 36, 100};
    TEST_ASSERT_TRUE(std::search(midi.begin(), midi.end(), kick, kick + 4) != midi.end());
}

void test_keyboard_events_decode_to_positions() {
    KeyEvent e;
    TEST_ASSERT_TRUE(decodeKeyEvent(0x80 | 1, e));  // top left, pressed
    TEST_ASSERT_TRUE(e.x == 0 && e.y == 0 && e.pressed);
    TEST_ASSERT_TRUE(decodeKeyEvent(68, e));  // bottom right, released
    TEST_ASSERT_TRUE(e.x == 13 && e.y == 3 && !e.pressed);
    TEST_ASSERT_FALSE(decodeKeyEvent(0, e));     // empty queue
    TEST_ASSERT_FALSE(decodeKeyEvent(0xE1, e));  // unused GPIO pin, not a key
}

}  // namespace

void setUp() {}
void tearDown() {}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_sequenced_note_starts_on_its_step);
    RUN_TEST(test_loop_wraps_and_stays_in_time);
    RUN_TEST(test_every_sound_is_audible_and_dies_away);
    RUN_TEST(test_recording_quantizes_to_what_was_heard);
    RUN_TEST(test_note_recorded_ahead_of_playhead_is_not_retriggered);
    RUN_TEST(test_held_note_records_its_length);
    RUN_TEST(test_keys_edit_move_and_extend);
    RUN_TEST(test_longer_loop_repeats_existing_bars);
    RUN_TEST(test_midi_file_structure);
    RUN_TEST(test_keyboard_events_decode_to_positions);
    return UNITY_END();
}
