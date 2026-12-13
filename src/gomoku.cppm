// Copyright 2023-2026 ShenMian
// License(Apache-2.0)

module;

#include <SFML/Graphics.hpp>
#include <SFML/Network.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <print>
#include <ranges>
#include <stdexcept>
#include <string>

export module gomoku;

import board;

auto operator<<(sf::Packet& packet, const sf::Vector2i& position)
    -> sf::Packet& {
    return packet << position.x << position.y;
}

auto operator>>(sf::Packet& packet, sf::Vector2i& position) -> sf::Packet& {
    return packet >> position.x >> position.y;
}

enum class Status { Ready, Wait, Initial };

enum Action : uint8_t {
    None = 0,
    CursorMoveUp = 1 << 0,
    CursorMoveDown = 1 << 1,
    CursorMoveLeft = 1 << 2,
    CursorMoveRight = 1 << 3,
    PlacePiece = 1 << 4,
    Undo = 1 << 5,
};

constexpr std::array<std::pair<sf::Keyboard::Key, Action>, 10>
    keyboard_actions = {{
        {sf::Keyboard::Key::W, Action::CursorMoveUp},
        {sf::Keyboard::Key::S, Action::CursorMoveDown},
        {sf::Keyboard::Key::A, Action::CursorMoveLeft},
        {sf::Keyboard::Key::D, Action::CursorMoveRight},
        {sf::Keyboard::Key::Up, Action::CursorMoveUp},
        {sf::Keyboard::Key::Down, Action::CursorMoveDown},
        {sf::Keyboard::Key::Left, Action::CursorMoveLeft},
        {sf::Keyboard::Key::Right, Action::CursorMoveRight},
        {sf::Keyboard::Key::Space, Action::PlacePiece},
        {sf::Keyboard::Key::Backspace, Action::Undo},
    }};

constexpr std::array<std::pair<unsigned int, Action>, 2>
    xbox_controller_actions = {{
        {0 /* A */, Action::PlacePiece},
        {1 /* B */, Action::Undo},
    }};

constexpr std::array<std::pair<unsigned int, Action>, 2> ps_controller_actions =
    {{
        {1 /* Cross */, Action::PlacePiece},
        {2 /* Circle */, Action::Undo},
    }};

export class Gomoku {
  public:
    auto run() -> void {
        reset();

        std::println(R"(
  _____                __
 / ___/__  __ _  ___  / /____ __
/ (_ / _ \/  ' \/ _ \/  '_/ // /
\___/\___/_/_/_/\___/_/\_\\_,_/
          Free-style)");

        std::println(R"(
          1. Offline
          2. Online)");
        std::string choice;
        std::getline(std::cin, choice);

        if (choice == "1") {
            setup_offline();
            offline();
        } else if (choice == "2") {
            auto socket = setup_online();
            online(socket);
        } else {
            throw std::runtime_error("invalid option");
        }
    }

  private:
    auto setup_offline() -> void {
        create_window();
        piece_ = Piece::Black;
    }

    auto setup_online() -> sf::TcpSocket {
        const uint16_t port = 1234;

        std::println(R"(
          1. Client
          2. Server)");
        std::string choice;
        std::getline(std::cin, choice);

        sf::TcpSocket socket;

        if (choice == "1") {
            std::print("Host IP: ");
            std::string ip;
            std::cin >> ip;

            const auto addresses = sf::Dns::resolve(ip);
            if (!addresses.has_value() || addresses->empty()) {
                throw std::runtime_error("failed to resolve host address");
            }

            // Prefer an IPv4 address, as the listener only listens on IPv4.
            const auto ipv4_address = std::ranges::find_if(
                *addresses,
                [](const sf::IpAddress& address) { return address.isV4(); }
            );
            const sf::IpAddress address = ipv4_address != addresses->end()
                ? *ipv4_address
                : addresses->front();

            while (socket.connect(address, port) != sf::Socket::Status::Done) {
                std::println("Retrying...");
            }
        } else if (choice == "2") {
            std::println(
                "Local IP : {}",
                sf::IpAddress::getLocalAddress().value().toString()
            );
            std::println(
                "Public IP: {}",
                sf::IpAddress::getPublicAddress().value().toString()
            );

            sf::TcpListener listener;
            if (listener.listen(port) != sf::Socket::Status::Done) {
                throw std::runtime_error("failed to listen");
            }
            std::println("Waiting for connection...");

            if (listener.accept(socket) != sf::Socket::Status::Done) {
                throw std::runtime_error("failed to accept socket");
            }
        } else {
            throw std::runtime_error("invalid option");
        }
        std::println("Connection established");

        socket.setBlocking(false);
        create_window();

        return socket;
    }

    auto offline() -> void {
        while (window_.isOpen()) {
            handle_window_event();

            if (window_.hasFocus()) {
                handle_undo();
                handle_cursor_move();

                if (handle_piece_place()) {
                    handle_over(cursor_position_);
                    piece_ =
                        piece_ == Piece::Black ? Piece::White : Piece::Black;
                }
            }

            render();
        }
    }

    auto online(sf::TcpSocket& socket) -> void {
        while (window_.isOpen()) {
            handle_window_event();

            if (window_.hasFocus()) {
                handle_cursor_move();
            }

            if (status_ == Status::Ready || status_ == Status::Initial) {
                if (window_.hasFocus() && handle_piece_place()) {
                    if (status_ == Status::Initial) {
                        piece_ = Piece::Black;
                    }

                    sf::Packet packet;
                    packet << cursor_position_;
                    send(socket, packet);
                    status_ = Status::Wait;
                    handle_over(cursor_position_);
                }
            }

            if (status_ == Status::Wait || status_ == Status::Initial) {
                sf::Packet packet;
                if (receive(socket, packet)) {
                    if (status_ == Status::Initial) {
                        piece_ = Piece::White;
                    }

                    sf::Vector2i position;
                    packet >> position;

                    board_.place(
                        position,
                        piece_ == Piece::Black ? Piece::White : Piece::Black
                    );

                    status_ = Status::Ready;
                    handle_over(position);
                }
            }

            render();
        }
    }

    auto create_window() -> void {
        const sf::Vector2u window_size(
            static_cast<unsigned int>(board_.position().x) * 2u
                + (static_cast<unsigned int>(board_.size().x) - 1) * 46u,
            static_cast<unsigned int>(board_.position().y) * 2u
                + (static_cast<unsigned int>(board_.size().y) - 1) * 46u
        );

        window_.create(
            sf::VideoMode({window_size.x, window_size.y}),
            "Gomoku",
            sf::Style::Close
        );
        window_.setFramerateLimit(60);
    }

    auto reset() -> void {
        status_ = Status::Initial;
        piece_ = Piece::Empty;
        cursor_position_ = board_.size() / 2;
        board_.reset();
    }

    auto draw_cursor() -> void {
        sf::CircleShape cursor(40 / 2.f, 50);
        cursor.setOrigin({cursor.getRadius(), cursor.getRadius()});
        cursor.setFillColor(sf::Color(255 / 2, 255 / 2, 255 / 2, 150));
        cursor.setPosition(
            board_.board_to_window_position(sf::Vector2f(cursor_position_))
        );
        window_.draw(cursor);
    }

    auto handle_window_event() -> void {
        while (auto event = window_.pollEvent()) {
            if (event->is<sf::Event::Closed>()) {
                window_.close();
            }
        }
    }

    auto handle_over(const sf::Vector2i& position) -> void {
        if (board_.is_full()) {
            window_.clear(sf::Color(242, 208, 75));
            board_.draw(window_);
            window_.display();

            sf::Clock clock;
            while (clock.getElapsedTime() < sf::seconds(5.f)) {
                handle_window_event();
            }

            reset();
            return;
        }

        const auto pieces = board_.get_five_in_a_row();
        if (!pieces.has_value()) {
            return;
        }

        const auto winner_piece = board_.get_piece(position);
        for (int i = 0; i < 10; i++) {
            for (const auto& pos : pieces.value()) {
                board_.place(pos, i % 2 == 0 ? Piece::Highlight : winner_piece);
            }
            board_.place(
                position,
                i % 2 == 0 ? Piece::Highlight : winner_piece
            );

            window_.clear(sf::Color(242, 208, 75));
            board_.draw(window_);
            window_.display();

            sf::Clock clock;
            while (clock.getElapsedTime() < sf::seconds(0.5f)) {
                handle_window_event();
            }
        }

        reset();
    }

    [[nodiscard]] auto get_actions() const -> uint8_t {
        return get_mouse_actions() | get_keyboard_actions()
            | get_controller_actions();
    }

    [[nodiscard]] auto get_mouse_actions() const -> uint8_t {
        uint8_t actions = 0;
        if (board_.window_to_board_position(sf::Mouse::getPosition(window_))
                .has_value()
            && sf::Mouse::isButtonPressed(sf::Mouse::Button::Left)) {
            actions |= Action::PlacePiece;
        }
        return actions;
    }

    [[nodiscard]] auto get_keyboard_actions() const -> uint8_t {
        uint8_t actions = 0;
        for (const auto& [key, action] : keyboard_actions) {
            if (sf::Keyboard::isKeyPressed(key)) {
                actions |= action;
            }
        }
        return actions;
    }

    [[nodiscard]] auto get_controller_actions() const -> uint8_t {
        uint8_t actions = 0;
        for (unsigned int id : std::views::iota(0, 8)) {
            if (!sf::Joystick::isConnected(id)) {
                continue;
            }

            constexpr uint16_t XBOX_VENDOR_ID = 0x045E;
            constexpr uint16_t PS_VENDOR_ID = 0x054C;
            const std::array<std::pair<unsigned int, Action>, 2>*
                controller_actions;
            if (sf::Joystick::getIdentification(id).vendorId
                == XBOX_VENDOR_ID) {
                controller_actions = &xbox_controller_actions;
            } else if (
                sf::Joystick::getIdentification(id).vendorId == PS_VENDOR_ID
            ) {
                controller_actions = &ps_controller_actions;
            } else {
                controller_actions = &xbox_controller_actions;
            }

            if (sf::Joystick::getAxisPosition(id, sf::Joystick::Axis::PovY)
                == 100.f) {
                actions |= Action::CursorMoveUp;
            }
            if (sf::Joystick::getAxisPosition(id, sf::Joystick::Axis::PovY)
                == -100.f) {
                actions |= Action::CursorMoveDown;
            }
            if (sf::Joystick::getAxisPosition(id, sf::Joystick::Axis::PovX)
                == -100.f) {
                actions |= Action::CursorMoveLeft;
            }
            if (sf::Joystick::getAxisPosition(id, sf::Joystick::Axis::PovX)
                == 100.f) {
                actions |= Action::CursorMoveRight;
            }
            for (const auto& [key, action] : *controller_actions) {
                if (sf::Joystick::isButtonPressed(id, key)) {
                    actions |= action;
                }
            }
        }
        return actions;
    }

    auto handle_cursor_move() -> void {
        // handle mouse movement
        if (const auto result = board_.window_to_board_position(
                sf::Mouse::getPosition(window_)
            );
            result.has_value()) {
            cursor_position_ = result.value();
        }

        static sf::Clock clock;
        if (clock.getElapsedTime() < sf::seconds(0.2f)) {
            return;
        }

        const auto actions = get_actions();

        if (actions & Action::CursorMoveUp) {
            cursor_position_.y--;
            clock.restart();
        }
        if (actions & Action::CursorMoveDown) {
            cursor_position_.y++;
            clock.restart();
        }
        if (actions & Action::CursorMoveLeft) {
            cursor_position_.x--;
            clock.restart();
        }
        if (actions & Action::CursorMoveRight) {
            cursor_position_.x++;
            clock.restart();
        }

        cursor_position_.x =
            std::clamp(cursor_position_.x, 0, board_.size().x - 1);
        cursor_position_.y =
            std::clamp(cursor_position_.y, 0, board_.size().y - 1);
    }

    auto handle_piece_place() -> bool {
        static sf::Clock clock;
        if (clock.getElapsedTime() < sf::seconds(0.2f)) {
            return false;
        }

        const auto actions = get_actions();

        if (actions & Action::PlacePiece) {
            clock.restart();

            if (board_.get_piece(cursor_position_) != Piece::Empty) {
                return false;
            }

            if (piece_ == Piece::Empty) {
                piece_ = Piece::Black;
            }

            board_.place(cursor_position_, piece_);

            return true;
        }
        return false;
    }

    auto handle_undo() -> void {
        auto actions = get_actions();
        if (actions & Action::Undo) {
            board_.undo();
            piece_ = piece_ == Piece::Black ? Piece::White : Piece::Black;
            do {
                sf::Joystick::update();
                actions = get_actions();
            } while (actions & Action::Undo);
        }
    }

    auto render() -> void {
        window_.clear(sf::Color(242, 208, 75));
        board_.draw(window_);
        draw_cursor();
        window_.display();
    }

    static auto send(sf::TcpSocket& socket, sf::Packet& packet) -> void {
        sf::Socket::Status status;
        do {
            status = socket.send(packet);
        } while (status == sf::Socket::Status::Partial);
        if (status == sf::Socket::Status::Done) {
            return;
        }

        if (status == sf::Socket::Status::Disconnected) {
            throw std::runtime_error("the network connection has been lost");
        }
        throw std::runtime_error("unknown network error");
    }

    static auto receive(sf::TcpSocket& socket, sf::Packet& packet) -> bool {
        sf::Socket::Status status;
        do {
            status = socket.receive(packet);
        } while (status == sf::Socket::Status::Partial);
        if (status == sf::Socket::Status::NotReady) {
            return false;
        }
        if (status == sf::Socket::Status::Done) {
            return true;
        }

        if (status == sf::Socket::Status::Disconnected) {
            throw std::runtime_error("the network connection has been lost");
        }
        throw std::runtime_error("unknown network error");
    }

    Status status_;
    Piece piece_;
    sf::Vector2i cursor_position_;
    Board board_;
    sf::RenderWindow window_;
};
