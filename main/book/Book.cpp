#include "Book.hpp"
#include "Text/Support/TextHelper.hpp"
#include "Text/Rendering/TextBox.hpp"
#include "Fonts/MyFonts/Serif24.h"
#include "Fonts/MyFonts/HebrewBook24.h"
#include "Fonts/MyFonts/HebrewSerif24.h"
#include "Fonts/MyFonts/DavidLibre20.h"
#include "Fonts/MyFonts/DavidLibre22.h"
#include "Fonts/MyFonts/DavidLibre23.h"
#include "Fonts/MyFonts/DavidLibre24.h"
#include "Fonts/RobotoSlab_SemiBold9pt7b.h"
#include "Display.hpp"
#include "Config.hpp"
#include "Battery.hpp"

#include <string_view>
#include <esp_log.h>
#include <esp_timer.h>
#include <cstring>
#include <algorithm>

static constexpr char TAG[] = "Book";
// Choose HebrewBook24 (Alef), HebrewSerif24, DavidLibre20, DavidLibre22, DavidLibre23, or DavidLibre24.
static constexpr const GFXfont* HEBREW_BOOK_FONT = &HebrewBook24;
static const Chapter BASE_CHAPTER{{}, {}, "", 0};

static constexpr Vector2 TEXT_POSITION{0, 21};
static constexpr uint16_t TEXT_SIZE = 1;

uint32_t Book::next_print_size_from(
    const std::vector<uint8_t>& pages,
    const uint32_t page_start,
    TextBox& text_box
) const {
    if (page_start >= pages.size()) {
        return 0;
    }

    const size_t remaining_size = pages.size() - page_start;
    size_t window_size = std::min(Config::Display::INITIAL_PAGE_WINDOW_SIZE, remaining_size);

    size_t bytes_written = 0;
    bool should_grow_window = false;

    do {
        const std::vector<uint8_t> page_window(
            pages.begin() + page_start,
            pages.begin() + page_start + window_size
        );

        bytes_written = text_box.next_print_size(page_window, text_alignment(), _base_direction);
        should_grow_window = bytes_written == window_size && window_size < remaining_size;

        if (should_grow_window) {
            window_size = std::min(window_size * 2, remaining_size);
        }
    } while (should_grow_window);

    return static_cast<uint32_t>(bytes_written);
}

Book::Book(std::shared_ptr<Display> display, const std::string_view& book_name) : 
    _page_manager(book_name),
    _base_direction(_page_manager.is_english() ? Direction::LTR : Direction::RTL),
    _current_chapter(BASE_CHAPTER),
    _view_state(BookViewState::BOOK_TITLE),
    _display(display) 
{
    load_chapter_save();
}

void Book::render_current_view()
{
    switch(_view_state) {
        case BookViewState::BOOK_TITLE:
            display_title();
            break;
        case BookViewState::CHAPTER_TITLE:
            display_chapter_title();
            break;
        case BookViewState::FINISHED:
            no_more_pages();
            break;
        case BookViewState::PAGE:
            display_header();    
            display_current_page();
            break;
    }
}

void Book::render_and_save()
{
    render_current_view();
    _page_manager.save_state(current_state());
}

void Book::display_title()
{
    static constexpr Vector2 TITLE_POSITION{0, 20};
    static constexpr uint16_t TITLE_TEXT_SIZE = 4;
    static constexpr uint16_t AUTHOR_TEXT_SIZE = 1;
    const std::string title = _page_manager.get_title();
    const std::string author = _page_manager.get_author();
    static const Vector2 bitmap_position{(Config::Display::WIDTH - static_cast<int16_t>(Config::Display::BITMAP_WIDTH)) / 2, 160};
    
    TextBox title_tb = make_text_box(TITLE_POSITION.x, TITLE_POSITION.y, Config::Display::WIDTH, bitmap_position.y, TITLE_TEXT_SIZE);
    TextBox author_tb = make_text_box(0, 0, Config::Display::WIDTH, Config::Display::HEIGHT, AUTHOR_TEXT_SIZE);
    author_tb.setCursor(0, author_tb.bottom() - author_tb.ink_height());

    title_tb.write_to_fit(TextHelper::serialize_to_font_indices(title, get_font()), InitialPosition::Center, _base_direction);
    author_tb.write(TextHelper::serialize_to_font_indices(author, get_font()), text_alignment(), _base_direction);
    
    draw_cover(bitmap_position.x, bitmap_position.y);
}

void Book::no_more_pages()
{
    static constexpr Vector2 TEXT_POSITION{10, 60};
    static constexpr uint16_t TEXT_SIZE1 = 6;
    static constexpr uint16_t TEXT_SIZE2 = 5;
    static constexpr uint16_t TEXT_SIZE3 = 1;

    if (_page_manager.is_english()) {
        TextBox text_box1 = make_text_box(TEXT_POSITION.x, TEXT_POSITION.y, Config::Display::WIDTH, Config::Display::HEIGHT, TEXT_SIZE1);
        TextBox text_box2 = make_text_box(TEXT_POSITION.x + 45, TEXT_POSITION.y + 90, Config::Display::WIDTH, Config::Display::HEIGHT, TEXT_SIZE2);
        TextBox text_box3 = make_text_box(0, Config::Display::HEIGHT - get_font()->yAdvance * TEXT_SIZE3, Config::Display::WIDTH, Config::Display::HEIGHT, TEXT_SIZE3);
        text_box1.write(TextHelper::serialize_to_font_indices("The", get_font()), InitialPosition::Left);
        text_box2.write(TextHelper::serialize_to_font_indices("End...", get_font()), InitialPosition::Left);
        text_box3.write(TextHelper::serialize_to_font_indices("Made by Alon Oved", get_font()), InitialPosition::Right);
    }
    else {
        TextBox text_box = make_text_box(TEXT_POSITION.x, TEXT_POSITION.y + 30, Config::Display::WIDTH, Config::Display::HEIGHT, TEXT_SIZE2);
        TextBox text_box3 = make_text_box(0, Config::Display::HEIGHT - get_font()->yAdvance * TEXT_SIZE3, Config::Display::WIDTH, Config::Display::HEIGHT, TEXT_SIZE3);

        text_box.write(TextHelper::serialize_to_font_indices("הסוף...", get_font()), InitialPosition::Right);
        text_box3.write(TextHelper::serialize_to_font_indices("נוצר ע\"י אלון עובד", get_font()), InitialPosition::Left);
    }

}

void Book::display_current_page()
{
    if (_current_chapter.page_indicies.empty()) {
        throw std::runtime_error("No current page found. Can't load page");
    }

    const std::vector<uint8_t> curr_text(
        _current_chapter.pages.begin() + _current_chapter.page_indicies.top().start,
        _current_chapter.pages.begin() + _current_chapter.page_indicies.top().end
    );

    make_page_text_box().write(curr_text, text_alignment(), _base_direction);
}

void Book::reset_book()
{
    _current_chapter = BASE_CHAPTER;
    _view_state = BookViewState::BOOK_TITLE;
    render_current_view();
}

void Book::first_chapter_title()
{
    if (_current_chapter.num != 1) {
        _current_chapter = _page_manager.load_chapter(1, get_font());
    }

    _view_state = BookViewState::CHAPTER_TITLE;
}

void Book::load_all_pages()
{
    if (_current_chapter.page_indicies.empty() && _current_chapter.num > 0) {
        build_page_indices(static_cast<uint32_t>(_current_chapter.pages.size()));
    }

    if (!_current_chapter.page_indicies.empty()) {
        _view_state = BookViewState::PAGE;
    }
    else {
        _view_state = BookViewState::CHAPTER_TITLE;
    }
}

void Book::prev_chapter_last_page()
{
    if (_current_chapter.num <= 1) {
        _view_state = BookViewState::BOOK_TITLE;
        _current_chapter = BASE_CHAPTER;
        return;
    }

    const uint16_t prev_chapter = _current_chapter.num - 1;
    _current_chapter = _page_manager.load_chapter(prev_chapter, get_font());
    build_page_indices(static_cast<uint32_t>(_current_chapter.pages.size()));

    if (!_current_chapter.page_indicies.empty()) {
        _view_state = BookViewState::PAGE;
    }
    else {
        _view_state = BookViewState::CHAPTER_TITLE;
    }
}

void Book::next_page()
{
    switch (_view_state) {
        case BookViewState::BOOK_TITLE:
            first_chapter_title();
            render_and_save();
            break;

        case BookViewState::FINISHED:
            no_more_pages();
            break;

        case BookViewState::CHAPTER_TITLE:
            _view_state = BookViewState::PAGE;
            [[fallthrough]];

        case BookViewState::PAGE:
            _view_state = handle_next_chapter();
            render_and_save();
            break;
    }
}

void Book::prev_page()
{
    switch (_view_state) {
        case BookViewState::BOOK_TITLE:
            render_current_view();
            break;

        case BookViewState::CHAPTER_TITLE:
            prev_chapter_last_page();
            render_and_save();
            break;

        case BookViewState::FINISHED:
            load_all_pages();
            render_and_save();
            break;

        case BookViewState::PAGE:
            _view_state = handle_prev_chapter();
            render_and_save();
            break;
    }
}

void Book::curr_page()
{
    render_and_save();
}

void Book::display_chapter_title()
{
    static constexpr Vector2 NUMBER_POSITION{0, 60};
    static constexpr Vector2 TITLE_POSITION{0, 220};
    static constexpr uint16_t NUMBER_TEXT_SIZE = 7;
    static constexpr uint16_t TITLE_TEXT_SIZE = 2;
    
    const std::string chapter_num_str = std::to_string(_current_chapter.num);
    const std::string chapter_title = _page_manager.get_chapter_title(_current_chapter.num);

    TextBox number_tb = make_text_box(NUMBER_POSITION.x, NUMBER_POSITION.y, Config::Display::WIDTH,TITLE_POSITION.y, NUMBER_TEXT_SIZE);    
    TextBox title_tb = make_text_box(TITLE_POSITION.x, TITLE_POSITION.y, Config::Display::WIDTH, Config::Display::HEIGHT, TITLE_TEXT_SIZE);    

    number_tb.write(TextHelper::serialize_to_font_indices(chapter_num_str, get_font()), InitialPosition::Center, _base_direction);
    title_tb.write_to_fit(TextHelper::serialize_to_font_indices(chapter_title, get_font()), InitialPosition::Center, _base_direction);
}

void Book::display_header()
{
    _display->drawLine(0, TEXT_POSITION.y, Config::Display::WIDTH, TEXT_POSITION.y, 0);
    const uint16_t part_width =  _display->width() / 5;

    TextBox progress_tb = make_header_text_box(0, part_width * 4, &RobotoSlab_SemiBold9pt7b);

    progress_tb.write(TextHelper::serialize_to_font_indices("Chapter: " + std::to_string(_current_chapter.num) + " | " + std::to_string(progress_percentage()) + "%", progress_tb.font()), InitialPosition::Left, Direction::LTR);
    display_battery();
}

void Book::display_battery()
{
    static constexpr int16_t BATTERY_WIDTH = 51;
    static constexpr int16_t BATTERY_HEIGHT = 17;
    static constexpr int16_t BATTERY_EXTRA_WIDTH = 3;

    TextBox battery_tb = make_header_text_box(_display->width() - BATTERY_WIDTH, _display->width() - BATTERY_EXTRA_WIDTH, &RobotoSlab_SemiBold9pt7b);
    static const unsigned char PROGMEM BATTERY_IMAGE[] = {0x7f,0xff,0xff,0xff,0xff,0xf0,0x00,0x70,0x00,0x00,0x00,0x00,0x38,0x00,0xe0,0x00,0x00,0x00,0x00,0x1c,0x00,0xc0,0x00,0x00,0x00,0x00,0x06,0x00,0xc0,0x00,0x00,0x00,0x00,0x06,0x80,0xc0,0x00,0x00,0x00,0x00,0x06,0xc0,0xc0,0x00,0x00,0x00,0x00,0x06,0xe0,0xc0,0x00,0x00,0x00,0x00,0x06,0xe0,0xc0,0x00,0x00,0x00,0x00,0x06,0xe0,0xc0,0x00,0x00,0x00,0x00,0x06,0xe0,0xc0,0x00,0x00,0x00,0x00,0x06,0xe0,0xc0,0x00,0x00,0x00,0x00,0x06,0xc0,0xc0,0x00,0x00,0x00,0x00,0x06,0x80,0xc0,0x00,0x00,0x00,0x00,0x0e,0x00,0xe0,0x00,0x00,0x00,0x00,0x1c,0x00,0x70,0x00,0x00,0x00,0x00,0x38,0x00,0x7f,0xff,0xff,0xff,0xff,0xf0,0x00};
    _display->drawBitmap(_display->width() - BATTERY_WIDTH -1, 1,BATTERY_IMAGE, BATTERY_WIDTH, BATTERY_HEIGHT, static_cast<uint16_t>(Color::BLACK));
    battery_tb.write(TextHelper::serialize_to_font_indices(std::to_string(Battery::get().percentage()) + "%", battery_tb.font()), InitialPosition::Center, Direction::LTR);

}

void Book::draw_cover(const uint16_t start_x, const uint16_t start_y)
{
    std::vector<uint8_t> bitmap = _page_manager.cover_bitmap();
    if (bitmap.empty()) {
        return;
    }
    
    _display->drawRect(start_x, start_y, Config::Display::BITMAP_WIDTH, Config::Display::BITMAP_HEIGHT, 0);
    _display->drawBitmap(start_x, start_y, bitmap.data(), Config::Display::BITMAP_WIDTH, Config::Display::BITMAP_HEIGHT, static_cast<uint16_t>(Color::BLACK));
}

bool Book::has_next_page() const
{
    return _view_state != BookViewState::FINISHED;
}

bool Book::has_prev_page() const
{
    if (_view_state == BookViewState::BOOK_TITLE) {
        return false;
    }

    if (_view_state == BookViewState::FINISHED) {
        return !_current_chapter.page_indicies.empty() || _current_chapter.num > 0;
    }

    if (_view_state == BookViewState::CHAPTER_TITLE) {
        return _current_chapter.num > 1;
    }

    return !_current_chapter.page_indicies.empty();
}

void Book::load_chapter_save()
{
    StateInfo state = _page_manager.load_state();

    uint16_t chapter_num = state.chapter_num;
    if (chapter_num <= 0 || chapter_num > _page_manager.chapter_count()) {
        return;
    }

    _current_chapter = _page_manager.load_chapter(chapter_num, get_font());
    const uint32_t chapter_size = static_cast<uint32_t>(_current_chapter.pages.size());
    const uint32_t chapter_offset = std::min(state.index, chapter_size);
    
    if (_current_chapter.num >= _page_manager.chapter_count() && chapter_offset >= _current_chapter.pages.size()) {
        _view_state = BookViewState::FINISHED;
    } 
    else if (chapter_offset > 0) {
        _view_state = BookViewState::PAGE;
    }
    else {
        _view_state =  BookViewState::CHAPTER_TITLE;
    }

    build_page_indices(chapter_offset);
}

TextBox Book::make_header_text_box(int16_t start_x, int16_t end_x, const GFXfont* font) const
{
    return TextBox(_display, start_x, 1, end_x, TEXT_POSITION.y, font);
}

TextBox Book::make_page_text_box() const
{
    static constexpr int16_t SPACE_FROM_BORDER = 7;
    return make_text_box(0, TEXT_POSITION.y + SPACE_FROM_BORDER,
                         Config::Display::WIDTH, Config::Display::HEIGHT, TEXT_SIZE);
}

TextBox Book::make_text_box(int16_t left, int16_t top, int16_t right, int16_t bottom, uint16_t text_size) const
{
    return TextBox(_display, left, top, right, bottom, get_font(), text_size);
}

TextBox Book::make_mock_text_box(int16_t left, int16_t top, int16_t right, int16_t bottom, uint16_t text_size) const
{
    return TextBox(nullptr, left, top, right, bottom, get_font(), text_size);
}

StateInfo Book::current_state() const
{
    if (_view_state == BookViewState::BOOK_TITLE) {
        return StateInfo{0, 0};
    }

    if (_view_state == BookViewState::CHAPTER_TITLE || _current_chapter.page_indicies.empty()) {
        return StateInfo{_current_chapter.num, 0};
    }

    return StateInfo{_current_chapter.num, _current_chapter.page_indicies.top().end};
}

const GFXfont* Book::get_font() const
{
    return _base_direction == Direction::RTL ? HEBREW_BOOK_FONT : &Serif24;
}

InitialPosition Book::text_alignment() const
{
    return _base_direction == Direction::LTR ? InitialPosition::Left : InitialPosition::Right;
}

BookViewState Book::handle_next_chapter()
{
    if (!_current_chapter.page_indicies.empty() && _current_chapter.page_indicies.top().end >= _current_chapter.pages.size())
    {
        const uint16_t next_chapter = _current_chapter.num + 1;
        if (next_chapter > _page_manager.chapter_count()) {
            return BookViewState::FINISHED;
        }

        _current_chapter = _page_manager.load_chapter(next_chapter, get_font());
        return BookViewState::CHAPTER_TITLE;
    }
    
    uint32_t page_start = 0;
    if (!_current_chapter.page_indicies.empty()) {
        page_start = _current_chapter.page_indicies.top().end;
    }
    
    TextBox page_text_box = make_page_text_box();
    const uint32_t bytes_written = Book::next_print_size_from(_current_chapter.pages, page_start, page_text_box);
    if (bytes_written == 0) {
        throw std::runtime_error("Tried to get print page size for `next_page` but got size of 0");
    }

    _current_chapter.page_indicies.push(PageRange{page_start, page_start + bytes_written});

    return BookViewState::PAGE;
}

BookViewState Book::handle_prev_chapter()
{
    if (_current_chapter.page_indicies.empty()) {
        return BookViewState::CHAPTER_TITLE;
    }

    _current_chapter.page_indicies.pop();

    if (_current_chapter.page_indicies.empty()) {
        return BookViewState::CHAPTER_TITLE;
    }

    return BookViewState::PAGE;
}

uint8_t Book::progress_percentage() const
{
    const uint64_t chapter_count = _page_manager.chapter_count();
    if (chapter_count == 0 || _current_chapter.num == 0) {
        return 1;
    }

    const uint64_t completed_chapters = _current_chapter.num - 1;
    const uint64_t chapter_start_percentage = completed_chapters * 100 / chapter_count;

    if (_current_chapter.page_indicies.empty()) {
        return static_cast<uint8_t>(chapter_start_percentage + 1);
    }

    const PageRange& current_page = _current_chapter.page_indicies.top();
    if (current_page.end >= _current_chapter.pages.size()) {
        return static_cast<uint8_t>(static_cast<uint64_t>(_current_chapter.num) * 100 / chapter_count);
    }

    const uint64_t chapter_progress = static_cast<uint64_t>(current_page.start) * 100 / _current_chapter.pages.size();
    const uint64_t progress = (completed_chapters * 100 + chapter_progress) / chapter_count;
    return static_cast<uint8_t>(progress + 1);
}

void Book::build_page_indices(uint32_t end_offset)
{
    end_offset = std::min(
        end_offset,
        static_cast<uint32_t>(_current_chapter.pages.size())
    );

    _current_chapter.page_indicies = std::stack<PageRange>();
 
    uint32_t offset = 0;
    TextBox temp_tb = make_page_text_box();
    while (offset < end_offset) {
        const uint32_t start_offset = offset;

        const uint32_t page_size = Book::next_print_size_from(_current_chapter.pages, offset, temp_tb);
        if (page_size == 0) {
            break;
        }

        offset += page_size;
        _current_chapter.page_indicies.push(PageRange{start_offset, offset});
    }
}
