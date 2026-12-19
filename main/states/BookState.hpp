#pragma once
#include "IState.hpp"

class BookState final : public IState {
public:
    explicit BookState(const std::string_view& book_name, std::unique_ptr<IState> prev_state);
    explicit BookState(const std::string_view& book_name, std::unique_ptr<Display> display);
    ~BookState() override = default;

public:
    virtual void main() override;
    virtual void on_click() override;
    virtual void on_double_click() override;
    virtual void on_hold() override;   
    
private:
    void refresh_and_save();
    std::unique_ptr<Book> create_book(const std::string_view& book_name);

private:
    std::unique_ptr<Book> _book;
};

