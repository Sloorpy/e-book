#include "BookState.hpp"

BookState::BookState(const std::string_view& book_name, std::unique_ptr<IState> prev_state) :
    IState(prev_state->get_display()),
    _book(create_book(book_name))
{}


BookState::BookState(const std::string_view& book_name, std::unique_ptr<Display> display) :
    IState(std::move(display)),
    _book(create_book(book_name))
{}

void BookState::main()
{
    _display->fill_screen(Color::WHITE);
    _book->curr_page();
    _display->update();
}

void BookState::on_click()
{
    if (!_book->has_next_page()) return;
    _display->fill_screen(Color::WHITE);
    _book->next_page();
    refresh_and_save();
}

void BookState::on_double_click()
{
    if (!_book->has_prev_page()) return;
    _display->fill_screen(Color::WHITE);
    _book->prev_page();
    refresh_and_save();
}

void BookState::refresh_and_save()
{
    _display->begin_page_refresh();
    try {
        _book->save_progress();
    } catch (...) {
        _display->finish_refresh();
        throw;
    }
    _display->finish_refresh();
}

void BookState::on_hold()
{
    _display->fill_screen(Color::WHITE);
    _book->reset_book();
    _display->full_partial_update();
}

std::unique_ptr<Book> BookState::create_book(const std::string_view &book_name)
{
    return std::make_unique<Book>(_display, book_name);
}
