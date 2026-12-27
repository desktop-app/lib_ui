// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/menu/menu_item_base.h"

#include "ui/screen_reader_mode.h"
#include "ui/widgets/menu/menu.h"
#include "ui/widgets/menu/menu_surface.h"
#include "ui/widgets/popup_menu.h"

#include <QtGui/QtEvents>

namespace Ui::Menu {

ItemBase::ItemBase(
	not_null<Menu*> parent,
	const style::Menu &st)
: RippleButton(parent, st.ripple)
, _menu(parent) {
}

void ItemBase::setSelected(
		bool selected,
		TriggeredSource source) {
	if (selected && !isEnabled()) {
		return;
	}
	if (_selected.current() != selected) {
		setMouseTracking(!selected);
		_lastTriggeredSource = source;
		const auto guard = QPointer(this);
		if (selected
			&& focusPolicy() == Qt::NoFocus
			&& ScreenReaderModeActive()
			&& accessibilityFocusPolicy() != Qt::NoFocus) {
			// A new row's accessible interface installs its focus policy.
			QAccessible::queryAccessibleInterface(this);
			if (!guard) {
				return;
			}
		}
		// Selecting the parent can synchronously open and focus its submenu.
		const auto focus = selected && focusPolicy() != Qt::NoFocus;
		if (focus && !(_submenu && _submenu->isVisible())) {
			setFocus();
			if (!guard) {
				return;
			}
		}
		_selected = selected;
		if (!guard) {
			return;
		}
		update();
		if (focus && isSelected() && !(_submenu && _submenu->isVisible())) {
			QAccessibleEvent event(this, QAccessible::Focus);
			QAccessible::updateAccessibility(&event);
		}
	}
}

void ItemBase::paintRowBackground(
		QPainter &p,
		const style::Menu &st,
		bool selected) const {
	const auto covered = selected && (st.itemBgOver->c.alpha() == 255);
	if (!covered && !_menu->seeThrough()) {
		p.fillRect(rect(), st.itemBg);
	}
	if (selected) {
		p.fillRect(rect(), st.itemBgOver);
	}
}

bool ItemBase::isSelected() const {
	return _selected.current();
}

rpl::producer<CallbackData> ItemBase::selects() {
	return _selected.changes(
	) | rpl::map([=](bool selected) -> CallbackData {
		return {
			this,
			y(),
			_lastTriggeredSource,
			_index,
			selected,
			_preventClose,
		};
	});
}

TriggeredSource ItemBase::lastTriggeredSource() const {
	return _lastTriggeredSource;
}

int ItemBase::index() const {
	return _index;
}

void ItemBase::setIndex(int index) {
	_index = index;
}

void ItemBase::setClicked(TriggeredSource source) {
	if (isEnabled()) {
		_lastTriggeredSource = source;
		_clicks.fire({});
	}
}

rpl::producer<CallbackData> ItemBase::clicks() {
	return rpl::merge(
		AbstractButton::clicks() | rpl::to_empty,
		_clicks.events()
	) | rpl::filter([=] {
		return isEnabled() && !AbstractButton::isDisabled();
	}) | rpl::map([=]() -> CallbackData {
		return {
			this,
			y(),
			_lastTriggeredSource,
			_index,
			true,
			_preventClose,
		};
	});
}

rpl::producer<int> ItemBase::minWidthValue() const {
	return _minWidth.value();
}

int ItemBase::minWidth() const {
	return _minWidth.current();
}

void ItemBase::fitToMenuWidth() {
	_menu->widthValue() | rpl::on_next([=](int w) {
		if (w > 0) {
			resize(w, contentHeight());
		}
	}, lifetime());
}

std::optional<RowContent> ItemBase::rowContent() const {
	return std::nullopt;
}

bool ItemBase::hasPicture() const {
	return false;
}

void ItemBase::paintPicture(QPainter &p) {
}

void ItemBase::surfaceCreated() {
}

bool ItemBase::drawnBelow() const {
	return _menu->hasSurface();
}

void ItemBase::contentChanged() {
	_menu->rowsChanged();
	update();
}

void ItemBase::setMinWidth(int w) {
	_minWidth = w;
}

void ItemBase::setPreventClose(bool prevent) {
	_preventClose = prevent;
}

bool ItemBase::preventClose() const {
	return _preventClose;
}

void ItemBase::finishAnimating() {
	RippleButton::finishAnimating();
}

void ItemBase::enableMouseSelecting() {
	enableMouseSelecting(this);
}

void ItemBase::enableMouseSelecting(not_null<RpWidget*> widget) {
	widget->events(
	) | rpl::on_next([=](not_null<QEvent*> e) {
		const auto type = e->type();
		if (((type == QEvent::Leave)
			|| (type == QEvent::Enter)
			|| (type == QEvent::MouseMove))
			&& isEnabled()) {
			const auto leave = (type == QEvent::Leave);
			const auto position = [&] {
				if (leave) {
					return QCursor::pos();
				}
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
				return static_cast<QSinglePointEvent*>(
					e.get())->globalPosition().toPoint();
#else // Qt >= 6.0.0
				return (type == QEvent::Enter)
					? static_cast<QEnterEvent*>(e.get())->globalPos()
					: static_cast<QMouseEvent*>(e.get())->globalPos();
#endif // Qt < 6.0.0
			}();
			if (!_menu->acceptMouseHover(position)) {
				return;
			}
			if (!leave) {
				_menu->setLastMouseGlobal(position);
			}
			if (!_menu->mouseSelectionFrozen()) {
				setSelected(!leave);
			}
		} else if ((type == QEvent::MouseButtonRelease)
			&& isEnabled()
			&& isSelected()) {
			const auto point = mapFromGlobal(QCursor::pos());
			if (!rect().contains(point)) {
				setSelected(false);
			}
		}
	}, lifetime());
}

bool ItemBase::isEnabled() const {
	return QWidget::isEnabled();
}

bool ItemBase::isSeparator() const {
	return false;
}

const QString &ItemBase::text() const {
	return _label;
}

void ItemBase::setText(const QString &text) {
	_label = text;
	accessibilityNameChanged();
}

bool ItemBase::hasSubmenu() const {
	return _hasSubmenu;
}

void ItemBase::setSubmenu(PopupMenu *submenu) {
	_submenu = submenu;
	setHasSubmenu(submenu != nullptr);
}

std::vector<not_null<QWidget*>> ItemBase::accessibilityChildWidgets() const {
	if (_submenu) {
		return { _submenu.data() };
	}
	return RippleButton::accessibilityChildWidgets();
}

void ItemBase::setHasSubmenu(bool value) {
	if (_hasSubmenu != value) {
		_hasSubmenu = value;
		auto event = QAccessibleEvent(this, QAccessible::ObjectReorder);
		QAccessible::updateAccessibility(&event);
	}
}

bool ItemBase::isCheckable() const {
	return _checkable;
}

bool ItemBase::isChecked() const {
	return _checkable && _checked;
}

void ItemBase::setCheckable(bool checkable) {
	if (_checkable != checkable) {
		_checkable = checkable;
		accessibilityStateChanged({ .checkable = true, .checked = _checked });
		checkStateChanged();
	}
}

void ItemBase::setChecked(bool checked) {
	if (_checked != checked) {
		_checked = checked;
		if (_checkable) {
			accessibilityStateChanged({ .checked = true });
			checkStateChanged();
		}
	}
}

AccessibilityState ItemBase::accessibilityState() const {
	auto result = RippleButton::accessibilityState();
	result.checkable = isCheckable();
	result.checked = isChecked();
	if (_submenu) {
		result.expandable = true;
		result.expanded = _submenu->isVisible();
		result.collapsed = !result.expanded;
	}
	return result;
}

QStringList ItemBase::accessibilityActionNames() {
	if (!isEnabled() || AbstractButton::isDisabled()) {
		return {};
	}
	auto result = QStringList{ QAccessibleActionInterface::pressAction() };
	if (_submenu) {
		result.append(QAccessibleActionInterface::showMenuAction());
	}
	return result;
}

void ItemBase::accessibilityDoAction(const QString &name) {
	if (_submenu && name == QAccessibleActionInterface::showMenuAction()) {
		if (!isEnabled() || AbstractButton::isDisabled()) {
			return;
		} else if (_submenu->isVisible()) {
			_submenu->hideMenu(true);
		} else {
			const auto guard = QPointer(this);
			const auto submenu = _submenu;
			setSelected(true, TriggeredSource::Keyboard);
			if (guard
				&& submenu
				&& _submenu == submenu
				&& isSelected()
				&& !submenu->isVisible()) {
				if (const auto popup = dynamic_cast<PopupMenu*>(window())) {
					popup->showSubmenuFromKeyboard(this);
				}
			}
		}
	} else if (name == QAccessibleActionInterface::pressAction()) {
		setClicked(TriggeredSource::Keyboard);
	} else {
		RippleButton::accessibilityDoAction(name);
	}
}

void ItemBase::trigger() {
	if (!isEnabled()) {
		return;
	}
	if (isCheckable()) {
		const auto guard = QPointer(this);
		setChecked(!isChecked());
		if (!guard) {
			return;
		}
	}
	invokeHandler();
}

void ItemBase::setActionTriggered(Fn<void()> callback) {
	_triggered = callback
		? std::make_shared<Fn<void()>>(std::move(callback))
		: nullptr;
}

void ItemBase::invokeHandler() {
	if (const auto callback = _triggered) {
		(*callback)();
	}
}

void ItemBase::keyPressEvent(QKeyEvent *e) {
	e->ignore();
}

void ItemBase::keyReleaseEvent(QKeyEvent *e) {
	e->ignore();
}

void ItemBase::clearState() {
	_secondaryButtons = {};
	RippleButton::clearState();
}

bool ItemBase::eventHook(QEvent *e) {
	// A custom row may handle the press before calling mousePressEvent().
	if ((e->type() == QEvent::MouseButtonPress
		|| e->type() == QEvent::MouseButtonDblClick) && isEnabled()) {
		const auto mouse = static_cast<QMouseEvent*>(e);
		// During a grab Qt delivers the other buttons to the pressed row too.
		const auto secondary = isDown() && (mouse->buttons() != mouse->button());
		_secondaryButtons.setFlag(mouse->button(), secondary);
		if (secondary) {
			mouse->accept();
			return true;
		}
		if (_menu->takeMouseControl() && rect().contains(mouse->pos())) {
			const auto guard = QPointer(this);
			_lastTriggeredSource = TriggeredSource::Mouse;
			setSelected(true, TriggeredSource::Mouse);
			if (!guard) {
				return true;
			}
		}
	} else if (e->type() == QEvent::MouseButtonRelease) {
		const auto mouse = static_cast<QMouseEvent*>(e);
		const auto secondary = _secondaryButtons.testFlag(mouse->button());
		_secondaryButtons &= mouse->buttons();
		if (secondary) {
			mouse->accept();
			return true;
		}
		if (isDown()) {
			// Finish the accepted press even if a key took over in between.
			_menu->takeMouseControl();
		}
	}
	if ((e->type() == QEvent::Paint)
		&& hasPicture()
		&& _menu->rowsPaintPictures()) {
		auto p = QPainter(this);
		paintPicture(p);
	}
	return RippleButton::eventHook(e);
}

void ItemBase::mousePressEvent(QMouseEvent *e) {
	if (!_menu->hasMouseMoved(e->globalPos())) {
		return;
	}
	RippleButton::mousePressEvent(e);
}

void ItemBase::mouseMoveEvent(QMouseEvent *e) {
	_menu->mouseMoved();
	if (!_menu->hasMouseMoved(e->globalPos())) {
		return;
	}
	const auto buttons = e->buttons() & ~_secondaryButtons;
	if (isDown()
		&& (buttons & Qt::LeftButton)
		&& !rect().contains(e->pos())) {
		_menu->handlePressedOutside(e->globalPos());
	}
	RippleButton::mouseMoveEvent(e);
}

void ItemBase::mouseReleaseEvent(QMouseEvent *e) {
	const auto pressed = isDown();
	if (!pressed) {
		// A menu opened during a press can receive just the release.
#ifdef Q_OS_UNIX
		constexpr auto kReleaseButtons = Qt::LeftButton | Qt::RightButton;
#else // Q_OS_UNIX
		constexpr auto kReleaseButtons = Qt::LeftButton;
#endif // Q_OS_UNIX
		if (!(kReleaseButtons & e->button())
			|| !_menu->hasMouseMoved(e->globalPos())
			|| !isEnabled()
			|| !rect().contains(e->pos())) {
			return;
		}
	}
	const auto guard = QPointer(this);
	const auto over = _menu->handleMouseRelease(e->globalPos(), this, e->button());
	if (!guard) {
		return;
	}
	// The grab may end at a different position than the last move.
	const auto inside = over
		&& rect().marginsRemoved(getMargins()).contains(e->pos());
	if (pressed) {
		setOver(inside, StateChangeSource::ByPress);
		if (guard) {
			RippleButton::mouseReleaseEvent(e);
		}
	} else if (inside) {
		setClicked(TriggeredSource::Mouse);
	}
}

} // namespace Ui::Menu
