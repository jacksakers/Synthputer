#include <M5Cardputer.h>

#include <controller.h>
#include <midi_export.h>
#include <song_file.h>

#include "keyboard.h"
#include "storage.h"
#include "ui.h"

namespace {

constexpr size_t BUFFER_SAMPLES = 256;  // 8 ms
constexpr size_t DMA_LENGTH = 128;
constexpr size_t DMA_COUNT = 8;
// Two buffers queued in the speaker plus the I2S DMA chain.
constexpr int LATENCY_SAMPLES = 2 * BUFFER_SAMPLES + DMA_LENGTH * DMA_COUNT;
constexpr uint32_t FRAME_MS = 33;
constexpr uint32_t AUTOSAVE_MS = 1000;
const char *const AUTOSAVE_PATH = "/autosave.syn";

Looper looper;
Controller controller(looper);
Keyboard keyboard;
bool storageReady = false;
std::vector<uint8_t> autosaved;  // what the autosave file holds
SemaphoreHandle_t lock;
M5Canvas canvas(&M5Cardputer.Display);
Snapshot snapshot;

volatile uint32_t renderMicros = 0;  // worst case since the last status report
volatile uint32_t underruns = 0;

struct Lock {
    Lock() { xSemaphoreTake(lock, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(lock); }
};

void audioTask(void *) {
    // Three buffers: two can be queued in the speaker while the third is filled.
    static int16_t buffers[3][BUFFER_SAMPLES];
    int next = 0;
    bool started = false;
    for (;;) {
        const size_t queued = M5Cardputer.Speaker.isPlaying(0);
        if (queued >= 2) {
            vTaskDelay(1);
            continue;
        }
        if (queued == 0 && started) ++underruns;
        {
            Lock guard;
            const uint32_t start = micros();
            looper.render(buffers[next], BUFFER_SAMPLES);
            const uint32_t took = micros() - start;
            if (took > renderMicros) renderMicros = took;
        }
        M5Cardputer.Speaker.playRaw(buffers[next], BUFFER_SAMPLES, SAMPLE_RATE, false, 1, 0);
        next = (next + 1) % 3;
        started = true;
    }
}

void startAudio() {
    M5Cardputer.Speaker.end();
    auto cfg = M5Cardputer.Speaker.config();
    cfg.sample_rate = SAMPLE_RATE;
    cfg.dma_buf_len = DMA_LENGTH;
    cfg.dma_buf_count = DMA_COUNT;
    cfg.task_priority = 4;
    cfg.task_pinned_core = 0;
    M5Cardputer.Speaker.config(cfg);
    M5Cardputer.Speaker.begin();
    looper.setLatency(LATENCY_SAMPLES);
    // The loop and UI run on core 1; sound gets core 0 to itself.
    xTaskCreatePinnedToCore(audioTask, "audio", 8192, nullptr, 3, nullptr, 0);
}

// Physical key position to the legend the controller understands, or 0.
char keyChar(int x, int y) {
    if (y == 0 && x == 13) return KEY_CH_DEL;
    if (y == 1 && x == 0) return KEY_CH_TAB;
    if (y == 2 && x == 13) return KEY_CH_ENTER;
    if ((y == 2 && x < 2) || (y == 3 && x < 3)) return 0;  // modifiers
    Point2D_t position;
    position.x = x;
    position.y = y;
    return M5Cardputer.Keyboard.getKeyValue(position).value_first;
}

void pollKeys(uint32_t now) {
    static bool fn = false, ctrl = false, shift = false;
    KeyEvent event;
    while (keyboard.read(event)) {
        if (event.x == 0 && event.y == 2) {
            fn = event.pressed;
        } else if (event.x == 0 && event.y == 3) {
            ctrl = event.pressed;
        } else if (event.x == 1 && event.y == 2) {
            shift = event.pressed;
        }
        const char c = keyChar(event.x, event.y);
        if (!c) continue;

        Lock guard;
        if (event.pressed) {
            controller.keyDown(c, fn || ctrl, now, shift);
        } else {
            controller.keyUp(c);
        }
    }
}

const char *slotPath(int slot) {
    static char path[16];
    snprintf(path, sizeof(path), "/loop%d.syn", slot + 1);
    return path;
}

// Restores the saved slots and whatever was being worked on last.
void restore() {
    if (!storageReady) {
        controller.loadDemo();
        return;
    }
    for (int i = 0; i < SLOT_COUNT; ++i) controller.setSlot(i, storage::read(slotPath(i)));
    autosaved = storage::read(AUTOSAVE_PATH);
    Song song;
    if (parseSong(autosaved, song)) {
        controller.showSong(song);
    } else {
        controller.loadDemo();
    }
}

// Writing flash briefly stalls the whole chip, audibly, so wait for the transport to stop.
void autosave(uint32_t now) {
    static uint32_t lastCheck = 0;
    static Song song;
    if (!storageReady || now - lastCheck < AUTOSAVE_MS) return;
    lastCheck = now;
    {
        Lock guard;
        if (looper.playing()) return;
        song = looper.song;
    }
    auto data = serializeSong(song);
    if (data != autosaved && storage::write(AUTOSAVE_PATH, data)) autosaved = std::move(data);
}

void saveChangedSlot(uint32_t now) {
    int slot;
    std::vector<uint8_t> data;
    {
        Lock guard;
        slot = controller.takeChangedSlot();
        if (slot >= 0) data = controller.slotData(slot);
    }
    if (slot < 0) return;
    if (!storageReady || !storage::write(slotPath(slot), data)) {
        Lock guard;
        controller.showMessage("FLASH WRITE FAILED", now);
    }
}

void sendHex(const char *tag, const uint8_t *data, size_t length) {
    Serial.printf("%s ", tag);
    char chunk[129];
    for (size_t i = 0; i < length;) {
        size_t n = 0;
        for (; n < 64 && i < length; ++n, ++i) sprintf(chunk + 2 * n, "%02x", data[i]);
        Serial.write(reinterpret_cast<const uint8_t *>(chunk), 2 * n);
    }
    Serial.println();
}

void sendMidi() {
    static Song song;
    {
        Lock guard;
        song = looper.song;
    }
    const auto midi = exportMidi(song);
    sendHex("MIDI", midi.data(), midi.size());
}

// Commands from the computer: e = export, s = status, f = screenshot,
// k<char> = press and release a key (K<char> with fn, A<char> with shift).
void pollSerial(uint32_t now) {
    while (Serial.available()) {
        const int command = Serial.read();
        switch (command) {
            case 'e':
                sendMidi();
                break;
            case 's': {
                const float load = renderMicros * 100.0f / (BUFFER_SAMPLES * 1000000.0f / SAMPLE_RATE);
                renderMicros = 0;
                Serial.printf("STATUS playing=%d step=%d voices=%d peak_load=%.1f%% underruns=%u heap=%u "
                              "board=%d lcd=%dx%d\n",
                              looper.playing(), looper.playStep(), looper.synth.activeVoices(), load,
                              static_cast<unsigned>(underruns), static_cast<unsigned>(ESP.getFreeHeap()),
                              static_cast<int>(M5.getBoard()), static_cast<int>(M5Cardputer.Display.width()),
                              static_cast<int>(M5Cardputer.Display.height()));
                break;
            }
            case 'f':
                sendHex("SCREEN", static_cast<const uint8_t *>(canvas.getBuffer()), canvas.bufferLength());
                break;
            case 'k':
            case 'K':
            case 'A': {
                char c;
                if (Serial.readBytes(&c, 1) != 1) break;
                Lock guard;
                controller.keyDown(c, command == 'K', now, command == 'A');
                controller.keyUp(c);
                break;
            }
        }
    }
}

}  // namespace

void setup() {
    auto cfg = M5.config();
    M5Cardputer.begin(cfg, false);  // the library's keyboard reader is not used
    const bool keyboardReady = keyboard.begin();
    Serial.begin(115200);
    Serial.setTxTimeoutMs(50);
    Serial.setTimeout(50);

    // No setRotation: this M5GFX release already starts in landscape.
    canvas.setColorDepth(16);
    canvas.createSprite(M5Cardputer.Display.width(), M5Cardputer.Display.height());

    lock = xSemaphoreCreateMutex();
    storageReady = storage::begin();
    restore();
    const char *greeting = !keyboardReady  ? "KEYBOARD NOT FOUND"
                           : !storageReady ? "NO STORAGE: CAN'T SAVE"
                                           : "SYNTHPUTER - SPACE to play";
    controller.showMessage(greeting, millis());
    startAudio();
}

void loop() {
    static uint32_t lastFrame = 0;
    static int volume = -1;
    const uint32_t now = millis();

    pollKeys(now);
    pollSerial(now);

    bool exportRequested;
    {
        Lock guard;
        controller.tick(now);
        exportRequested = controller.takeExportRequest();
    }
    if (exportRequested) {
        sendMidi();
        Lock guard;
        controller.showMessage("MIDI SENT OVER USB", now);
    }
    saveChangedSlot(now);
    autosave(now);

    if (controller.view.volume != volume) {
        volume = controller.view.volume;
        M5Cardputer.Speaker.setVolume(volume * 255 / 10);
    }

    if (now - lastFrame >= FRAME_MS) {
        lastFrame = now;
        {
            Lock guard;
            snapshot.song = looper.song;
            snapshot.view = controller.view;
            snapshot.playing = looper.playing();
            snapshot.playStep = looper.playStep();
        }
        drawUi(canvas, snapshot, now);
        canvas.pushSprite(0, 0);
    }
    delay(1);
}
