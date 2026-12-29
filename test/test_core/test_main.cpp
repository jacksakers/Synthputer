#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

#include <controller.h>
#include <keymatrix.h>
#include <midi_export.h>
#include <song_file.h>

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

void test_copying_a_bar_repeats_it_into_the_next() {
    static Looper looper;
    static Controller keys(looper);
    looper.setBars(2);
    looper.addNote(DRUMS, 0, 0, 1);
    looper.addNote(DRUMS, 5, 2, 1);
    looper.addNote(DRUMS, 20, 7, 1);  // replaced by the paste

    keys.keyDown('c', true, 0);
    TEST_ASSERT_EQUAL(16, keys.view.cursorStep);
    keys.keyDown('v', true, 0);

    const Track &drums = looper.song.tracks[DRUMS];
    TEST_ASSERT_EQUAL(4, drums.count);
    TEST_ASSERT_GREATER_OR_EQUAL(0, drums.find(16, 0));
    TEST_ASSERT_GREATER_OR_EQUAL(0, drums.find(21, 2));
}

void test_selection_copy_cut_and_paste() {
    static Looper looper;
    static Controller keys(looper);
    looper.addNote(BASS, 0, 40, 1);
    looper.addNote(BASS, 1, 43, 1);
    const Track &bass = looper.song.tracks[BASS];

    keys.keyDown('2', false, 0);
    keys.keyDown('/', false, 0, true);  // shift selects steps 0 and 1
    keys.keyUp('/');
    keys.keyDown('c', true, 0);
    keys.keyDown('v', true, 0);
    keys.keyDown('v', true, 0);  // tiles
    TEST_ASSERT_EQUAL(6, bass.count);
    TEST_ASSERT_GREATER_OR_EQUAL(0, bass.find(5, 43));

    // Synth notes go to the other synth track, never to the drums.
    keys.keyDown('1', false, 0);
    keys.keyDown('v', true, 0);
    TEST_ASSERT_EQUAL(0, looper.song.tracks[DRUMS].count);
    keys.keyDown('3', false, 0);
    keys.keyDown('v', true, 0);
    TEST_ASSERT_EQUAL(2, looper.song.tracks[LEAD].count);

    keys.keyDown('2', false, 0);
    keys.keyDown('a', true, 0);
    keys.keyDown('x', true, 0);
    TEST_ASSERT_EQUAL(0, bass.count);
    keys.keyDown('v', true, 0);
    TEST_ASSERT_EQUAL(6, bass.count);
}

void test_saved_loop_round_trips_and_rejects_damage() {
    static Looper looper;
    static Controller keys(looper);
    keys.loadDemo();
    looper.setBpm(133);
    looper.song.tracks[LEAD].params.sound = 3;
    const auto data = serializeSong(looper.song);

    static Song restored;
    TEST_ASSERT_TRUE(parseSong(data, restored));
    TEST_ASSERT_TRUE(serializeSong(restored) == data);

    auto damaged = data;
    damaged.pop_back();
    TEST_ASSERT_FALSE(parseSong(damaged, restored));
    damaged = data;
    damaged[5] = 0;  // tempo
    TEST_ASSERT_FALSE(parseSong(damaged, restored));
    TEST_ASSERT_EQUAL(133, restored.bpm);
}

void test_slots_save_load_and_guard_unsaved_work() {
    static Looper looper;
    static Controller keys(looper);
    looper.addNote(BASS, 0, 40, 1);

    keys.keyDown('s', true, 0);
    keys.keyDown('s', false, 0);
    TEST_ASSERT_EQUAL(0, keys.takeChangedSlot());
    TEST_ASSERT_EQUAL(-1, keys.takeChangedSlot());
    TEST_ASSERT_TRUE(keys.view.slots[0].used);

    // Overwriting a slot with something else needs a second press.
    looper.addNote(BASS, 4, 45, 1);
    keys.keyDown('s', false, 0);
    TEST_ASSERT_EQUAL(1, keys.view.slots[0].notes);

    // So does loading over work that is in no slot.
    keys.keyDown(KEY_CH_ENTER, false, 0);
    TEST_ASSERT_EQUAL(2, looper.song.tracks[BASS].count);
    keys.keyDown(KEY_CH_ENTER, false, 0);
    TEST_ASSERT_EQUAL(1, looper.song.tracks[BASS].count);
    TEST_ASSERT_FALSE(keys.view.menu);
}

void test_undo_and_redo() {
    static Looper looper;
    static Controller keys(looper);
    const Track &drums = looper.song.tracks[DRUMS];

    keys.keyDown(KEY_CH_ENTER, false, 0);
    keys.keyDown('/', false, 0);
    keys.keyDown(KEY_CH_ENTER, false, 0);
    keys.keyDown('/', false, 0);
    keys.keyDown('z', true, 0);
    TEST_ASSERT_EQUAL(1, drums.count);
    TEST_ASSERT_EQUAL(1, keys.view.cursorStep);  // back where the change was
    keys.keyDown('z', true, 0);
    TEST_ASSERT_EQUAL(0, drums.count);
    keys.keyDown('y', true, 0);
    TEST_ASSERT_EQUAL(1, drums.count);

    // A new change discards what could have been redone.
    keys.keyDown('d', true, 0);  // load the demo
    keys.keyDown('y', true, 0);
    TEST_ASSERT_GREATER_THAN(10, drums.count);
    keys.keyDown('z', true, 0);
    TEST_ASSERT_EQUAL(1, drums.count);
}

void test_held_setting_is_one_undo_step() {
    static Looper looper;
    static Controller keys(looper);
    keys.keyDown('=', false, 0);
    for (uint32_t now = 500; now <= 1000; now += 100) keys.tick(now);
    keys.keyUp('=');
    TEST_ASSERT_GREATER_THAN(114, looper.song.bpm);
    keys.keyDown('z', true, 1100);
    TEST_ASSERT_EQUAL(110, looper.song.bpm);
}

void test_undo_takes_back_one_recorded_pass() {
    static Looper looper;
    static Controller keys(looper);
    looper.setBpm(120);
    const Track &drums = looper.song.tracks[DRUMS];
    auto hit = [&](char key, int samples) {
        render(looper, samples);
        keys.keyDown(key, false, 0);
        keys.keyUp(key);
    };

    keys.keyDown(KEY_CH_TAB, false, 0);
    keys.keyDown(' ', false, 0);
    hit('a', 100);
    hit('s', 4 * STEP);
    hit('d', 16 * STEP);  // second time round
    TEST_ASSERT_EQUAL(3, drums.count);
    keys.keyDown('z', true, 0);
    TEST_ASSERT_EQUAL(2, drums.count);
    keys.keyDown('z', true, 0);
    TEST_ASSERT_EQUAL(0, drums.count);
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
    RUN_TEST(test_copying_a_bar_repeats_it_into_the_next);
    RUN_TEST(test_selection_copy_cut_and_paste);
    RUN_TEST(test_saved_loop_round_trips_and_rejects_damage);
    RUN_TEST(test_slots_save_load_and_guard_unsaved_work);
    RUN_TEST(test_undo_and_redo);
    RUN_TEST(test_held_setting_is_one_undo_step);
    RUN_TEST(test_undo_takes_back_one_recorded_pass);
    return UNITY_END();
}
