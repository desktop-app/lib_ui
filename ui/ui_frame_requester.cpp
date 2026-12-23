// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/ui_frame_requester.h"

#include "ui/qt_object_factory.h"

#include <QtCore/QEvent>
#include <QtCore/QPointer>
#include <QtGui/QWindow>

namespace Ui {

class WindowFrames final : public QObject {
public:
	explicit WindowFrames(not_null<QWindow*> window);

	[[nodiscard]] static not_null<WindowFrames*> For(
		not_null<QWindow*> window);

	void request(not_null<FrameRequester*> requester);

private:
	bool eventFilter(QObject *object, QEvent *event) override;

	const not_null<QWindow*> _window;
	std::vector<base::weak_ptr<FrameRequester>> _requesters;

};

WindowFrames::WindowFrames(not_null<QWindow*> window)
: QObject(window)
, _window(window) {
	window->installEventFilter(this);
}

not_null<WindowFrames*> WindowFrames::For(not_null<QWindow*> window) {
	for (const auto child : window->children()) {
		if (const auto frames = dynamic_cast<WindowFrames*>(child)) {
			return frames;
		}
	}
	return CreateChild<WindowFrames>(window.get());
}

void WindowFrames::request(not_null<FrameRequester*> requester) {
	if (!ranges::contains(
			_requesters,
			requester.get(),
			&base::weak_ptr<FrameRequester>::get)) {
		_requesters.push_back(base::make_weak(requester));
	}
	_window->requestUpdate();
}

bool WindowFrames::eventFilter(QObject *object, QEvent *event) {
	if (event->type() != QEvent::UpdateRequest || _requesters.empty()) {
		return false;
	}
	const auto alive = QPointer<QObject>(object);
	for (const auto &weak : base::take(_requesters)) {
		if (const auto strong = weak.get()) {
			strong->_callback();
		}
	}
#ifdef Q_OS_MACOS
	return !alive; // our patched Qt paints the widgets from this event
#else // Q_OS_MACOS
	// QWidgetWindow answers UpdateRequest with a full top-level repaint()
	return true;
#endif // Q_OS_MACOS
}

FrameRequester::FrameRequester(Fn<void()> callback)
: _callback(std::move(callback)) {
}

void FrameRequester::request(not_null<QWindow*> window) {
	WindowFrames::For(window)->request(this);
}

} // namespace Ui
