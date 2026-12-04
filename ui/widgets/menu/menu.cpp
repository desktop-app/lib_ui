// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/menu/menu.h"

#include "ui/widgets/menu/menu_action.h"
#include "ui/widgets/menu/menu_item_base.h"
#include "ui/widgets/menu/menu_separator.h"
#include "ui/widgets/scroll_area.h"
#include "styles/style_widgets.h"

#include <QtGui/QtEvents>
#include <QtWidgets/QAccessibleWidget>
#include <QtWidgets/QApplication>

namespace Ui::Menu {
namespace {

// QWidget::hasFocus() also includes the focus proxy. For accessibility the
// selected row and its menu are separate elements with a single focus owner.
class AccessibleMenu final : public QAccessibleWidget {
public:
	using QAccessibleWidget::QAccessibleWidget;

	QAccessible::State state() const override {
		auto result = QAccessibleWidget::state();
		result.focused = (QApplication::focusWidget() == widget());
		return result;
	}

	QAccessibleInterface *focusChild() const override {
		const auto focus = QApplication::focusWidget();
		return widget()->isAncestorOf(focus)
			? QAccessible::queryAccessibleInterface(focus)
			: nullptr;
	}
};

} // namespace

Menu::Menu(QWidget *parent, const style::Menu &st)
: RpWidget(parent)
, _st(st) {
	init();
}

Menu::~Menu() {
	// Detach before destroying: ~QWidget of a visible item re-enters us
	// synchronously through sendSyntheticEnterLeave(), and MSVC's vector
	// keeps its old size() while _Destroy_range nulls the entries.
	base::take(_items);
}

QAccessibleInterface *Menu::accessibilityCreate() {
	return new AccessibleMenu(this);
}

void Menu::init() {
	resize(_forceWidth ? _forceWidth : _st.widthMin, _st.skip * 2);

	setMouseTracking(true);

	if (_st.itemBg->c.alpha() == 255) {
		setAttribute(Qt::WA_OpaquePaintEvent);
	}

	paintRequest(
	) | rpl::on_next([=](const QRect &clip) {
		QPainter(this).fillRect(clip, _st.itemBg);
	}, lifetime());

	positionValue(
	) | rpl::on_next([=] {
		if (isVisible()) {
			handleMouseMove(QCursor::pos());
		}
	}, lifetime());
}

not_null<Action*> Menu::addAction(
		const QString &text,
		Fn<void()> callback,
		const style::icon *icon,
		const style::icon *iconOver) {
	auto item = base::make_unique_q<Action>(
		this,
		_st,
		text,
		std::move(callback),
		icon,
		iconOver ? iconOver : icon);
	const auto raw = item.get();
	addAction(std::move(item));
	return raw;
}

not_null<ItemBase*> Menu::addAction(base::unique_qptr<ItemBase> widget) {
	return insertAction(_items.size(), std::move(widget));
}

not_null<ItemBase*> Menu::insertAction(
		int position,
		base::unique_qptr<ItemBase> widget) {
	Expects(position >= 0 && position <= _items.size());

	const auto raw = widget.get();
	raw->show();
	raw->setIndex(position);
	for (auto i = position, to = int(_items.size()); i != to; ++i) {
		_items[i]->setIndex(i + 1);
	}
	_items.insert(begin(_items) + position, std::move(widget));

	raw->selects(
	) | rpl::on_next([=](const CallbackData &data) {
		if (!data.selected) {
			if (focusProxy() == raw) {
				setFocusProxy(nullptr);
			}
			if (!findSelectedAction()
				&& data.index < _items.size()
				&& _childShownAction == data.action) {
				const auto widget = _items[data.index].get();
				widget->setSelected(true, widget->lastTriggeredSource());
			}
			return;
		}
		// A click on a disabled row walks up the widget hierarchy looking
		// for a focus target. Keep it on the selected row when it has focus.
		if (raw->focusPolicy() != Qt::NoFocus) {
			setFocusProxy(raw);
		}
		_lastSelectedByMouse = (data.source == TriggeredSource::Mouse);
		for (auto i = 0; i < _items.size(); i++) {
			if (i != data.index) {
				_items[i]->setSelected(false);
			}
		}
		if (_activatedCallback) {
			_activatedCallback(data);
		}
	}, raw->lifetime());

	raw->clicks(
	) | rpl::on_next([=](const CallbackData &data) {
		if (_triggeredCallback) {
			_triggeredCallback(data);
		}
	}, raw->lifetime());

	raw->events() | rpl::on_next([=](not_null<QEvent*> event) {
		// Select an item under mouse that was disabled and became enabled.
		if (event->type() == QEvent::EnabledChange
			&& _lastSelectedByMouse
			&& !findSelectedAction()
			&& raw->isEnabled()) {
			updateSelected(QCursor::pos());
		}
	}, raw->lifetime());

	raw->minWidthValue(
	) | rpl::skip(1) | rpl::filter([=] {
		return !_forceWidth;
	}) | rpl::on_next([=] {
		resizeFromInner(recountWidth(), height());
	}, raw->lifetime());

	raw->heightValue(
	) | rpl::skip(1) | rpl::on_next([=] {
		resizeFromInner(width(), recountHeight());
	}, raw->lifetime());

	resizeFromInner(recountWidth(), recountHeight());

	if (isVisible()) {
		updateSelected(QCursor::pos());
	}

	return raw;
}

int Menu::recountWidth() const {
	return _forceWidth
		? _forceWidth
		: std::clamp(
			(_items.empty()
				? 0
				: (*ranges::max_element(
					_items,
					std::less<>(),
					&ItemBase::minWidth))->minWidth()),
			_st.widthMin,
			_st.widthMax);
}

int Menu::recountHeight() const {
	auto result = 0;
	for (const auto &widget : _items) {
		if (widget->y() != result) {
			widget->move(0, result);
		}
		result += widget->height();
	}
	return result;
}

void Menu::removeAction(int position) {
	Expects(position >= 0 && position < _items.size());

	// Detached, not erased in place: erasing runs the widget's destructor
	// while the vector is still shifting its tail down, so a re-entrant pass
	// (destroying an item fires its selection stream) would walk a
	// stale-size vector with moved-from entries in it.
	auto widget = base::take(_items[position]);
	_items.erase(begin(_items) + position);

	for (auto i = position; i < _items.size(); ++i) {
		_items[i]->setIndex(i);
	}
	widget = nullptr;
	resizeFromInner(width(), recountHeight());
}

not_null<ItemBase*> Menu::addSeparator(const style::MenuSeparator *st) {
	const auto &style = st ? *st : _st.separator;
	return addAction(base::make_unique_q<Separator>(this, _st, style));
}

void Menu::clearActions() {
	// Detached, not cleared: destroying an item widget can re-enter us.
	base::take(_items);
	resizeFromInner(_forceWidth ? _forceWidth : _st.widthMin, _st.skip * 2);
}

void Menu::clearLastSeparator() {
	if (!_items.empty() && _items.back()->isSeparator()) {
		removeAction(_items.size() - 1);
	}
}

void Menu::finishAnimating() {
	for (const auto &widget : _items) {
		widget->finishAnimating();
	}
}

bool Menu::empty() const {
	return _items.empty();
}

void Menu::resizeFromInner(int w, int h) {
	if (const auto s = QSize(w, h); s != size()) {
		resize(s);
		_resizesFromInner.fire({});
	}
}

QRect Menu::visibleRect() const {
	return (_visibleBottom > _visibleTop)
		? QRect(0, _visibleTop, width(), _visibleBottom - _visibleTop)
		: rect();
}

void Menu::visibleTopBottomUpdated(
		int visibleTop,
		int visibleBottom) {
	_visibleTop = visibleTop;
	_visibleBottom = visibleBottom;
}

rpl::producer<> Menu::resizesFromInner() const {
	return _resizesFromInner.events();
}

rpl::producer<ScrollToRequest> Menu::scrollToRequests() const {
	return _scrollToRequests.events();
}

void Menu::setInputSource(TriggeredSource source) {
	_motions = 0;
	_mousePopupPosition = QCursor::pos();
	_mouseState = (source == TriggeredSource::Keyboard)
		? MouseState::KeyboardSelection
		: MouseState::Opening;
}

void Menu::setShowSource(TriggeredSource source) {
	const auto mouseSelection = (source == TriggeredSource::Mouse);
	const auto selected = [&] {
		if (mouseSelection) {
			return -1;
		}
		for (auto i = 0, count = int(_items.size()); i != count; ++i) {
			const auto widget = _items[i].get();
			if (widget->isEnabled() && !widget->isSeparator()) {
				return i;
			}
		}
		return -1;
	}();
	setSelected(selected, mouseSelection);
}

const std::vector<base::unique_qptr<ItemBase>> &Menu::items() const {
	return _items;
}

QPoint Menu::lastMouseGlobal() const {
	return _lastMouseGlobal.value_or(QCursor::pos());
}

void Menu::setLastMouseGlobal(QPoint position) {
	_lastMouseGlobal = position;
	if (_mouseMovedCallback) {
		_mouseMovedCallback(position);
	}
}

void Menu::setChildShownAction(ItemBase *item) {
	_childShownAction = item;
}

void Menu::setForceWidth(int forceWidth) {
	_forceWidth = forceWidth;
	resizeFromInner(_forceWidth, height());
}

void Menu::updateSelected(QPoint globalPosition) {
	if (_mouseSelectionFrozen || !acceptMouseHover(globalPosition)) {
		return;
	}
	const auto p = mapFromGlobal(globalPosition) - QPoint(0, _st.skip);
	for (const auto &widget : _items) {
		const auto widgetRect = QRect(widget->pos(), widget->size());
		if (widgetRect.contains(p)) {
			_lastSelectedByMouse = true;

			// It may actually fail to become selected (if it is disabled).
			widget->setSelected(true);
			break;
		}
	}
}

void Menu::itemPressed(TriggeredSource source) {
	if (const auto action = findSelectedAction()) {
		if (action->lastTriggeredSource() == source) {
			action->setClicked(source);
		}
	}
}

void Menu::keyPressEvent(QKeyEvent *e) {
	const auto key = e->key();
	if (!_keyPressDelegate || !_keyPressDelegate(key)) {
		handleKeyPress(e);
	}
}

ItemBase *Menu::findSelectedAction() const {
	const auto it = ranges::find_if(_items, &ItemBase::isSelected);
	return (it == end(_items)) ? nullptr : it->get();
}

void Menu::handleKeyPress(not_null<QKeyEvent*> e) {
	const auto key = e->key();
	const auto selected = findSelectedAction();
	if ((key != Qt::Key_Up && key != Qt::Key_Down) || _items.empty()) {
		if (selected) {
			selected->handleKeyPress(e);
		}
		return;
	}

	const auto delta = (key == Qt::Key_Down ? 1 : -1);
	auto start = selected ? selected->index() : -1;
	if (start < 0 || start >= _items.size()) {
		start = (delta > 0) ? (_items.size() - 1) : 0;
	}
	auto newSelected = start;
	do {
		newSelected += delta;
		if (newSelected < 0) {
			newSelected += _items.size();
		} else if (newSelected >= _items.size()) {
			newSelected -= _items.size();
		}
	} while (newSelected != start
		&& (!_items[newSelected]->isEnabled()));

	if (_items[newSelected]->isEnabled()) {
		setSelected(newSelected, false);
	}
}

void Menu::clearSelection() {
	setSelected(-1, false);
}

void Menu::clearMouseSelection() {
	const auto selected = findSelectedAction();
	const auto mouseSelection = selected
		? (selected->lastTriggeredSource() == TriggeredSource::Mouse)
		: false;
	if (mouseSelection && !_childShownAction) {
		clearSelection();
	}
}

void Menu::setSelected(int selected, bool isMouseSelection) {
	if (selected >= _items.size()) {
		selected = -1;
	}
	const auto source = isMouseSelection
		? TriggeredSource::Mouse
		: TriggeredSource::Keyboard;
	if (selected >= 0 && source == TriggeredSource::Keyboard) {
		const auto widget = _items[selected].get();
		_scrollToRequests.fire({
			widget->y(),
			widget->y() + widget->height(),
		});
	}
	if (const auto selectedItem = findSelectedAction()) {
		if (selectedItem->index() == selected) {
			return;
		}
		selectedItem->setSelected(false, source);
	}
	if (selected >= 0) {
		_items[selected].get()->setSelected(true, source);
	}
}

bool Menu::hasMouseMoved(const QPoint &globalPosition) const {
	if (_mouseState != MouseState::Opening) {
		return (_mouseState == MouseState::Active);
	}
	// determines if the mouse has moved (ie its initial position has
	// changed by more than QApplication::startDragDistance()
	// or if there were at least 6 mouse motions)
	return _motions > 6
		|| QApplication::startDragDistance()
			< (_mousePopupPosition - globalPosition).manhattanLength();
}

bool Menu::acceptMouseHover(QPoint globalPosition) {
	// Showing or scrolling a menu can deliver Enter under a stationary mouse.
	if (_mouseState == MouseState::KeyboardSelection
		&& _mousePopupPosition == globalPosition) {
		return false;
	}
	takeMouseControl();
	return true;
}

bool Menu::takeMouseControl() {
	if (_mouseState == MouseState::KeyboardSelection) {
		_mouseState = MouseState::Active;
		return true;
	}
	return false;
}

void Menu::mouseMoved() {
	_motions++;
}

void Menu::mouseMoveEvent(QMouseEvent *e) {
	handleMouseMove(e->globalPos());
}

void Menu::handleMouseMove(QPoint globalPosition) {
	if (!acceptMouseHover(globalPosition)) {
		return;
	}
	setLastMouseGlobal(globalPosition);
	const auto margins = style::margins(0, _st.skip, 0, _st.skip);
	const auto visible = visibleRect();
	const auto inner = rect().marginsRemoved(margins).intersected(visible);
	const auto localPosition = mapFromGlobal(globalPosition);
	if (inner.contains(localPosition)) {
		updateSelected(globalPosition);
	} else {
		clearMouseSelection();
		if (_mouseMoveDelegate) {
			_mouseMoveDelegate(globalPosition);
		}
	}
}

void Menu::mousePressEvent(QMouseEvent *e) {
	handleMousePress(e->globalPos());
}

void Menu::mouseReleaseEvent(QMouseEvent *e) {
	handleMouseRelease(e->globalPos(), nullptr, e->button());
}

void Menu::handleMousePress(QPoint globalPosition) {
	takeMouseControl();
	handleMouseMove(globalPosition);
	const auto margins = style::margins(0, _st.skip, 0, _st.skip);
	const auto visible = visibleRect();
	const auto inner = rect().marginsRemoved(margins).intersected(visible);
	const auto localPosition = mapFromGlobal(globalPosition);
	if (inner.contains(localPosition)) {
		const auto pressed = _lastSelectedByMouse ? findSelectedAction() : nullptr;
		if (pressed && pressed->geometry().contains(localPosition)) {
			pressed->setClicked();
		}
	} else if (_mousePressDelegate) {
		_mousePressDelegate(globalPosition);
	}
}

bool Menu::handleMouseRelease(
		QPoint globalPosition,
		ItemBase *pressedItem,
		Qt::MouseButton button) {
	const auto margins = style::margins(0, _st.skip, 0, _st.skip);
	const auto visible = visibleRect();
	const auto inner = rect().marginsRemoved(margins).intersected(visible);
	const auto localPosition = mapFromGlobal(globalPosition);
	if (pressedItem || _pressedOutside) {
		_pressedOutside = false;
		if (!inner.contains(localPosition)) {
			return false;
		}
		if (pressedItem && pressedItem->geometry().contains(localPosition)) {
			return true;
		}
		// Only a left-button drag can activate a different row.
		if (button != Qt::LeftButton) {
			return false;
		}
		const auto guard = QPointer(this);
		updateSelected(globalPosition);
		const auto selected = guard ? findSelectedAction() : nullptr;
		if (selected && selected->geometry().contains(localPosition)) {
			selected->setClicked(TriggeredSource::Mouse);
		}
		return false;
	}
	if (!inner.contains(localPosition) && _mouseReleaseDelegate) {
		_mouseReleaseDelegate(globalPosition);
	}
	return false;
}

void Menu::handlePressedOutside(QPoint globalPosition) {
	takeMouseControl();
	_pressedOutside = true;
	updateSelected(globalPosition);
}

} // namespace Ui::Menu
