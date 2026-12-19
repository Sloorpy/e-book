#pragma once

#include "Adafruit_GFX.h"
#include "SPI.hpp"

#include <climits>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>

struct Vector2 {
    int16_t x;
    int16_t y;
};

enum class Color : uint8_t {
    BLACK = 0,
    WHITE = 1
};

enum class DisplayCommand : uint8_t {
    DRIVER_OUTPUT = 0x01,
    DEEP_SLEEP = 0x10,
    RAM_TRAVERSAL = 0x11,
    RESET = 0x12,
    TEMPERATURE_SENSOR = 0x18,
    ACTIVATE = 0x20,
    BW_UPDATE = 0x21,
    UPDATE_SEQUENCE = 0x22,
    RAM_WRITE = 0x24,
    RAM_WRITE_PREVIOUS = 0x26,
    BORDER_WAVEFORM = 0x3C,
    RAM_WINDOW_X = 0x44,
    RAM_WINDOW_Y = 0x45,
    X_START_POSITION = 0x4E,
    Y_START_POSITION = 0x4F
};

class Display final : public GFXcanvas1
{
public:
    explicit Display(std::shared_ptr<SPI> spi, Color screen_mode = Color::WHITE);
    ~Display() override;
    Display(const Display&) = delete;
    Display& operator=(const Display&) = delete;

    void update();
    void full_partial_update();
    // Keep the framebuffer intact between begin_page_refresh() and finish_refresh().
    void begin_page_refresh();
    void finish_refresh();
    // Raw framebuffer coordinates. X expands to whole bytes. A clean cycle updates the entire canvas.
    void partial_update(uint16_t x, uint16_t y, uint16_t w, uint16_t h);
    void deep_sleep();

    void fill_screen(Color color);
    void drawPixel(int16_t x, int16_t y, uint16_t color) override;
    GFXfont* getFont();

private:
    enum class BusyLevel { Idle = 0, Active = 1 };
    enum class State { NeedsReset, Ready, Sleeping, Refreshing, Fault };
    // Both SSD1683 sequences load temperature and the factory waveform, then shut down analog and clock.
    enum class UpdateSequence : uint8_t { CleanFull = 0xF7, Partial = 0xFF };
    // Good Display GDEY042T81, https://www.good-display.com/product/386.html
    static constexpr uint8_t MAX_PARTIAL_REFRESHES = 20;

    spi_device_handle_t initialize_hardware();
    void reset();
    void wake_up();
    void wait_for_busy_level(BusyLevel level);
    void activate(UpdateSequence sequence);
    static void check_io(esp_err_t result);

    void send_inline(bool data_mode, uint16_t value, size_t byte_count);
    void write_command(DisplayCommand command, std::initializer_list<uint8_t> data = {});
    void set_ram_mode(uint8_t ram_mode);
    void send_data16(uint16_t data);
    void send_buffer(const uint8_t* data, size_t size);

    void begin_region(uint16_t x, uint16_t y, uint16_t w, uint16_t h, bool force_full);
    void write_ram_region(DisplayCommand command, uint16_t x_start, uint16_t y_start,
                          uint16_t x_end, uint16_t y_end);
    void write_both_ram_banks(uint16_t x_start, uint16_t y_start, uint16_t x_end, uint16_t y_end);

    static constexpr uint16_t _WIDTH = 400;
    static constexpr uint16_t _HEIGHT = 300;
    static constexpr uint16_t _FRAMEBUFFER_STRIDE = _WIDTH / CHAR_BIT;
    static constexpr gpio_num_t PIN_BUSY = GPIO_NUM_4;
    static constexpr gpio_num_t PIN_CS = GPIO_NUM_5;
    static constexpr gpio_num_t PIN_RST = GPIO_NUM_16;
    static constexpr gpio_num_t PIN_DC = GPIO_NUM_17;

    std::shared_ptr<SPI> _spi;
    const spi_device_handle_t _handle;
    const Color _mode;
    struct PendingRegion { uint16_t x, y, x_end, y_end; bool full; };
    PendingRegion _pending{};
    State _state = State::NeedsReset;
    uint8_t _partial_count = 0;
};
