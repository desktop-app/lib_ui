// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/popup_menu.h"

#include "base/platform/base_platform_info.h"
#include "base/invoke_queued.h"
#include "base/weak_qptr.h"
#include "ui/image/image_prepare.h"
#include "ui/platform/ui_platform_utility.h"
#include "ui/widgets/shadow.h"
#include "ui/widgets/popup_backdrop.h"
#include "ui/widgets/scroll_area.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/delayed_activation.h"
#include "ui/painter.h"
#include "ui/integration.h"
#include "ui/screen_reader_mode.h"
#include "base/timer.h"
#include "ui/ui_utility.h"

#include <QtGui/QtEvents>
#include <QtGui/QCursor>
#include <QtGui/QPainter>
#include <QtGui/QScreen>
#include <QtGui/QWindow>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>

#ifndef DESKTOP_APP_DISABLE_PRIVATE_QT_API
#include <qpa/qplatformwindow_p.h>
#endif // !DESKTOP_APP_DISABLE_PRIVATE_QT_API

namespace Ui {
namespace {

constexpr auto kSubmenuAimDelay = crl::time(300);

[[nodiscard]] bool PointInTriangle(
		QPoint point,
		QPoint apex,
		QPoint from,
		QPoint till) {
	const auto side = [](QPoint a, QPoint b, QPoint c) {
		return (int64(a.x()) - c.x()) * (int64(b.y()) - c.y())
			- (int64(b.x()) - c.x()) * (int64(a.y()) - c.y());
	};
	const auto first = side(point, apex, from);
	const auto second = side(point, from, till);
	const auto third = side(point, till, apex);
	const auto negative = (first < 0) || (second < 0) || (third < 0);
	const auto positive = (first > 0) || (second > 0) || (third > 0);
	return !negative || !positive;
}

struct ChildState {
	QPointer<QWidget> widget;
	bool hidden = false;
	bool transparentForMouse = false;
};

[[nodiscard]] std::vector<ChildState> MakeChildrenTransparentForMouse(
		not_null<QWidget*> parent) {
	auto result = std::vector<ChildState>();
	for (const auto child : parent->children()) {
		const auto widget = qobject_cast<QWidget*>(child);
		if (widget && !widget->isWindow()) {
			result.push_back({
				.widget = widget,
				.hidden = widget->isHidden(),
				.transparentForMouse = widget->testAttribute(
					Qt::WA_TransparentForMouseEvents),
			});
			widget->setAttribute(Qt::WA_TransparentForMouseEvents);
		}
	}
	return result;
}

void RestoreChildren(const std::vector<ChildState> &states) {
	for (const auto &state : states) {
		if (const auto widget = state.widget.data()) {
			if (widget->isHidden() != state.hidden) {
				widget->setVisible(!state.hidden);
			}
			widget->setAttribute(
				Qt::WA_TransparentForMouseEvents,
				state.transparentForMouse);
		}
	}
}

void RestoreSelectedFocus(not_null<PopupMenu*> popup) {
	if (!ScreenReaderModeActive()
		|| QApplication::activePopupWidget() != popup.get()) {
		return;
	}
	// setFocus() on a row hidden by the show animation remembers it on the
	// popup, but Qt only grants application focus once the row is visible.
	const auto item = popup->menu()->findSelectedAction();
	if (item
		&& item == popup->focusWidget()
		&& item->lastTriggeredSource() == Menu::TriggeredSource::Keyboard
		&& item->focusPolicy() != Qt::NoFocus
		&& item->isVisible()) {
		item->setFocus(Qt::PopupFocusReason);
	}
}

} // namespace

struct PopupMenu::SubmenuAim {
	explicit SubmenuAim(Fn<void()> callback) : timer(std::move(callback)) {
	}

	QPointer<Menu::ItemBase> action;
	QPoint apex;
	base::Timer timer;
	bool aiming = false;
};

PopupMenu::PopupMenu(QWidget *parent, const style::PopupMenu &st)
: RpWidget(parent)
, _st(st)
, _frame(Integration::Instance().menuFrameSizes(st))
, _roundRect(_frame.radius, _st.menu.itemBg)
, _boxShadow(_st.shadow)
, _scroll(this, st::defaultMultiSelect.scroll)
, _menu(_scroll->setOwnedWidget(
	object_ptr<PaddingWrap<Menu::Menu>>(
		_scroll.data(),
		object_ptr<Menu::Menu>(_scroll.data(), _st.menu),
		_frame.padding))->entity()) {
	init();
}

PopupMenu::PopupMenu(QWidget *parent, QMenu *menu, const style::PopupMenu &st)
: PopupMenu(parent, st) {
	menu->setParent(_menu);
	for (const auto action : menu->actions()) {
		if (action->isSeparator()) {
			addSeparator();
		} else {
			auto imported = base::make_unique_q<Menu::ImportedAction>(
				_menu,
				st.menu,
				action);
			const auto item = addAction(std::move(imported));
			if (const auto submenu = action->menu()) {
				attachSubmenu(
					item,
					base::make_unique_q<PopupMenu>(this, submenu, st));
			}
		}
	}
	menu->hide();
}

void PopupMenu::init() {
	using namespace rpl::mappers;

	Integration::Instance().forcePopupMenuHideRequests(
	) | rpl::on_next([=] {
		hideMenu(true);
	}, lifetime());

	_touchBeginCounter = Integration::Instance().touchCounterNow();

	installEventFilter(this);

	setupMenuWidget();

	setWindowFlags(Qt::WindowFlags(Qt::FramelessWindowHint)
		| Qt::BypassWindowManagerHint
		| Qt::Popup
		| Qt::NoDropShadowWindowHint);
	setMouseTracking(true);

	hide();

	style::PaletteChanged(
	) | rpl::filter([=] {
		return _backdrop && !isHidden();
	}) | rpl::on_next([=] {
		const auto kind = _backdrop->kind();
		refreshBackdrop();
		if (!_backdrop || _backdrop->kind() != kind) {
			hideMenu(true);
		} else {
			updateBackdrop(_inner, 1.);
			update();
		}
	}, lifetime());

	setAttribute(Qt::WA_NoSystemBackground, true);

	_useTransparency = Platform::TranslucentWindowsSupported();
	if (_useTransparency) {
		setAttribute(Qt::WA_TranslucentBackground, true);
	} else {
		setAttribute(Qt::WA_TranslucentBackground, false);
		setAttribute(Qt::WA_OpaquePaintEvent, true);
	}

	// Register with FocusManager before a focused row can suppress ClickFocus.
	QAccessible::queryAccessibleInterface(this);
	const auto connection = QObject::connect(
		qApp,
		&QApplication::focusChanged,
		this,
		[=] {
		const auto policy = ScreenReaderModeActive()
			? accessibilityFocusPolicy()
			: Qt::NoFocus;
		if (focusPolicy() != policy) {
			setFocusPolicy(policy);
		}
	});
	lifetime().add([=] { QObject::disconnect(connection); });
}

not_null<PopupMenu*> PopupMenu::ensureSubmenu(
		not_null<Menu::ItemBase*> action,
		const style::PopupMenu &st) {
	Assert(action->parentWidget() == _menu
		|| (_stashedContent
			&& action->parentWidget() == _stashedContent->menu));

	const auto j = _submenus.find(action);
	if (j != end(_submenus)) {
		return j->second.get();
	}
	return attachSubmenu(action, base::make_unique_q<PopupMenu>(this, st));
}

not_null<PopupMenu*> PopupMenu::attachSubmenu(
		not_null<Menu::ItemBase*> item,
		base::unique_qptr<PopupMenu> submenu) {
	const auto raw = submenu.get();
	_submenus.emplace(item, std::move(submenu));
	raw->deleteOnHide(false);
	raw->_owningAction = item.get();
	raw->shownValue(
	) | rpl::skip(1) | rpl::on_next([=] {
		if (const auto owner = raw->_owningAction.data()) {
			owner->accessibilityStateChanged({
				.collapsed = true,
				.expanded = true,
			});
		}
	}, raw->lifetime());
	connect(
		item.get(),
		&QObject::destroyed,
		raw,
		[=] { _submenus.take(item); });
	item->setSubmenu(raw);
	return raw;
}

void PopupMenu::removeSubmenu(not_null<Menu::ItemBase*> action) {
	const auto menu = _submenus.take(action);
	if (!menu) {
		return;
	}
	const auto active = (menu->get() == _activeSubmenu)
		? base::take(_activeSubmenu)
		: QPointer<PopupMenu>();
	(*menu)->_owningAction = nullptr;
	action->setSubmenu(nullptr);
	if (active) {
		active->hideMenu(true);
	}
}

void PopupMenu::checkSubmenuShow() {
	if (_activeSubmenu) {
		return;
	} else if (const auto item = _menu->findSelectedAction()) {
		if (item->lastTriggeredSource() == Menu::TriggeredSource::Mouse) {
			// Not setClicked(): the item may act on its own clicks.
			popupSubmenuFromAction({
				.action = item,
				.actionTop = item->y(),
				.source = Menu::TriggeredSource::Mouse,
			});
		}
	}
}

bool PopupMenu::seeThrough() const {
	return _backdrop && (_backdrop->kind() != PopupBackdropKind::Painted);
}

QMargins PopupMenu::shadowExtend() const {
	const auto window = _backdrop
		&& (_backdrop->kind() == PopupBackdropKind::Window);
	return window ? QMargins() : _boxShadow.extend();
}

bool PopupMenu::ownShadow() const {
	return !seeThrough() || !_additionalMenuPadding.isNull();
}

void PopupMenu::refreshBackdrop() {
	// One backdrop at a time changes the native window.
	_backdrop = nullptr;
	if (_useTransparency) {
		_backdrop = Integration::Instance().createPopupBackdrop(this);
	}
	if (_backdrop
		&& (_backdrop->kind() == PopupBackdropKind::Window)
		&& !_additionalMenuPadding.isNull()) {
		// Something else is shown there, it would be below that as well.
		_backdrop = nullptr;
	}
	_menu->setSeeThrough(_backdrop != nullptr);
	if (_stashedContent) {
		_stashedContent->menu->setSeeThrough(_backdrop != nullptr);
	}
}

void PopupMenu::updateBackdrop(const PanelAnimation::PaintState &state) {
	using Origin = PanelAnimation::Origin;
	const auto left = (_origin == Origin::TopLeft)
		|| (_origin == Origin::BottomLeft);
	const auto top = (_origin == Origin::TopLeft)
		|| (_origin == Origin::TopRight);
	const auto shown = QRect(
		left ? _inner.x() : (_inner.x() + _inner.width() - state.width),
		top ? _inner.y() : (_inner.y() + _inner.height() - state.height),
		state.width,
		state.height);
	updateBackdrop(style::rtlrect(shown, width()), state.opacity);
}

void PopupMenu::updateBackdrop(const QRect &shown, float64 opacity) {
	if (_backdrop) {
		_backdrop->update({
			.shown = shown,
			.radius = _frame.radius,
			.opacity = opacity,
			.shadow = !ownShadow(),
		});
	}
}

auto PopupMenu::prepareShowState(
		const PanelAnimation::PaintState &state) const
-> ShowState {
	return {
		.opacity = seeThrough() ? 1. : state.opacity,
		.widthProgress = state.widthProgress,
		.heightProgress = state.heightProgress,
		.appearingWidth = state.width,
		.appearingHeight = state.height,
		.appearing = true,
	};
}

void PopupMenu::validateCompositingSupport() {
	const auto line = st::lineWidth;
	const auto &additional = _additionalMenuPadding;
	if (!_useTransparency) {
		_padding = QMargins(
			std::max(line, additional.left()),
			std::max(line, additional.top()),
			std::max(line, additional.right()),
			std::max(line, additional.bottom()));
		_margins = QMargins();
	} else {
		const auto ext = shadowExtend();
		_padding = QMargins(
			std::max(ext.left(), additional.left()),
			std::max(ext.top(), additional.top()),
			std::max(ext.right(), additional.right()),
			std::max(ext.bottom(), additional.bottom()));
		_margins = _padding - (additional - _additionalMenuMargins);
	}
	Platform::SetWindowMargins(this, _margins);
	_scroll->moveToLeft(_padding.left(), _padding.top());
	handleMenuResize();
	updateRoundingOverlay();
}

void PopupMenu::updateRoundingOverlay() {
	if (!_useTransparency) {
		_roundingOverlay.destroy();
		return;
	} else if (_roundingOverlay) {
		return;
	}
	_roundingOverlay.create(this);

	sizeValue(
	) | rpl::on_next([=](QSize size) {
		_roundingOverlay->setGeometry(QRect(QPoint(), size));
	}, _roundingOverlay->lifetime());

	_roundingOverlay->paintRequest(
	) | rpl::on_next([=](QRect clip) {
		if (_inner.isEmpty()) {
			return;
		}
		auto p = QPainter(_roundingOverlay.data());
		auto hq = PainterHighQualityEnabler(p);
		p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
		_roundRect.paint(p, _inner, RectPart::AllCorners);
		if (!_grabbingForPanelAnimation && ownShadow()) {
			p.setCompositionMode(QPainter::CompositionMode_SourceOver);
			_boxShadow.paint(p, _inner, _frame.radius);
		}
	}, _roundingOverlay->lifetime());

	_roundingOverlay->setAttribute(Qt::WA_TransparentForMouseEvents);
}

void PopupMenu::handleMenuResize() {
	if (_switchState) {
		return;
	}
	auto newWidth = _padding.left() + _frame.padding.left() + _menu->width() + _frame.padding.right() + _padding.right();
	auto newHeight = _padding.top() + _frame.padding.top() + _menu->height() + _frame.padding.bottom() + _padding.bottom();
	const auto wantedHeight = newHeight - _padding.top() - _padding.bottom();
	const auto scrollHeight = _st.maxHeight
		? std::min(_st.maxHeight, wantedHeight)
		: wantedHeight;
	_scroll->resize(
		newWidth - _padding.left() - _padding.right(),
		scrollHeight);
	{
		const auto newSize = QSize(
			newWidth,
			_padding.top() + scrollHeight + _padding.bottom());
		setFixedSize(newSize);
		resize(newSize);
	}
	_inner = rect().marginsRemoved(_padding);
	if (!isHidden() && !_a_show.animating() && !_a_opacity.animating()) {
		updateBackdrop(_inner, 1.);
	}
}

not_null<Menu::ItemBase*> PopupMenu::addAction(
		base::unique_qptr<Menu::ItemBase> widget) {
	return _menu->addAction(std::move(widget));
}

not_null<Menu::Action*> PopupMenu::addAction(
		const QString &text,
		Fn<void()> callback,
		const style::icon *icon,
		const style::icon *iconOver) {
	return _menu->addAction(text, std::move(callback), icon, iconOver);
}

not_null<Menu::Action*> PopupMenu::addAction(
		const QString &text,
		std::unique_ptr<PopupMenu> submenu,
		const style::icon *icon,
		const style::icon *iconOver) {
	const auto action = _menu->addAction(text, nullptr, icon, iconOver);
	// Reparent under the menu itself (like ensureSubmenu and the QMenu
	// constructor do), so the submenu window gets this menu's window as
	// its transient parent, but keep the window flags: the single-argument
	// QWidget::setParent() resets them, which strips the Qt::Popup type set
	// in init() and demotes the submenu to a plain child widget. Such a widget
	// has no windowHandle() after createWinId(), so prepareGeometryFor() can't
	// show it.
	submenu->setParent(this, submenu->windowFlags());
	attachSubmenu(action, base::unique_qptr<PopupMenu>(submenu.release()));
	return action;
}

not_null<Menu::ItemBase*> PopupMenu::addSeparator(
		const style::MenuSeparator *st) {
	return _menu->addSeparator(st);
}

not_null<Menu::ItemBase*> PopupMenu::insertAction(
		int position,
		base::unique_qptr<Menu::ItemBase> widget) {
	return _menu->insertAction(position, std::move(widget));
}

void PopupMenu::removeAction(int position) {
	_menu->removeAction(position);
}

void PopupMenu::clearActions() {
	_menu->clearActions();
}

void PopupMenu::setTopShift(int topShift) {
	_topShift = topShift;
}

void PopupMenu::setForceWidth(int forceWidth) {
	_menu->setForceWidth(forceWidth);
	if (_stashedContent) {
		_stashedContent->menu->setForceWidth(forceWidth);
	}
}

auto PopupMenu::items() const
-> const std::vector<base::unique_qptr<Menu::ItemBase>> & {
	return _menu->items();
}

bool PopupMenu::empty() const {
	return _menu->empty();
}

void PopupMenu::paintEvent(QPaintEvent *e) {
	QPainter p(this);

	if (_a_show.animating()) {
		const auto opacity = _a_opacity.value(_hiding ? 0. : 1.);
		const auto progress = _a_show.value(1.);
		const auto state = (opacity > 0.)
			? _showAnimation->paintFrame(p, 0, 0, width(), progress, opacity)
			: PanelAnimation::PaintState();
		updateBackdrop(state);
		_showStateChanges.fire(prepareShowState(state));
	} else if (_a_opacity.animating()) {
		if (_showAnimation) {
			_showAnimation.reset();
			_showStateChanges.fire({
				.toggling = true,
			});
		}
		const auto opacity = _a_opacity.value(0.);
		updateBackdrop(_inner, opacity);
		p.setOpacity(seeThrough() ? 1. : opacity);
		p.drawPixmap(0, 0, _cache);
	} else if (_hiding || isHidden()) {
		hideFinished();
	} else if (_showAnimation) {
		updateBackdrop(_inner, 1.);
		_showAnimation->paintFrame(p, 0, 0, width(), 1., 1.);
		_showAnimation.reset();
		_showStateChanges.fire({});
		PostponeCall(this, [=] {
			const auto weak = base::make_weak(this);
			showChildren();
			if (!weak) {
				return;
			}
			_animatePhase = AnimatePhase::Shown;
			if (!weak) {
				return;
			}
			Platform::AcceptAllMouseInput(this);
			if (weak && !_hiding && !_activeSubmenu) {
				RestoreSelectedFocus(this);
			}
		});
	} else {
		updateBackdrop(_inner, 1.);
		paintBg(p);
	}
}

void PopupMenu::paintGround(QPainter &p) {
	if (!_backdrop) {
		p.fillRect(_inner, _st.menu.itemBg);
	} else if (!seeThrough()) {
		_backdrop->paint(p, { .shown = _inner, .radius = _frame.radius });
	}
}

void PopupMenu::paintBg(QPainter &p) {
	if (_backdrop) {
		paintGround(p);
	} else if (!_useTransparency) {
		p.fillRect(0, 0, width() - _padding.right(), _padding.top(), _st.shadowFallback);
		p.fillRect(width() - _padding.right(), 0, _padding.right(), height() - _padding.bottom(), _st.shadowFallback);
		p.fillRect(_padding.left(), height() - _padding.bottom(), width() - _padding.left(), _padding.bottom(), _st.shadowFallback);
		p.fillRect(0, _padding.top(), _padding.left(), height() - _padding.top(), _st.shadowFallback);
	}
}

void PopupMenu::handleActivated(const Menu::CallbackData &data) {
	if (data.source != TriggeredSource::Mouse || _submenus.empty()) {
		return;
	} else if (!popupSubmenuFromAction(data)) {
		clearSubmenuAim();
		if (const auto currentSubmenu = base::take(_activeSubmenu)) {
			currentSubmenu->hideMenu(true);
		}
	}
}

not_null<PopupMenu::SubmenuAim*> PopupMenu::submenuAim() {
	if (!_submenuAim) {
		_submenuAim = std::make_unique<SubmenuAim>([=] {
			if (isHidden() || _hiding) {
				return;
			}
			// Pointer stopped while aiming, let hovered item win.
			_submenuAim->aiming = false;
			_menu->setMouseSelectionFrozen(false);
			_menu->handleMouseMove(_menu->lastMouseGlobal());
		});
		watchMouseMoves();
	}
	return _submenuAim.get();
}

void PopupMenu::watchMouseMoves() {
	_menu->setMouseMovedCallback([=](QPoint globalPosition) {
		handleMouseMoved(globalPosition);
	});
}

void PopupMenu::handleMouseMoved(QPoint globalPosition) {
	if (_parent
		&& QRect(mapToGlobal(_inner.topLeft()), _inner.size()).contains(
			globalPosition)) {
		// Pointer reached this submenu, not aiming at it anymore.
		_parent->clearSubmenuAim();
	}
	if (!_activeSubmenu || !_submenuAim) {
		return;
	}
	const auto aim = _submenuAim.get();
	const auto owner = aim->action.data();
	if (owner
		&& owner->parentWidget() == _menu
		&& QRect(owner->mapToGlobal(QPoint()), owner->size()).contains(
			globalPosition)) {
		aim->apex = globalPosition;
		aim->aiming = true;
		aim->timer.cancel();
		_menu->setMouseSelectionFrozen(false);
	} else if (aim->aiming
		&& !QGuiApplication::mouseButtons()
		&& insideSubmenuAim(globalPosition)) {
		_menu->setMouseSelectionFrozen(true);
		aim->timer.callOnce(kSubmenuAimDelay);
	} else {
		clearSubmenuAim();
	}
}

bool PopupMenu::insideSubmenuAim(QPoint position) const {
	const auto submenu = QRect(
		_activeSubmenu->mapToGlobal(_activeSubmenu->inner().topLeft()),
		_activeSubmenu->inner().size());
	if (submenu.isEmpty()) {
		return false;
	}
	const auto mine = QRect(mapToGlobal(_inner.topLeft()), _inner.size());
	const auto opensRight = (submenu.center().x() >= mine.center().x());
	const auto edge = opensRight ? submenu.left() : submenu.right();
	const auto beyond = opensRight
		? (position.x() >= edge)
		: (position.x() <= edge);
	if (beyond && !mine.contains(position)) {
		// Menus overlap by shadow width, last pixels belong to this menu.
		// Compositor owned positions may overlap much more than that.
		return (position.y() >= submenu.top())
			&& (position.y() <= submenu.bottom());
	}
	return PointInTriangle(
		position,
		_submenuAim->apex,
		QPoint(edge, submenu.top()),
		QPoint(edge, submenu.bottom()));
}

void PopupMenu::clearSubmenuAim() {
	if (_submenuAim) {
		_submenuAim->aiming = false;
		_submenuAim->timer.cancel();
		_menu->setMouseSelectionFrozen(false);
	}
}

void PopupMenu::handleTriggered(const Menu::CallbackData &data) {
	if (!popupSubmenuFromAction(data)) {
		const auto weak = QPointer(this);
		const auto item = QPointer(data.action);
		_triggering = true;
		if (!data.preventClose) {
			hideMenu();
		}
		if (item) {
			item->trigger();
		}
		if (weak) {
			_triggering = false;
			if (_deleteLater) {
				_deleteLater = false;
				deleteLater();
			}
		}
	}
}

bool PopupMenu::showSubmenuFromKeyboard(
		not_null<Menu::ItemBase*> item) {
	if (!item->isEnabled() || item->isDisabled()) {
		return false;
	}
	// Opening a submenu must not trigger the item's own click handlers.
	return popupSubmenuFromAction({
		.action = item,
		.actionTop = item->y(),
		.source = Menu::TriggeredSource::Keyboard,
	});
}

bool PopupMenu::popupSubmenuFromAction(const Menu::CallbackData &data) {
	if (!data.action) {
		return false;
	}
	if (const auto i = _submenus.find(data.action); i != end(_submenus)) {
		const auto submenu = i->second.get();
		if (_activeSubmenu != submenu) {
			popupSubmenu(data.action, submenu, data.actionTop, data.source);
		}
		return true;
	}
	return false;
}

void PopupMenu::popupSubmenu(
		not_null<Menu::ItemBase*> action,
		not_null<PopupMenu*> submenu,
		int actionTop,
		TriggeredSource source) {
	clearSubmenuAim();
	if (auto currentSubmenu = base::take(_activeSubmenu)) {
		currentSubmenu->hideMenu(true);
	}
	if (submenu) {
		const auto padding = _useTransparency
			? shadowExtend()
			: QMargins(st::lineWidth, 0, st::lineWidth, 0);
		QPoint p(_inner.x() + (style::RightToLeft() ? padding.right() : (_inner.width() - padding.left())), _inner.y() + actionTop);
		_activeSubmenu = submenu;
		_activeSubmenu->menu()->clearSelection();
		_activeSubmenu->setAccessibleName(action->accessibilityName());
		if (_activeSubmenu->prepareGeometryFor(
				geometry().topLeft() + p,
				this,
				action,
				source)) {
			// showPrepared() reaches the platform window, deep enough for
			// the owner to destroy us from inside it.
			const auto weak = base::make_weak(this);
			_activeSubmenu->showPrepared(source);
			if (!weak) {
				return;
			}
			_menu->setChildShownAction(action);
			const auto aim = submenuAim();
			aim->action = action;
			aim->aiming = (source == TriggeredSource::Mouse);
			aim->apex = _menu->lastMouseGlobal();
		} else {
			_activeSubmenu = nullptr;
		}
	}
}

void PopupMenu::forwardKeyPress(not_null<QKeyEvent*> e) {
	if (!handleKeyPress(e->key())) {
		_menu->handleKeyPress(e);
	}
}

bool PopupMenu::handleKeyPress(int key) {
	// Keyboard takes over, pending mouse aim must not switch items.
	clearSubmenuAim();
	for (auto menu = this; menu; menu = menu->_parent) {
		menu->_menu->setInputSource(TriggeredSource::Keyboard);
	}
	if (_activeSubmenu) {
		_activeSubmenu->handleKeyPress(key);
		return true;
	} else if (key == Qt::Key_Escape) {
		hideMenu(_parent ? true : false);
		return true;
	} else if (key == (style::RightToLeft() ? Qt::Key_Right : Qt::Key_Left)) {
		if (_parent) {
			hideMenu(true);
			return true;
		}
	} else if (key == (style::RightToLeft() ? Qt::Key_Left : Qt::Key_Right)) {
		if (const auto item = _menu->findSelectedAction()) {
			return showSubmenuFromKeyboard(item);
		}
	}
	return false;
}

void PopupMenu::handleMouseMove(QPoint globalPosition) {
	if (_parent) {
		_parent->forwardMouseMove(globalPosition);
	}
}

void PopupMenu::handleMousePress(QPoint globalPosition) {
	if (_parent) {
		_parent->forwardMousePress(globalPosition);
	} else {
		hideMenu();
	}
}

void PopupMenu::handleMouseRelease(QPoint globalPosition) {
	if (_parent) {
		_parent->forwardMouseRelease(globalPosition);
	} else {
		hideMenu();
	}
}

void PopupMenu::focusOutEvent(QFocusEvent *e) {
	if (!InFocusChain(this)) {
		hideMenu();
	}
}

void PopupMenu::hideEvent(QHideEvent *e) {
	if (_deleteOnHide) {
		if (_triggering) {
			_deleteLater = true;
		} else {
			deleteLater();
		}
	}
}

void PopupMenu::keyPressEvent(QKeyEvent *e) {
	forwardKeyPress(e);
}

void PopupMenu::mouseMoveEvent(QMouseEvent *e) {
	forwardMouseMove(e->globalPos());
}

void PopupMenu::mousePressEvent(QMouseEvent *e) {
	// Mouse presses, synthesized from touch events,
	// should be ignored, if the touch, that caused
	// them, started before the menu was created.
	if (e->source() != Qt::MouseEventSynthesizedBySystem
		|| (Integration::Instance().touchCounterNow()
			> _touchBeginCounter)) {
		forwardMousePress(e->globalPos());
	}
}

bool PopupMenu::eventFilter(QObject *o, QEvent *e) {
	const auto type = e->type();
	if (type == QEvent::TouchBegin
		|| type == QEvent::TouchUpdate
		|| type == QEvent::TouchEnd) {
		if (o == windowHandle() && isActiveWindow()) {
			e->setAccepted(
				_touchForward.handle(this, static_cast<QTouchEvent*>(e)));
			return e->isAccepted();
		}
	}
	return false;
}

bool PopupMenu::focusNextPrevChild(bool next) {
	return !_refreshingAnimationCache && RpWidget::focusNextPrevChild(next);
}

void PopupMenu::hideMenu(bool fast) {
	if (isHidden() || (_hiding && !fast)) {
		return;
	}
	if (_parent && !_a_opacity.animating()) {
		_parent->childHiding(this);
	}
	if (fast) {
		hideFast();
	} else {
		hideAnimated();
		if (_parent) {
			_parent->hideMenu();
		}
	}
	if (_activeSubmenu) {
		_activeSubmenu->hideMenu(fast);
	}
}

void PopupMenu::childHiding(PopupMenu *child) {
	if (_activeSubmenu && _activeSubmenu == child) {
		_activeSubmenu = nullptr;
	}
	if (!_activeSubmenu) {
		clearSubmenuAim();
		if (_submenuAim) {
			_submenuAim->action = nullptr;
		}
		_menu->setChildShownAction(nullptr);
	}
	if (!_hiding && !isHidden()) {
		raise();
		activateWindow();
	}
}

void PopupMenu::setOrigin(PanelAnimation::Origin origin) {
	_origin = _forcedOrigin.value_or(origin);
}

void PopupMenu::setForcedOrigin(PanelAnimation::Origin origin) {
	_forcedOrigin = origin;
}

void PopupMenu::setForcedVerticalOrigin(VerticalOrigin origin) {
	_forcedVerticalOrigin = origin;
}

void PopupMenu::setAdditionalMenuPadding(
		QMargins padding,
		QMargins margins) {
	Expects(padding.left() >= margins.left()
		&& padding.right() >= margins.right()
		&& padding.top() >= margins.top()
		&& padding.bottom() >= margins.bottom());

	if (_additionalMenuPadding != padding
		|| _additionalMenuMargins != margins) {
		_additionalMenuPadding = padding;
		_additionalMenuMargins = margins;
		_roundingOverlay.destroy();
	}
}

void PopupMenu::showAnimated(PanelAnimation::Origin origin) {
	setOrigin(origin);
	showStarted();
}

void PopupMenu::hideAnimated() {
	if (isHidden() || _hiding) {
		return;
	}
	if (!_keepingDelayedActivationPaused) {
		_keepingDelayedActivationPaused = true;
		KeepDelayedActivationPaused(true);
	}
	startOpacityAnimation(true);
}

void PopupMenu::hideFast() {
	if (isHidden()) return;

	_a_opacity.stop();
	hideFinished();
}

void PopupMenu::hideFinished() {
	_hiding = false;
	_a_show.stop();
	_cache = QPixmap();
	_animatePhase = AnimatePhase::Hidden;
	if (!isHidden()) {
		hide();
	}
}

void PopupMenu::prepareCache() {
	if (_a_opacity.animating()) return;

	auto showAnimation = base::take(_a_show);
	auto showAnimationData = base::take(_showAnimation);
	if (showAnimation.animating()) {
		_showStateChanges.fire({});
	}
	showChildren();
	_cache = GrabWidget(this);
	_showAnimation = base::take(showAnimationData);
	_a_show = base::take(showAnimation);
	if (_a_show.animating()) {
		fireCurrentShowState();
	}
}

void PopupMenu::startOpacityAnimation(bool hiding) {
	if (!_useTransparency) {
		_a_opacity.stop();
		_hiding = hiding;
		if (_hiding) {
			InvokeQueued(this, [=] {
				if (_hiding) {
					hideFinished();
				}
			});
		} else {
			update();
		}
		return;
	}
	_hiding = false;
	prepareCache();
	_hiding = hiding;
	_animatePhase = hiding
		? AnimatePhase::StartHide
		: AnimatePhase::StartShow;
	hideChildren();
	_a_opacity.start(
		[=] { opacityAnimationCallback(); },
		_hiding ? 1. : 0.,
		_hiding ? 0. : 1.,
		_st.duration);
}

void PopupMenu::showStarted() {
	if (isHidden()) {
		// Same as in showPrepared(): show() can end with this menu gone.
		const auto weak = base::make_weak(this);
		show();
		if (weak) {
			startShowAnimation();
		}
		return;
	} else if (!_hiding) {
		return;
	}
	startOpacityAnimation(false);
}

void PopupMenu::refreshAnimationCache() {
	if (isHidden()) {
		return;
	} else if (!_showAnimation && !_a_opacity.animating()) {
		update();
		return;
	}
	_refreshingAnimationCache = true;
	const auto children = MakeChildrenTransparentForMouse(this);
	if (_showAnimation) {
		prepareShowAnimation();
	}
	if (_a_opacity.animating()) {
		auto opacityAnimation = base::take(_a_opacity);
		const auto hiding = base::take(_hiding);
		prepareCache();
		_hiding = hiding;
		_a_opacity = base::take(opacityAnimation);
	}
	RestoreChildren(children);
	_refreshingAnimationCache = false;
	update();
}

void PopupMenu::prepareShowAnimation() {
	auto opacityAnimation = base::take(_a_opacity);
	showChildren();
	auto cache = grabForPanelAnimation();
	_a_opacity = base::take(opacityAnimation);

	const auto pixelRatio = style::DevicePixelRatio();
	_showAnimationStyle = _st.animation;
	if (!_appear.empty()) {
		auto &st = _showAnimationStyle;
		st.startWidth = st.startHeight = _appear.startScale;
		st.widthDuration = st.heightDuration = 1.;
		st.opacityDuration = std::min(
			_appear.fadeDuration / float64(_appear.duration),
			1.);
	}
	_showAnimation = std::make_unique<PanelAnimation>(
		_showAnimationStyle,
		_origin);
	if (!_appear.empty()) {
		_showAnimation->setCurveWithoutSweep(_appear.curve);
	}
	_showAnimation->setSeeThrough(seeThrough());
	_showAnimation->setSkipShadow(!ownShadow());
	_showAnimation->setFinalImage(std::move(cache), QRect(_inner.topLeft() * pixelRatio, _inner.size() * pixelRatio), _frame.radius);
	if (_useTransparency) {
		_showAnimation->setCornerMasks(Images::CornersMask(_frame.radius));
	} else {
		_showAnimation->setSkipShadow(true);
	}
	_showAnimation->start();
}

void PopupMenu::startShowAnimation() {
	if (!_useTransparency) {
		_a_show.stop();
		update();
		return;
	}
	if (!_a_show.animating()) {
		_appear = Integration::Instance().menuAppearMotion();
		prepareShowAnimation();
	}
	_animatePhase = AnimatePhase::StartShow;
	hideChildren();
	_a_show.start(
		[this] { showAnimationCallback(); },
		0.,
		1.,
		_appear.empty() ? _st.showDuration : int(_appear.duration));
	fireCurrentShowState();
}

void PopupMenu::fireCurrentShowState() {
	const auto state = _showAnimation->computeState(
		_a_show.value(1.),
		_a_opacity.value(1.));
	updateBackdrop(state);
	_showStateChanges.fire(prepareShowState(state));
}

void PopupMenu::opacityAnimationCallback() {
	update();
	if (!_a_opacity.animating()) {
		if (_hiding) {
			hideFinished();
		} else {
			const auto weak = base::make_weak(this);
			showChildren();
			if (!weak) {
				return;
			}
			_animatePhase = AnimatePhase::Shown;
			if (weak && !_hiding && !_activeSubmenu) {
				RestoreSelectedFocus(this);
			}
		}
	}
}

void PopupMenu::showAnimationCallback() {
	update();
}

QImage PopupMenu::grabForPanelAnimation() {
	SendPendingMoveResizeEvents(this);
	const auto pixelRatio = style::DevicePixelRatio();
	auto result = QImage(size() * pixelRatio, QImage::Format_ARGB32_Premultiplied);
	result.setDevicePixelRatio(pixelRatio);
	result.fill(Qt::transparent);
	{
		QPainter p(&result);
		_grabbingForPanelAnimation = true;
		paintGround(p);
		for (const auto child : children()) {
			if (const auto widget = qobject_cast<QWidget*>(child)) {
				// Submenus are windows of their own, they are not a part
				// of what this menu paints, and their pos() is meaningless
				// in our coordinates.
				if (!widget->isWindow()) {
					RenderWidget(p, widget, widget->pos());
				}
			}
		}
		_grabbingForPanelAnimation = false;
	}
	return result;
}

void PopupMenu::deleteOnHide(bool del) {
	_deleteOnHide = del;
}

QPoint PopupMenu::ConstrainToParentScreen(
		not_null<PopupMenu*> menu,
		QPoint globalPos) {
	auto result = globalPos;
	if (const auto parent = menu->parentWidget()) {
		if (const auto parentScreen = parent->window()->screen()) {
			const auto r = parentScreen->availableGeometry();
			if (!r.contains(result)) {
				result.setX(std::clamp(result.x(), r.left(), r.right()));
				result.setY(std::clamp(result.y(), r.top(), r.bottom()));
			}
		}
	}
	return result;
}

void PopupMenu::popup(const QPoint &p) {
	popup(p, TriggeredSource::Mouse);
}

void PopupMenu::popup(const QPoint &p, TriggeredSource source) {
	if (!empty() && prepareGeometryFor(p, nullptr, nullptr, source)) {
		showPrepared(source);
		return;
	}
	_hiding = false;
	_a_opacity.stop();
	_a_show.stop();
	_cache = QPixmap();
	hide();
	if (_deleteOnHide) {
		deleteLater();
	}
}

void PopupMenu::popupPrepared() {
	showPrepared(TriggeredSource::Mouse);
}

PanelAnimation::Origin PopupMenu::preparedOrigin() const {
	return _origin;
}

QMargins PopupMenu::preparedPadding() const {
	return _padding;
}



QMargins PopupMenu::additionalMenuPadding() const {
	return _additionalMenuPadding;
}

QMargins PopupMenu::additionalMenuMargins() const {
	return _additionalMenuMargins;
}

QMargins PopupMenu::preparedMargins() const {
	return _margins;
}

bool PopupMenu::useTransparency() const {
	return _useTransparency;
}

int PopupMenu::scrollTop() const {
	return _scroll->scrollTop();
}

rpl::producer<int> PopupMenu::scrollTopValue() const {
	return _scroll->scrollTopValue();
}

rpl::producer<PopupMenu::ShowState> PopupMenu::showStateValue() const {
	return _showStateChanges.events();
}

bool PopupMenu::prepareGeometryFor(const QPoint &p) {
	return prepareGeometryFor(p, nullptr, nullptr, TriggeredSource::Mouse);
}

bool PopupMenu::prepareGeometryFor(
		const QPoint &p,
		PopupMenu *parent,
		QWidget *parentActionWidget,
		TriggeredSource source) {
	_menu->setInputSource(source);
	if (_clearLastSeparator) {
		_menu->clearLastSeparator();
		for (const auto &[action, submenu] : _submenus) {
			submenu->menu()->clearLastSeparator();
		}
	}

	_menu->prepareToShow();

	_parent = parent;
	if (_parent) {
		watchMouseMoves();
	}
	const auto screen = QGuiApplication::screenAt(p);

	createWinId();
	windowHandle()->removeEventFilter(this);
	windowHandle()->installEventFilter(this);
	if (_parent) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
		setScreen(_parent->screen());
#else // Qt >= 6.0.0
		windowHandle()->setScreen(_parent->screen());
#endif // Qt < 6.0.0
	} else if (screen) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
		setScreen(screen);
#else // Qt >= 6.0.0
		windowHandle()->setScreen(screen);
#endif // Qt < 6.0.0
	}
	refreshBackdrop();
	validateCompositingSupport();

	using Origin = PanelAnimation::Origin;
	auto origin = Origin::TopLeft;
	const auto forceLeft = _forcedOrigin
		&& (*_forcedOrigin == Origin::TopLeft
			|| *_forcedOrigin == Origin::BottomLeft);
	const auto forceTop = (_forcedVerticalOrigin
		&& (*_forcedVerticalOrigin == VerticalOrigin::Top))
		|| (_forcedOrigin
			&& (*_forcedOrigin == Origin::TopLeft
				|| *_forcedOrigin == Origin::TopRight));
	const auto forceRight = _forcedOrigin
		&& (*_forcedOrigin == Origin::TopRight
			|| *_forcedOrigin == Origin::BottomRight);
	const auto forceBottom = (_forcedVerticalOrigin
		&& (*_forcedVerticalOrigin == VerticalOrigin::Bottom))
		|| (_forcedOrigin
			&& (*_forcedOrigin == Origin::BottomLeft
				|| *_forcedOrigin == Origin::BottomRight));
	auto w = p - QPoint(
		std::max(
			_additionalMenuPadding.left() - shadowExtend().left(),
			0),
		_padding.top() - _topShift);
	const auto submenuShift = !_parent
		? QPoint()
		: style::RightToLeft()
		? QPoint(-_frame.submenuShift.x(), _frame.submenuShift.y())
		: _frame.submenuShift;
	w += submenuShift;
	auto r = screen ? screen->availableGeometry() : QRect();
#if QT_VERSION >= QT_VERSION_CHECK(6, 11, 0) && defined QT_FEATURE_wayland && QT_CONFIG(wayland) && !defined DESKTOP_APP_DISABLE_PRIVATE_QT_API
	using namespace QNativeInterface::Private;
	if (const auto native
			= windowHandle()->nativeInterface<QWaylandWindow>()) {
		const auto padding = _additionalMenuPadding - _additionalMenuMargins;
		base::take(r);
		if (_parent) {
			// we must have an action to position the submenu around
			Assert(parentActionWidget != nullptr);
			native->setParentControlGeometry(
				QRect(
					parentActionWidget->mapTo(
						parentActionWidget->window(),
						QPoint()),
					parentActionWidget->size())
				+ _frame.padding);
		} else if (padding.top()) {
			// provide the compositor with a range for flip_y so it uses
			// the cursor point instead of the padding's top point
			native->setParentControlGeometry(
				QRect(
					p
						- parentWidget()->window()->pos()
						- QPoint(padding.left(), padding.top()),
					QSize(1, padding.top())));
			windowHandle()->setProperty(
				"_q_waylandPopupAnchor",
				QVariant::fromValue(Qt::TopEdge | Qt::LeftEdge));
		}
		native->setExtendedWindowType(_parent
			? QWaylandWindow::SubMenu
			: QWaylandWindow::Menu);
	}
#endif // Qt >= 6.11.0 && wayland && !DESKTOP_APP_DISABLE_PRIVATE_QT_API
	const auto parentWidth = _parent ? _parent->inner().width() : 0;
	if (style::RightToLeft()) {
		const auto badLeft = !r.isNull() && w.x() - width() < r.x() - _margins.left();
		if (forceRight || (badLeft && !forceLeft)) {
			if (_parent && (r.isNull() || w.x() + parentWidth - _margins.left() - _margins.right() + width() - _margins.right() <= r.x() + r.width())) {
				w.setX(w.x() + parentWidth - _margins.left() - _margins.right() - 2 * submenuShift.x());
			} else {
				w.setX(r.x() - _margins.left());
			}
		} else {
			w.setX(w.x() - width());
		}
	} else {
		const auto badLeft = !r.isNull() && w.x() + width() - _margins.right() > r.x() + r.width();
		if (forceRight || (badLeft && !forceLeft)) {
			if (_parent && (r.isNull() || w.x() - parentWidth + _margins.left() + _margins.right() - width() + _margins.right() >= r.x() - _margins.left())) {
				w.setX(w.x() + _margins.left() + _margins.right() - parentWidth - width() + _margins.left() + _margins.right() - 2 * submenuShift.x());
			} else {
				w.setX(p.x() - width() + std::max(
					_additionalMenuPadding.right() - shadowExtend().right(),
					0));
			}
			origin = PanelAnimation::Origin::TopRight;
		}
	}
	const auto badTop = !r.isNull() && w.y() + height() - _margins.bottom() > r.y() + r.height();
	if (forceBottom || (badTop && !forceTop)) {
		if (_parent) {
			w.setY(r.y() + r.height() - height() + _margins.bottom());
		} else {
			w.setY(p.y() - height() + _margins.bottom());
			origin = (origin == PanelAnimation::Origin::TopRight)
				? PanelAnimation::Origin::BottomRight
				: PanelAnimation::Origin::BottomLeft;
		}
	}
	if (!r.isNull()) {
		if (w.x() + width() - _margins.right() > r.x() + r.width()) {
			w.setX(r.x() + r.width() + _margins.right() - width());
		}
		if (w.x() + _margins.left() < r.x()) {
			w.setX(r.x() - _margins.left());
		}
		if (w.y() + height() - _margins.bottom() > r.y() + r.height()) {
			w.setY(r.y() + r.height() + _margins.bottom() - height());
		}
		if (w.y() + _margins.top() < r.y()) {
			w.setY(r.y() - _margins.top());
		}
	}
	move(w);

	setOrigin(origin);
	return true;
}

void PopupMenu::showPrepared(TriggeredSource source) {
	startShowAnimation();

	const auto weak = base::make_weak(this);
	if (::Platform::IsWindows()) {
		ForceFullRepaintSync(this);
		if (!weak) {
			return;
		}
	}
	// show() goes all the way into the platform window, deep enough for the
	// owner to destroy this menu from inside it - a QCocoaWindow freed inside
	// its own setVisible() is the reported shape - so nothing below may touch
	// the menu without checking that it is still there.
	show();
	if (!weak) {
		return;
	}
	Platform::ShowOverAll(this);
	raise();
	activateWindow();
	if (Ui::ScreenReaderModeActive()) {
		_menu->setShowSource(TriggeredSource::Keyboard);
		if (weak && !_hiding && !_activeSubmenu) {
			RestoreSelectedFocus(this);
		}
	} else {
		_menu->setShowSource(source);
	}
}

void PopupMenu::setClearLastSeparator(bool clear) {
	_clearLastSeparator = clear;
}


void PopupMenu::finishSwitchAnimation() {
	if (!_switchState) {
		return;
	}
	const auto positionShift = _switchState->positionShift;
	const auto baseY = _switchState->baseY;
	_switchState->overlay.destroy();
	_switchState.reset();
	_scroll->show();
	handleMenuResize();
	if (positionShift) {
		move(x(), baseY + positionShift);
	}
}

void PopupMenu::setupMenuWidget() {
	const auto paddingWrap = static_cast<PaddingWrap<Menu::Menu>*>(
		_menu->parentWidget());

	_menu->setSeeThrough(_backdrop != nullptr);

	paddingWrap->paintRequest(
	) | rpl::filter([=] {
		return !_backdrop;
	}) | rpl::on_next([=](QRect clip) {
		const auto top = clip.intersected(
			QRect(0, 0, paddingWrap->width(), _frame.padding.top()));
		const auto bottom = clip.intersected(QRect(
			0,
			paddingWrap->height() - _frame.padding.bottom(),
			paddingWrap->width(),
			_frame.padding.bottom()));
		auto p = QPainter(paddingWrap);
		if (!top.isEmpty()) {
			p.fillRect(top, _st.menu.itemBg);
		}
		if (!bottom.isEmpty()) {
			p.fillRect(bottom, _st.menu.itemBg);
		}
	}, paddingWrap->lifetime());

	rpl::combine(
		_scroll->scrollTopValue(),
		_scroll->heightValue(),
		_menu->heightValue()
	) | rpl::on_next([=](int scrollTop, int scrollHeight, int) {
		const auto scrollBottom = scrollTop + scrollHeight;
		paddingWrap->setVisibleTopBottom(scrollTop, scrollBottom);
	}, paddingWrap->lifetime());

	_menu->scrollToRequests(
	) | rpl::on_next([=](ScrollToRequest request) {
		_scroll->scrollTo({
			request.ymin ? (_frame.padding.top() + request.ymin) : 0,
			(request.ymax == _menu->height()
				? paddingWrap->height()
				: (_frame.padding.top() + request.ymax)),
		});
	}, _menu->lifetime());

	_menu->resizesFromInner(
	) | rpl::on_next([=] {
		handleMenuResize();
	}, _menu->lifetime());
	_menu->setActivatedCallback([this](const Menu::CallbackData &data) {
		handleActivated(data);
	});
	_menu->setTriggeredCallback([this](const Menu::CallbackData &data) {
		handleTriggered(data);
	});
	_menu->setKeyPressDelegate([this](int key) {
		return handleKeyPress(key);
	});
	_menu->setMouseMoveDelegate([this](QPoint globalPosition) {
		handleMouseMove(globalPosition);
	});
	_menu->setMousePressDelegate([this](QPoint globalPosition) {
		handleMousePress(globalPosition);
	});
	_menu->setMouseReleaseDelegate([this](QPoint globalPosition) {
		handleMouseRelease(globalPosition);
	});
}

void PopupMenu::swapWithStashed() {
	Assert(_stashedContent != nullptr);

	// Take current content out of scroll.
	auto currentWrap = _scroll->takeWidget<QWidget>();
	auto currentMenu = _menu;

	// Restore stashed content into scroll.
	// Subscriptions and delegates are still alive on the stashed widgets.
	_scroll->setOwnedWidget(std::move(_stashedContent->wrap));
	_menu = _stashedContent->menu;

	// Stash current content.
	_stashedContent->wrap = std::move(currentWrap);
	_stashedContent->menu = currentMenu;
	_menu->prepareToShow();

	// _submenus stays shared — items from both pages use it.
}

void PopupMenu::stashContent(Fn<void(not_null<PopupMenu*>)> fillNew) {
	if (_switchState) {
		_switchState->animation.stop();
		_switchState->overlay.destroy();
		_switchState.reset();
		_scroll->show();
	}

	// Stash current content. _submenus stays shared.
	_stashedContent = std::make_unique<StashedContent>(StashedContent{
		.wrap = _scroll->takeWidget<QWidget>(),
		.menu = _menu,
	});

	// Create new menu in scroll.
	auto wrap = object_ptr<PaddingWrap<Menu::Menu>>(
		_scroll.data(),
		object_ptr<Menu::Menu>(_scroll.data(), _st.menu),
		_frame.padding);
	_menu = wrap->entity();
	_scroll->setOwnedWidget(std::move(wrap));
	setupMenuWidget();

	// Fill new page.
	fillNew(this);

	// Equalize widths between stashed and new page.
	const auto maxWidth = std::max(
		_menu->width(),
		_stashedContent->menu->width());
	_menu->setForceWidth(maxWidth);
	_stashedContent->menu->setForceWidth(maxWidth);

	handleMenuResize();
}

void PopupMenu::swapStashed(SwitchDirection direction) {
	if (!_stashedContent) {
		return;
	}
	if (_switchState && _switchState->animation.animating()) {
		const auto raw = _switchState.get();
		const auto progress = raw->animation.value(1.);
		raw->animation.stop();

		swapWithStashed();

		std::swap(raw->oldSnapshot, raw->newSnapshot);
		std::swap(raw->fromScrollHeight, raw->toScrollHeight);
		raw->baseY = y();
		raw->positionShift = computePositionShift(raw->toScrollHeight);
		raw->direction = direction;
		startSwitchAnimation(raw, 1. - progress);
		return;
	}
	if (_switchState) {
		_switchState->overlay.destroy();
		_switchState.reset();
		_scroll->show();
		handleMenuResize();
	}

	SendPendingMoveResizeEvents(this);
	const auto oldPixmap = GrabWidget(_menu);
	const auto scrollWidth = _scroll->width();
	const auto oldScrollHeight = _scroll->height();

	// Swap widgets.
	swapWithStashed();
	SendPendingMoveResizeEvents(_menu);

	const auto newPixmap = GrabWidget(_menu);
	const auto newMenuHeight = _menu->height();
	const auto wantedHeight = _frame.padding.top()
		+ newMenuHeight
		+ _frame.padding.bottom();
	const auto newScrollHeight = _st.maxHeight
		? std::min(_st.maxHeight, wantedHeight)
		: wantedHeight;

	_switchState = std::make_unique<SwitchState>();
	_switchState->direction = direction;
	_switchState->fromScrollHeight = oldScrollHeight;
	_switchState->oldSnapshot = oldPixmap;
	_switchState->newSnapshot = newPixmap;
	_switchState->toScrollHeight = newScrollHeight;

	_scroll->hide();

	// Resize popup to max(old, new) height once upfront instead of
	// calling setFixedSize/resize on every frame. Per-frame resizing of
	// translucent top-level windows can cause compositor jitter on macOS.
	// The visual height transition is achieved by animating _inner and
	// clipping the overlay; the extra transparent area is invisible.
	const auto maxScrollHeight = std::max(oldScrollHeight, newScrollHeight);
	{
		const auto maxSize = QSize(
			_padding.left() + scrollWidth + _padding.right(),
			_padding.top() + maxScrollHeight + _padding.bottom());
		setFixedSize(maxSize);
		resize(maxSize);
	}

	_switchState->baseY = y();
	_switchState->positionShift = computePositionShift(newScrollHeight);
	_inner = QRect(
		_padding.left(),
		_padding.top(),
		scrollWidth,
		oldScrollHeight);

	const auto raw = _switchState.get();
	raw->overlay.create(this);
	raw->overlay->setAttribute(Qt::WA_TransparentForMouseEvents);
	raw->overlay->move(_padding.left(), _padding.top());
	raw->overlay->resize(scrollWidth, oldScrollHeight);
	raw->overlay->show();
	if (_roundingOverlay) {
		_roundingOverlay->raise();
	}

	const auto scrollPadding = _frame.padding;

	raw->overlay->paintRequest(
	) | rpl::on_next([=](QRect clip) {
		if (!_switchState || _switchState.get() != raw) {
			return;
		}
		if (!raw->overlay->width() || !raw->overlay->height()) {
			return;
		}
		auto p = QPainter(raw->overlay.data());
		if (!_backdrop) {
			p.fillRect(raw->overlay->rect(), _st.menu.itemBg);
		}

		const auto progress = raw->animation.value(1.);
		const auto dir = (raw->direction == SwitchDirection::LeftToRight)
			? 1
			: -1;
		const auto shift = anim::interpolate(0, scrollWidth, progress);

		p.drawPixmap(
			scrollPadding.left() - dir * shift,
			scrollPadding.top(),
			raw->oldSnapshot);
		p.drawPixmap(
			scrollPadding.left() + dir * (scrollWidth - shift),
			scrollPadding.top(),
			raw->newSnapshot);
	}, raw->overlay->lifetime());

	startSwitchAnimation(raw, 0.);
}

void PopupMenu::startSwitchAnimation(
		not_null<SwitchState*> raw,
		float64 from) {
	const auto scrollWidth = raw->overlay->width();
	raw->animation.start([=] {
		if (!_switchState || _switchState.get() != raw) {
			return;
		}
		const auto progress = raw->animation.value(1.);
		const auto h = anim::interpolate(
			raw->fromScrollHeight,
			raw->toScrollHeight,
			progress);

		if (raw->positionShift) {
			const auto shift = anim::interpolate(
				0,
				raw->positionShift,
				progress);
			move(x(), raw->baseY + shift);
		}

		raw->overlay->resize(scrollWidth, h);
		raw->overlay->update();

		_inner = QRect(
			_padding.left(),
			_padding.top(),
			scrollWidth,
			h);
		updateBackdrop(_inner, 1.);
		update();

		if (!raw->animation.animating()) {
			PostponeCall(this, [=] {
				if (_switchState.get() == raw) {
					finishSwitchAnimation();
				}
			});
		}
	}, from, 1., _st.showDuration * (1. - from), anim::sineInOut);
}

bool PopupMenu::hasStashedContent() const {
	return _stashedContent != nullptr;
}

int PopupMenu::computePositionShift(int targetScrollHeight) const {
	const auto screen = QGuiApplication::screenAt(
		QPoint(x() + width() / 2, y() + height() / 2));
	if (!screen) {
		return 0;
	}
	const auto r = screen->availableGeometry();
	const auto targetH = _padding.top()
		+ targetScrollHeight
		+ _padding.bottom();
	auto targetY = y();
	if (targetY + targetH - _margins.bottom() > r.y() + r.height()) {
		targetY = r.y() + r.height() + _margins.bottom() - targetH;
	}
	if (targetY + _margins.top() < r.y()) {
		targetY = r.y() - _margins.top();
	}
	return targetY - y();
}

Qt::FocusPolicy PopupMenu::accessibilityFocusPolicy() {
	// A click on a disabled row would otherwise move focus to the popup.
	const auto focus = QApplication::focusWidget();
	const auto onRow = focus
		&& focus->window() == this
		&& dynamic_cast<Menu::ItemBase*>(focus);
	return onRow
		? Qt::NoFocus
		: Qt::ClickFocus;
}

RpWidget *PopupMenu::accessibilityParent() const {
	return _owningAction
		? _owningAction.data()
		: qobject_cast<RpWidget*>(parentWidget());
}

PopupMenu::~PopupMenu() {
	_stashedContent.reset();
	for (const auto &[action, submenu] : base::take(_submenus)) {
		delete submenu;
	}
	if (const auto parent = parentWidget()) {
		const auto focused = QApplication::focusWidget();
		if (_reactivateParent
			&& focused != nullptr
			&& Ui::InFocusChain(parent->window())) {
			ActivateWindowDelayed(parent);
		}
	}
	if (_keepingDelayedActivationPaused) {
		KeepDelayedActivationPaused(false);
	}
	if (_destroyedCallback) {
		_destroyedCallback();
	}
}

QPoint ContextMenuPosition(
		not_null<QWidget*> anchor,
		not_null<QContextMenuEvent*> e) {
	return ContextMenuPosition(anchor, e, anchor->rect());
}

QPoint ContextMenuPosition(
		not_null<QWidget*> anchor,
		not_null<QContextMenuEvent*> e,
		QRect rect) {
	return (e->reason() == QContextMenuEvent::Keyboard)
		? anchor->mapToGlobal(rect.center())
		: QCursor::pos();
}

} // namespace Ui
