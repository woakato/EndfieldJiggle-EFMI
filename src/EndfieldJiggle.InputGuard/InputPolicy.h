#pragma once

#include <windows.h>
#include <cstdlib>

namespace ej::input {

struct Sample {
    bool enabled, foreground, alt, ctrl, shift, escape, buttons, leftButton;
};

struct Decision {
    bool motion, buttons, draining = false;
};

class Policy {
public:
    Decision Update(const Sample& input) {
        if (!input.alt) escapeLatch = false;
        if (input.alt && input.escape) escapeLatch = true;
        const bool eligible = input.enabled && input.foreground && input.alt &&
            !input.ctrl && !input.shift && !escapeLatch;
        if (!eligible) {
            drainButtons = drainButtons || (active && input.buttons);
            active = false;
        } else if (!input.buttons || (input.leftButton && !previousButtons)) {
            // Alt and a new left press can arrive between the same two polls.
            active = true;
        }
        previousButtons = input.buttons;
        if (!input.buttons || !input.foreground || !input.enabled) drainButtons = false;
        return {active || drainButtons, active || drainButtons, drainButtons};
    }

private:
    bool active = false;
    bool previousButtons = false;
    bool escapeLatch = false;
    bool drainButtons = false;
};

class MouseMessages {
public:
    Decision WithPendingRelease(Decision decision, const Sample& input, ULONGLONG now) {
        if (!press.message) return decision;
        if (!input.enabled || !input.foreground || input.escape ||
            (!decision.motion && (input.buttons || input.alt))) {
            Reset();
        } else if (!decision.motion) {
            // Raw input and cursor polls must not expose the endpoint before the queued up.
            // Bound the wait in case the window loses capture and never receives that up.
            if (!releaseDeadline) releaseDeadline = now + 100;
            if (now < releaseDeadline) return {true, true, true};
            Reset();
        }
        return decision;
    }

    bool Tracking() const { return press.message && !dragged; }

    POINT ClientDelta(LPARAM position) const {
        if (!press.message) return {};
        return {static_cast<SHORT>(LOWORD(position)) - static_cast<SHORT>(LOWORD(press.lParam)),
            static_cast<SHORT>(HIWORD(position)) - static_cast<SHORT>(HIWORD(press.lParam))};
    }

    void ObserveCursor(POINT point) {
        if (Tracking()) ObserveDelta(point.x - press.pt.x, point.y - press.pt.y);
    }

    // Keep the press private until release. A drag must never arm the game's
    // held-button actions, even if it ends at the original press position.
    MSG Filter(MSG& message, Decision decision, bool remove) {
        const UINT id = message.message;
        if (id < WM_MOUSEFIRST || id > WM_MOUSELAST) return {};

        // The message queue can lag physical button polling. Pair only consumed events.
        const bool paired = press.message && press.hwnd == message.hwnd;
        if (id == WM_LBUTTONDOWN || id == WM_LBUTTONDBLCLK) {
            if (!decision.buttons) return {};
            if (remove) {
                Reset();
                press = message;
                // A press first dequeued while draining still owns its up, but is not a click.
                dragged = decision.draining;
                thresholdX = GetSystemMetrics(SM_CXDRAG);
                thresholdY = GetSystemMetrics(SM_CYDRAG);
            }
        } else if (id == WM_LBUTTONUP) {
            if (!paired) return {};
            if (remove) {
                ObserveClient(message.lParam);
                const MSG click = dragged ? MSG{} : press;
                Reset();
                if (click.message) {
                    message.lParam = click.lParam;
                    message.pt = click.pt;
                    return click;
                }
            }
        } else if (id == WM_MOUSEMOVE) {
            if (!decision.motion) return {};
            if (paired && remove && (message.wParam & MK_LBUTTON)) ObserveClient(message.lParam);
        } else if (!decision.buttons) {
            return {};
        }
        message.message = WM_NULL;
        message.wParam = 0;
        message.lParam = 0;
        message.pt = {};
        return {};
    }

private:
    void ObserveClient(LPARAM position) {
        const auto delta = ClientDelta(position);
        ObserveDelta(delta.x, delta.y);
    }

    void ObserveDelta(LONG x, LONG y) {
        if (std::abs(x) > thresholdX || std::abs(y) > thresholdY) dragged = true;
    }

    void Reset() {
        press = {};
        dragged = false;
        releaseDeadline = 0;
    }

    MSG press{};
    int thresholdX = 0, thresholdY = 0;
    bool dragged = false;
    ULONGLONG releaseDeadline = 0;
};

struct AbsolutePosition {
    LONG x = 0, y = 0;
    bool known = false;
};

inline void FilterMouse(RAWMOUSE& mouse, Decision decision, AbsolutePosition& absolute) {
    if (mouse.usFlags & MOUSE_MOVE_ABSOLUTE) {
        if (!decision.motion || !absolute.known) {
            absolute = {mouse.lLastX, mouse.lLastY, true};
        }
        if (decision.motion) {
            mouse.lLastX = absolute.x;
            mouse.lLastY = absolute.y;
        }
    } else if (decision.motion) {
        mouse.lLastX = 0;
        mouse.lLastY = 0;
    }
    if (decision.buttons) {
        mouse.usButtonFlags = 0;
        mouse.usButtonData = 0;
        mouse.ulRawButtons = 0;
    }
}

}
