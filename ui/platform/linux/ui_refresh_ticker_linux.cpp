// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/platform/ui_platform_utility.h"

#include "base/platform/base_platform_info.h"
#include "ui/ui_frame_requester.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QEvent>
#include <QtGui/QWindow>
#include <QtWidgets/QWidget>

#include <crl/crl_time.h>

namespace Ui::Platform {
namespace {

// Below the manager's 40 ms safety timer, so its update finds it expired.
constexpr auto kFrameTimeout = crl::time(39);
constexpr auto kRetryTimeout = crl::time(1000);

class Ticker final : public QObject, public RefreshTicker {
public:
	explicit Ticker(Fn<void(crl::time)> tick);

	[[nodiscard]] bool working() override;
	void request() override;

private:
	bool eventFilter(QObject *object, QEvent *event) override;

	void frame();

	const Fn<void(crl::time)> _tick;
	FrameRequester _frames;
	crl::time _requestedAt = 0;
	crl::time _failedAt = 0;
	bool _requested = false;
	bool _failed = false;

};

Ticker::Ticker(Fn<void(crl::time)> tick)
: _tick(std::move(tick))
, _frames([=] { frame(); }) {
}

bool Ticker::working() {
	const auto now = crl::now();
	if (_requested && now - _requestedAt >= kFrameTimeout) {
		_requested = false;
		QCoreApplication::instance()->removeEventFilter(this);
		_failed = true;
		_failedAt = _requestedAt;
	}
	if (_failed && now - _failedAt < kRetryTimeout) {
		return false;
	}
	_failed = false;
	return true;
}

void Ticker::request() {
	if (_requested) {
		return;
	}
	_requested = true;
	_requestedAt = crl::now();
	QCoreApplication::instance()->installEventFilter(this);
}

bool Ticker::eventFilter(QObject *object, QEvent *event) {
	if (event->type() != QEvent::Paint || !object->isWidgetType()) {
		return false;
	}
	const auto widget = static_cast<QWidget*>(object);
	const auto window = widget->window()->windowHandle();
	if (window && window->isExposed()) {
		QCoreApplication::instance()->removeEventFilter(this);
		// Asked before this paint is flushed, so Qt waits for a frame callback.
		_frames.request(window);
	}
	return false;
}

void Ticker::frame() {
	_requested = false;
	QCoreApplication::instance()->removeEventFilter(this);
	_tick(crl::now());
}

} // namespace

std::unique_ptr<RefreshTicker> CreateRefreshTicker(
		Fn<void(crl::time)> tick) {
	return ::Platform::IsWayland()
		? std::make_unique<Ticker>(std::move(tick))
		: nullptr;
}

} // namespace Ui::Platform
