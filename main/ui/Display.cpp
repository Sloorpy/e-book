#include "Display.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <algorithm>
#include <climits>
#include <cstring>
#include <stdexcept>
#include <utility>

Display::Display(std::shared_ptr<SPI> spi, const Color screen_mode) :
    GFXcanvas1(_WIDTH, _HEIGHT),
    _spi(std::move(spi)),
    _handle(initialize_hardware()),
    _mode(screen_mode)
{
    static constexpr uint8_t PORTRAIT_ROTATION = 1;
    fill_screen(Color::WHITE);
    setRotation(PORTRAIT_ROTATION);
}

Display::~Display()
{
    static constexpr char TAG[] = "Display";
    const esp_err_t ret = spi_bus_remove_device(_handle);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "spi_bus_remove_device failed: %s", esp_err_to_name(ret));
    }
}

void Display::update()
{
    begin_region(0, 0, _WIDTH, _HEIGHT, true);
    finish_refresh();
}

void Display::full_partial_update()
{
    begin_page_refresh();
    finish_refresh();
}

void Display::begin_page_refresh()
{
    begin_region(0, 0, _WIDTH, _HEIGHT, false);
}

void Display::partial_update(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    begin_region(x, y, w, h, false);
    finish_refresh();
}

void Display::deep_sleep()
{
    if (_state == State::Refreshing) {
        throw std::logic_error("Cannot sleep during a refresh");
    }
    if (_state != State::Ready) {
        return;
    }
    _state = State::Fault;
    wait_for_busy_level(BusyLevel::Idle);
    write_command(DisplayCommand::DEEP_SLEEP, {0x01});
    _state = State::Sleeping;
}

void Display::fill_screen(const Color color)
{
    GFXcanvas1::fillScreen(static_cast<uint8_t>(color));
}

void Display::drawPixel(int16_t x, int16_t y, uint16_t color)
{
    // The panel mirrors raw X. In portrait rotation this is the logical Y axis.
    if (rotation % 2 == 0) {
        x = _width - 1 - x;
    } else {
        y = _height - 1 - y;
    }
    GFXcanvas1::drawPixel(x, y, color);
}

GFXfont* Display::getFont()
{
    return gfxFont;
}

spi_device_handle_t Display::initialize_hardware()
{
    if (!_spi || !getBuffer()) {
        throw std::runtime_error("Missing display SPI bus or framebuffer");
    }
    check_io(gpio_set_direction(PIN_DC, GPIO_MODE_OUTPUT));
    check_io(gpio_set_level(PIN_RST, 1));
    check_io(gpio_set_direction(PIN_RST, GPIO_MODE_OUTPUT));
    check_io(gpio_set_direction(PIN_BUSY, GPIO_MODE_INPUT));

    static constexpr int SPI_CLOCK_HZ = 10'000'000;
    // At 10 MHz one clock cycle satisfies the 60 ns CS setup and hold times.
    static constexpr uint8_t CS_SETUP_HOLD_CYCLES = 1;
    spi_device_interface_config_t devcfg = {};
    devcfg.clock_speed_hz = SPI_CLOCK_HZ;
    devcfg.flags = SPI_DEVICE_HALFDUPLEX;
    devcfg.cs_ena_pretrans = CS_SETUP_HOLD_CYCLES;
    devcfg.cs_ena_posttrans = CS_SETUP_HOLD_CYCLES;
    devcfg.spics_io_num = PIN_CS;
    devcfg.queue_size = 1;
    devcfg.mode = 0;

    return _spi->add_device(devcfg);
}

void Display::reset()
{
    // An extra tick guarantees the minimum pulse width even at a tick boundary.
    static constexpr TickType_t RESET_LOW_TICKS = pdMS_TO_TICKS(10) + 1;
    static constexpr TickType_t RESET_RECOVERY_TICKS = pdMS_TO_TICKS(20) + 1;
    check_io(gpio_set_level(PIN_RST, 0));
    vTaskDelay(RESET_LOW_TICKS);
    check_io(gpio_set_level(PIN_RST, 1));
    vTaskDelay(RESET_RECOVERY_TICKS);
}

void Display::wake_up()
{
    static constexpr TickType_t SOFT_RESET_TICKS = pdMS_TO_TICKS(10) + 1;
    reset();
    wait_for_busy_level(BusyLevel::Idle);
    write_command(DisplayCommand::RESET);
    vTaskDelay(SOFT_RESET_TICKS);
    wait_for_busy_level(BusyLevel::Idle);

    static constexpr uint8_t INTERNAL_SENSOR = 0x80;
    static constexpr uint8_t DARK_BORDER = 0x00;
    static constexpr uint8_t LIGHT_BORDER = 0x01;
    static constexpr uint8_t X_INCREMENT_Y_DECREMENT = 0x01;
    // 300 gate lines, scanning from gate zero.
    write_command(DisplayCommand::DRIVER_OUTPUT, {0x2B, 0x01, 0x00});
    write_command(DisplayCommand::TEMPERATURE_SENSOR, {INTERNAL_SENSOR});
    write_command(DisplayCommand::BORDER_WAVEFORM, {_mode == Color::WHITE ? LIGHT_BORDER : DARK_BORDER});
    write_command(DisplayCommand::RAM_TRAVERSAL, {X_INCREMENT_Y_DECREMENT});
}

void Display::wait_for_busy_level(BusyLevel level)
{
    static constexpr int64_t ASSERT_TIMEOUT_US = 100'000;
    static constexpr int64_t IDLE_TIMEOUT_US = 15'000'000;
    const bool awaiting_assertion = level == BusyLevel::Active;
    const int64_t deadline = esp_timer_get_time() + (awaiting_assertion ? ASSERT_TIMEOUT_US : IDLE_TIMEOUT_US);
    while (gpio_get_level(PIN_BUSY) != static_cast<int>(level)) {
        if (esp_timer_get_time() >= deadline) {
            throw std::runtime_error(awaiting_assertion ? "Display BUSY did not assert after activation" : "Display BUSY timeout");
        }
        vTaskDelay(1);
    }
}

void Display::activate(UpdateSequence sequence)
{
    write_command(DisplayCommand::UPDATE_SEQUENCE, {static_cast<uint8_t>(sequence)});
    write_command(DisplayCommand::ACTIVATE);
    // BUSY can still be low just after activation. Wait for both edges.
    wait_for_busy_level(BusyLevel::Active);
}

void Display::check_io(esp_err_t result)
{
    if (result != ESP_OK) {
        throw std::runtime_error(esp_err_to_name(result));
    }
}

void Display::send_inline(bool data_mode, uint16_t value, size_t byte_count)
{
    check_io(gpio_set_level(PIN_DC, data_mode));
    spi_transaction_t transaction = {};
    transaction.flags = SPI_TRANS_USE_TXDATA;
    transaction.length = byte_count * CHAR_BIT;
    transaction.tx_data[0] = static_cast<uint8_t>(value);
    transaction.tx_data[1] = static_cast<uint8_t>(value >> CHAR_BIT);
    check_io(spi_device_polling_transmit(_handle, &transaction));
}

void Display::write_command(DisplayCommand command, std::initializer_list<uint8_t> data)
{
    send_inline(false, static_cast<uint8_t>(command), sizeof(command));
    for (uint8_t byte : data) {
        send_inline(true, byte, sizeof(byte));
    }
}

void Display::set_ram_mode(uint8_t ram_mode)
{
    static constexpr uint8_t SINGLE_CHIP = 0x00;
    write_command(DisplayCommand::BW_UPDATE, {ram_mode, SINGLE_CHIP});
}

void Display::send_data16(uint16_t data)
{
    send_inline(true, data, sizeof(data));
}

void Display::send_buffer(const uint8_t* data, size_t size)
{
    size_t max_transfer_bytes;
    check_io(spi_bus_get_max_transaction_len(_spi->get_host(), &max_transfer_bytes));
    check_io(gpio_set_level(PIN_DC, 1));
    while (size > 0) {
        const size_t count = std::min(size, max_transfer_bytes);
        spi_transaction_t transaction = {};
        transaction.length = count * CHAR_BIT;
        transaction.tx_buffer = data;
        check_io(spi_device_transmit(_handle, &transaction));
        size -= count;
        data += count;
    }
}

void Display::begin_region(uint16_t x, uint16_t y, uint16_t w, uint16_t h, bool force_full)
{
    if (!w || !h || x >= _WIDTH || y >= _HEIGHT || w > _WIDTH - x || h > _HEIGHT - y) {
        throw std::invalid_argument("Bad display refresh window");
    }
    if (_state == State::Refreshing) {
        throw std::logic_error("Display refresh already in progress");
    }

    const bool full = force_full || _state != State::Ready || _partial_count >= MAX_PARTIAL_REFRESHES;
    const State previous = _state;
    _state = State::Refreshing;
    try {
        // Sleep holds BUSY high until hardware reset. Never interrupt a timed-out activation.
        if (previous == State::Ready || previous == State::Fault) {
            wait_for_busy_level(BusyLevel::Idle);
        }
        if (previous != State::Ready) {
            wake_up();
        }

        const uint16_t x_end = x + w - 1;
        const uint16_t y_end = y + h - 1;
        if (full) {
            // Bypass the previous RAM. Seed both banks for the next differential update.
            static constexpr uint8_t BYPASS_PREVIOUS = 0x40;
            static constexpr uint8_t BYPASS_PREVIOUS_INVERT_CURRENT = 0x48;
            set_ram_mode(_mode == Color::WHITE ? BYPASS_PREVIOUS : BYPASS_PREVIOUS_INVERT_CURRENT);
            write_both_ram_banks(0, 0, _WIDTH - 1, _HEIGHT - 1);
        } else {
            write_ram_region(DisplayCommand::RAM_WRITE, x, y, x_end, y_end);
            // Compare both banks with the same polarity, including in dark mode.
            static constexpr uint8_t NORMAL_BANKS = 0x00;
            static constexpr uint8_t INVERT_BOTH_BANKS = 0x88;
            set_ram_mode(_mode == Color::WHITE ? NORMAL_BANKS : INVERT_BOTH_BANKS);
        }

        activate(full ? UpdateSequence::CleanFull : UpdateSequence::Partial);
        _pending = {x, y, x_end, y_end, full};
    } catch (...) {
        _state = State::Fault;
        throw;
    }
}

void Display::finish_refresh()
{
    if (_state != State::Refreshing) {
        throw std::logic_error("No display refresh in progress");
    }
    try {
        wait_for_busy_level(BusyLevel::Idle);
        if (!_pending.full) {
            write_both_ram_banks(_pending.x, _pending.y, _pending.x_end, _pending.y_end);
        }
        _partial_count = _pending.full ? 0 : _partial_count + 1;
        _state = State::Ready;
    } catch (...) {
        // A failed write or activation leaves the relationship between RAM and glass unknown.
        _state = State::Fault;
        throw;
    }
}

void Display::write_ram_region(DisplayCommand command, uint16_t x_start, uint16_t y_start,
                               uint16_t x_end, uint16_t y_end)
{
    const uint8_t ram_x_start = static_cast<uint8_t>(x_start / CHAR_BIT);
    const uint8_t ram_x_end = static_cast<uint8_t>(x_end / CHAR_BIT);
    const uint16_t ram_y_start = _HEIGHT - 1 - y_start;
    const uint16_t ram_y_end = _HEIGHT - 1 - y_end;

    write_command(DisplayCommand::RAM_WINDOW_X, {ram_x_start, ram_x_end});
    write_command(DisplayCommand::RAM_WINDOW_Y);
    send_data16(ram_y_start);
    send_data16(ram_y_end);
    write_command(DisplayCommand::X_START_POSITION, {ram_x_start});
    write_command(DisplayCommand::Y_START_POSITION);
    send_data16(ram_y_start);
    write_command(command);

    const uint8_t* first_row = getBuffer() + y_start * _FRAMEBUFFER_STRIDE + ram_x_start;
    const size_t bytes_per_row = ram_x_end - ram_x_start + 1;
    const size_t rows = y_end - y_start + 1;
    if (bytes_per_row == _FRAMEBUFFER_STRIDE) {
        send_buffer(first_row, rows * bytes_per_row);
        return;
    }

    // Narrow windows skip bytes between rows. Pack only their enclosing framebuffer bytes.
    static constexpr size_t PACKED_BUFFER_BYTES = 256;
    if (bytes_per_row > PACKED_BUFFER_BYTES) {
        throw std::logic_error("Display transfer buffer cannot fit one row");
    }
    uint8_t packed[PACKED_BUFFER_BYTES];
    const size_t rows_per_transfer = sizeof(packed) / bytes_per_row;
    for (size_t row = 0; row < rows; row += rows_per_transfer) {
        const size_t count = std::min(rows - row, rows_per_transfer);
        for (size_t i = 0; i < count; ++i) {
            std::memcpy(packed + i * bytes_per_row,
                        first_row + (row + i) * _FRAMEBUFFER_STRIDE, bytes_per_row);
        }
        send_buffer(packed, count * bytes_per_row);
    }
}

void Display::write_both_ram_banks(uint16_t x_start, uint16_t y_start, uint16_t x_end, uint16_t y_end)
{
    write_ram_region(DisplayCommand::RAM_WRITE_PREVIOUS, x_start, y_start, x_end, y_end);
    write_ram_region(DisplayCommand::RAM_WRITE, x_start, y_start, x_end, y_end);
}
