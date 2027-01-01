#include <cassert>
#include "finder.h"
using namespace finder;
int main() {
    Directory d = {};
    Receiver rx;
    assert(validKey("abcXYZ09_-") && !validKey("") && !validKey("x?y") && !validKey("x/y"));
    assert(d.freeSlot() == 0 && !rx.begin(d, 0, 0));
    d.phones[0].name[0] = 'A';
    d.phones[1].name[0] = 'B';
    assert(d.freeSlot() == 2);
    auto press = [&](uint32_t code, uint32_t now) {
        return rx.receive(d, code, 24, 1, now);
    };
    assert(press(123, 0).action == Action::Ignore);
    assert(rx.begin(d, 0, 1) && !rx.begin(d, 1, 1));
    assert(rx.receive(d, 123, 12, 1, 2).action == Action::Ignore);
    assert(rx.receive(d, 123, 24, 2, 2).action == Action::Ignore);
    assert(press(0, 3).action == Action::Ignore);
    Decision first = press(123, 4);
    assert(first.action == Action::Bind && first.index == 0);
    d.phones[0].code = 123;
    assert(!rx.begin(d, 0, 5));
    assert(press(123, 6).action == Action::Ignore);
    assert(rx.begin(d, 1, 10));
    assert(press(123, 11).action == Action::Conflict && rx.learning() == 1);
    Decision second = press(456, 12);
    assert(second.action == Action::Bind && second.index == 1);
    d.phones[1].code = 456;
    for (int i = 1; i < 7; ++i) assert(press(123, i * 1000).action == Action::Ignore);
    assert(press(456, 6001).action == Action::Ring);
    assert(press(123, 9000).action == Action::Ring);
    d.phones[0] = {};
    assert(press(123, 14000).action == Action::Ignore);
    d.phones[0].name[0] = 'C';
    assert(rx.begin(d, 0, UINT32_MAX - 99));
    assert(rx.remaining(0) == windowMs - 100);
    assert(press(123, windowMs - 100).action == Action::Ignore);
    assert(rx.learning() == -1 && rx.begin(d, 0, 40000));
    rx.cancel();
    assert(press(123, 40001).action == Action::Ignore);
}
