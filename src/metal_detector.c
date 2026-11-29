#include <furi.h>
#include <furi_hal.h>
#include <gui/gui.h>
#include <gui/view_port.h>
#include <notification/notification_messages.h>
#include <storage/storage.h>

#include "detector_logic.h"

#define TAG "MetalDetector"

#define PROGRESS_BAR_WIDTH 100
#define PROGRESS_BAR_HEIGHT 12
#define BAR_X 5
#define BAR_Y 30

#define RFID_FREQUENCY_HZ 125000
#define SAMPLE_WINDOW_MS 50
#define MIN_VALID_PULSES 50
#define DEFAULT_BASELINE 1500
#define CALIBRATION_SAMPLES 20
#define PEAK_DECAY 25

#define SOUND_FREQ_MIN 100
#define SOUND_FREQ_MAX 2000
#define BEEP_MS 30
#define PAUSE_MS_MAX 200
#define PAUSE_MS_MIN 30
#define IDLE_POLL_MS 50

#define SETTINGS_DIR EXT_PATH("apps_data/rfid_metal_detector")
#define SETTINGS_PATH SETTINGS_DIR "/settings.bin"
#define SETTINGS_MAGIC 0x4D443031

typedef enum {
    AlertModeSoundVibro,
    AlertModeSound,
    AlertModeVibro,
    AlertModeNone,
    AlertModeCount
} AlertMode;

typedef struct {
    uint32_t magic;
    uint16_t sensitivity;
    uint8_t alert_mode;
    uint8_t reserved;
} Settings;

typedef struct {
    MovingAverage average;
    uint32_t baseline;
    uint32_t current_value;
    int32_t delta;
    uint32_t peak;
    uint32_t cal_sum;
    uint32_t cal_count;
    bool calibrating;
    bool recalibrate;
    bool signal_lost;
    bool alert_active;

    uint16_t sensitivity;
    AlertMode alert_mode;
    bool show_help;

    volatile bool running;
    volatile uint32_t capture_sum;
    volatile uint32_t capture_count;

    Gui* gui;
    NotificationApp* notification;
    FuriThread* sensor_thread;
    ViewPort* view_port;
    FuriMutex* state_mutex;
    FuriMessageQueue* input_queue;
} MetalDetectorApp;

static void settings_load(MetalDetectorApp* app) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);
    Settings settings;

    if(storage_file_open(file, SETTINGS_PATH, FSAM_READ, FSOM_OPEN_EXISTING)) {
        if(storage_file_read(file, &settings, sizeof(settings)) == sizeof(settings) &&
           settings.magic == SETTINGS_MAGIC && settings.sensitivity >= SENS_MIN &&
           settings.sensitivity <= SENS_MAX && settings.alert_mode < AlertModeCount) {
            app->sensitivity = settings.sensitivity;
            app->alert_mode = settings.alert_mode;
        }
        storage_file_close(file);
    }

    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);
}

static void settings_save(MetalDetectorApp* app) {
    Settings settings = {
        .magic = SETTINGS_MAGIC,
        .sensitivity = app->sensitivity,
        .alert_mode = app->alert_mode,
        .reserved = 0,
    };

    Storage* storage = furi_record_open(RECORD_STORAGE);
    storage_simply_mkdir(storage, EXT_PATH("apps_data"));
    storage_simply_mkdir(storage, SETTINGS_DIR);
    File* file = storage_file_alloc(storage);

    if(storage_file_open(file, SETTINGS_PATH, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
        if(storage_file_write(file, &settings, sizeof(settings)) != sizeof(settings)) {
            FURI_LOG_E(TAG, "Failed to write settings");
        }
        storage_file_close(file);
    }

    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);
}

static void start_calibration(MetalDetectorApp* app) {
    app->calibrating = true;
    app->recalibrate = false;
    app->cal_sum = 0;
    app->cal_count = 0;
    app->peak = 0;
    app->delta = 0;
    app->alert_active = false;
}

static void draw_callback(Canvas* canvas, void* context) {
    MetalDetectorApp* app = context;

    furi_mutex_acquire(app->state_mutex, FuriWaitForever);
    const bool show_help = app->show_help;
    const bool calibrating = app->calibrating;
    const bool signal_lost = app->signal_lost;
    const bool alert_active = app->alert_active;
    const int32_t delta = app->delta;
    const uint32_t peak = app->peak;
    const uint32_t baseline = app->baseline;
    const uint16_t sensitivity = app->sensitivity;
    const AlertMode alert_mode = app->alert_mode;
    furi_mutex_release(app->state_mutex);

    canvas_clear(canvas);

    if(show_help) {
        canvas_set_font(canvas, FontPrimary);
        canvas_draw_str(canvas, 2, 10, "Metal Detector Help");
        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str(canvas, 2, 22, "L/R: Sensitivity");
        canvas_draw_str(canvas, 2, 32, "OK: Alert mode");
        canvas_draw_str(canvas, 2, 42, "Hold OK: Recalibrate");
        canvas_draw_str(canvas, 2, 52, "Up/Down: Close help");
        canvas_draw_str(canvas, 2, 62, "Keep away from metal at start");
        return;
    }

    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str(canvas, 2, 10, "Metal Detector");
    canvas_set_font(canvas, FontSecondary);
    canvas_draw_str(canvas, 100, 10, "?[Up]");

    const char* mode_str = "";
    switch(alert_mode) {
    case AlertModeSoundVibro:
        mode_str = "S+V";
        break;
    case AlertModeSound:
        mode_str = "SND";
        break;
    case AlertModeVibro:
        mode_str = "VIB";
        break;
    default:
        mode_str = "---";
        break;
    }

    char buffer[48];
    snprintf(buffer, sizeof(buffer), "Sens:%u  Mode:[%s]", sensitivity, mode_str);
    canvas_draw_str(canvas, 2, 22, buffer);

    if(calibrating) {
        canvas_draw_str(canvas, 5, 40, "Calibrating...");
        canvas_draw_str(canvas, 5, 52, "Keep away from metal");
        return;
    }

    const uint32_t magnitude = clamp_magnitude(abs_delta(delta));
    const int bar_fill = (magnitude * PROGRESS_BAR_WIDTH) / MAX_DELTA;
    const int threshold_x = BAR_X + 1 + (sensitivity * PROGRESS_BAR_WIDTH) / MAX_DELTA;
    const int peak_x = BAR_X + 1 + (clamp_magnitude(peak) * PROGRESS_BAR_WIDTH) / MAX_DELTA;

    canvas_draw_frame(canvas, BAR_X, BAR_Y, PROGRESS_BAR_WIDTH + 4, PROGRESS_BAR_HEIGHT);
    if(bar_fill > 0) {
        canvas_draw_box(canvas, BAR_X + 1, BAR_Y + 1, bar_fill, PROGRESS_BAR_HEIGHT - 2);
    }
    // Sensitivity threshold marker above the bar, peak-hold marker below it
    canvas_draw_line(canvas, threshold_x, BAR_Y - 4, threshold_x, BAR_Y - 1);
    canvas_draw_line(canvas, peak_x, BAR_Y + PROGRESS_BAR_HEIGHT, peak_x, BAR_Y + PROGRESS_BAR_HEIGHT + 2);

    if(signal_lost) {
        canvas_draw_str(canvas, 5, 62, "NO SIGNAL - check antenna");
    } else {
        snprintf(
            buffer,
            sizeof(buffer),
            "%s %c%lu  Pk:%lu  Ref:%lu",
            alert_active ? "METAL" : "",
            delta >= 0 ? '-' : '+',
            (unsigned long)abs_delta(delta),
            (unsigned long)peak,
            (unsigned long)baseline);
        canvas_draw_str(canvas, 2, 62, buffer);
    }
}

static void input_callback(InputEvent* input_event, void* context) {
    MetalDetectorApp* app = context;
    furi_message_queue_put(app->input_queue, input_event, 0);
}

static void handle_input(MetalDetectorApp* app, const InputEvent* event) {
    furi_mutex_acquire(app->state_mutex, FuriWaitForever);

    const bool step = event->type == InputTypeShort || event->type == InputTypeRepeat;

    switch(event->key) {
    case InputKeyBack:
        if(event->type == InputTypeShort) app->running = false;
        break;
    case InputKeyLeft:
        if(step && app->sensitivity > SENS_MIN) app->sensitivity -= SENS_STEP;
        break;
    case InputKeyRight:
        if(step && app->sensitivity < SENS_MAX) app->sensitivity += SENS_STEP;
        break;
    case InputKeyOk:
        if(event->type == InputTypeShort) {
            app->alert_mode = (app->alert_mode + 1) % AlertModeCount;
        } else if(event->type == InputTypeLong) {
            app->recalibrate = true;
        }
        break;
    case InputKeyUp:
    case InputKeyDown:
        if(event->type == InputTypeShort) app->show_help = !app->show_help;
        break;
    default:
        break;
    }

    furi_mutex_release(app->state_mutex);
}

static void rfid_capture_callback(bool level, uint32_t duration, void* context) {
    MetalDetectorApp* app = context;
    // Accept every positive pulse to compute a true raw average.
    if(level) {
        app->capture_sum += duration;
        app->capture_count++;
    }
}

static void play_feedback(MetalDetectorApp* app, uint32_t magnitude, AlertMode mode) {
    notification_message(app->notification, &sequence_display_backlight_on);

    const uint32_t clamped = clamp_magnitude(magnitude);
    const uint32_t freq =
        SOUND_FREQ_MIN + (clamped * (SOUND_FREQ_MAX - SOUND_FREQ_MIN)) / MAX_DELTA;

    const bool play_sound = (mode == AlertModeSoundVibro || mode == AlertModeSound) &&
                            furi_hal_speaker_is_mine();
    const bool play_vibro = (mode == AlertModeSoundVibro || mode == AlertModeVibro);

    if(play_sound) furi_hal_speaker_start(freq, 0.5f);
    if(play_vibro) furi_hal_vibro_on(true);
    furi_hal_light_set(LightRed, 255);

    furi_delay_ms(BEEP_MS);

    if(play_sound) furi_hal_speaker_stop();
    if(play_vibro) furi_hal_vibro_on(false);
    furi_hal_light_set(LightRed, 0);

    // Geiger-like: the closer the metal, the shorter the pause between beeps
    const uint32_t pause =
        PAUSE_MS_MAX - ((PAUSE_MS_MAX - PAUSE_MS_MIN) * clamped) / MAX_DELTA;
    furi_delay_ms(pause);
}

static int32_t sensor_worker_thread(void* context) {
    MetalDetectorApp* app = context;

    bool speaker_acquired = furi_hal_speaker_acquire(1000);

    // Drive the coil continuously to create the field
    furi_hal_rfid_tim_read_start(RFID_FREQUENCY_HZ, 0.5);

    while(app->running) {
        app->capture_sum = 0;
        app->capture_count = 0;

        furi_hal_rfid_tim_read_capture_start(rfid_capture_callback, app);
        furi_delay_ms(SAMPLE_WINDOW_MS);
        furi_hal_rfid_tim_read_capture_stop();

        const uint32_t sum = app->capture_sum;
        const uint32_t count = app->capture_count;

        bool lost = false;
        uint32_t reg_val = 0;
        if(count > MIN_VALID_PULSES) {
            // Average positive half-wave duration in timer ticks, x10 for precision
            reg_val = (sum * 10) / count;
        } else if(count == 0) {
            lost = true;
        }
        // 0 < count <= MIN_VALID_PULSES: comparator chatter/freeze, strong metal indication (value 0)

        bool do_feedback = false;
        uint32_t magnitude = 0;
        AlertMode mode = AlertModeNone;

        furi_mutex_acquire(app->state_mutex, FuriWaitForever);

        app->signal_lost = lost;

        if(app->recalibrate) start_calibration(app);

        if(lost) {
            app->alert_active = false;
        } else if(app->calibrating) {
            app->cal_sum += reg_val;
            app->cal_count++;
            if(app->cal_count >= CALIBRATION_SAMPLES) {
                app->baseline = app->cal_sum / app->cal_count;
                ma_reset(&app->average, app->baseline);
                app->current_value = app->baseline;
                app->calibrating = false;
            }
        } else {
            app->current_value = ma_update(&app->average, reg_val);
            app->delta = signed_delta(app->baseline, app->current_value);
            magnitude = abs_delta(app->delta);

            app->baseline =
                baseline_adapt(app->baseline, app->current_value, magnitude, app->sensitivity);
            app->alert_active =
                detect_with_hysteresis(app->alert_active, magnitude, app->sensitivity);

            app->peak = magnitude > app->peak ?
                            magnitude :
                            (app->peak > PEAK_DECAY ? app->peak - PEAK_DECAY : 0);

            do_feedback = app->alert_active;
            mode = app->alert_mode;
        }

        furi_mutex_release(app->state_mutex);
        view_port_update(app->view_port);

        // Feedback runs outside the mutex so the UI never blocks on it
        if(do_feedback) {
            play_feedback(app, magnitude, mode);
        } else {
            furi_delay_ms(IDLE_POLL_MS);
        }
    }

    furi_hal_rfid_tim_read_stop();
    furi_hal_rfid_pins_reset();

    if(speaker_acquired) furi_hal_speaker_release();

    return 0;
}

static MetalDetectorApp* app_alloc(void) {
    MetalDetectorApp* app = malloc(sizeof(MetalDetectorApp));
    memset(app, 0, sizeof(MetalDetectorApp));

    app->running = true;
    app->sensitivity = 750;
    app->alert_mode = AlertModeSoundVibro;
    app->baseline = DEFAULT_BASELINE;
    app->current_value = DEFAULT_BASELINE;
    ma_reset(&app->average, DEFAULT_BASELINE);
    settings_load(app);
    start_calibration(app);

    app->state_mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    app->input_queue = furi_message_queue_alloc(8, sizeof(InputEvent));

    app->gui = furi_record_open(RECORD_GUI);
    app->notification = furi_record_open(RECORD_NOTIFICATION);

    app->view_port = view_port_alloc();
    view_port_draw_callback_set(app->view_port, draw_callback, app);
    view_port_input_callback_set(app->view_port, input_callback, app);
    gui_add_view_port(app->gui, app->view_port, GuiLayerFullscreen);

    app->sensor_thread = furi_thread_alloc_ex("RFID_Sensor", 2048, sensor_worker_thread, app);

    return app;
}

static void app_free(MetalDetectorApp* app) {
    app->running = false;
    furi_thread_join(app->sensor_thread);
    furi_thread_free(app->sensor_thread);

    gui_remove_view_port(app->gui, app->view_port);
    view_port_free(app->view_port);

    furi_record_close(RECORD_NOTIFICATION);
    furi_record_close(RECORD_GUI);

    furi_message_queue_free(app->input_queue);
    furi_mutex_free(app->state_mutex);
    free(app);
}

int32_t metal_detector_app(void* p) {
    UNUSED(p);

    MetalDetectorApp* app = app_alloc();
    furi_thread_start(app->sensor_thread);

    InputEvent event;
    while(app->running) {
        if(furi_message_queue_get(app->input_queue, &event, 100) == FuriStatusOk) {
            handle_input(app, &event);
            view_port_update(app->view_port);
        }
    }

    settings_save(app);
    app_free(app);
    return 0;
}
