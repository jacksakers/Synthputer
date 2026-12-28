#include <M5Cardputer.h>

#include <controller.h>
#include <midi_export.h>

#include "ui.h"

namespace {

constexpr size_t BUFFER_SAMPLES = 256;  // 8 ms
constexpr size_t DMA_LENGTH = 128;
constexpr size_t DMA_COUNT = 8;
// Two buffers queued in the speaker plus the I2S DMA chain.
constexpr int LATENCY_SAMPLES = 2 * BUFFER_SAMPLES + DMA_LENGTH * DMA_COUNT;
constexpr uint32_t FRAME_MS = 33;

Looper looper;
Controller controller(looper);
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
    static uint64_t previous = 0;
    constexpr uint64_t FN_BIT = 1ULL << (2 * 14);

    // The ADV keyboard controller reports one press or release per update.
    for (int i = 0; i < 8; ++i) {
        M5Cardputer.Keyboard.updateKeyList();
        uint64_t current = 0;
        for (const auto &key : M5Cardputer.Keyboard.keyList()) current |= 1ULL << (key.y * 14 + key.x);
        if (current == previous) continue;

        Lock guard;
        for (int bit = 0; bit < 4 * 14; ++bit) {
            const uint64_t mask = 1ULL << bit;
            if (!((current ^ previous) & mask)) continue;
            const char c = keyChar(bit % 14, bit / 14);
            if (!c) continue;
            if (current & mask) {
                controller.keyDown(c, current & FN_BIT, now);
            } else {
                controller.keyUp(c);
            }
        }
        previous = current;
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
// k<char> = press and release a key.
void pollSerial(uint32_t now) {
    while (Serial.available()) {
        switch (Serial.read()) {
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
            case 'k': {
                char c;
                if (Serial.readBytes(&c, 1) != 1) break;
                Lock guard;
                controller.keyDown(c, false, now);
                controller.keyUp(c);
                break;
            }
        }
    }
}

}  // namespace

void setup() {
    auto cfg = M5.config();
    M5Cardputer.begin(cfg, true);
    Serial.begin(115200);
    Serial.setTxTimeoutMs(50);
    Serial.setTimeout(50);

    // No setRotation: this M5GFX release already starts in landscape.
    canvas.setColorDepth(16);
    canvas.createSprite(M5Cardputer.Display.width(), M5Cardputer.Display.height());

    lock = xSemaphoreCreateMutex();
    controller.loadDemo();
    controller.showMessage("SYNTHPUTER - SPACE to play", millis());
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
