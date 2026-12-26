// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "base/object_ptr.h"
#include "base/unique_qptr.h"
#include "ui/effects/animations.h"
#include "ui/effects/appear_motion.h"
#include "ui/effects/panel_animation.h"
#include "ui/widgets/menu/menu_action.h"
#include "ui/widgets/shadow.h"
#include "ui/round_rect.h"
#include "ui/rp_widget.h"
#include "ui/ui_touch_forward.h"

#include "styles/style_widgets.h"

class QMenu;

namespace style {
struct MenuSeparator;
} // namespace style

namespace Ui {

class PopupBackdrop;
class ScrollArea;

class PopupMenu : public RpWidget {
public:
	enum class VerticalOrigin {
		Top,
		Bottom,
	};

	enum class AnimatePhase {
		Hidden,
		StartShow,
		Shown,
		StartHide,
	};

	enum class SwitchDirection {
		LeftToRight,
		RightToLeft,
	};

	PopupMenu(QWidget *parent, const style::PopupMenu &st = st::defaultPopupMenu);
	PopupMenu(QWidget *parent, QMenu *menu, const style::PopupMenu &st = st::defaultPopupMenu);
	~PopupMenu();

	QAccessible::Role accessibilityRole() override {
		return QAccessible::Role::PopupMenu;
	}
	Qt::FocusPolicy accessibilityFocusPolicy() override;
	RpWidget *accessibilityParent() const override;

	[[nodiscard]] const style::PopupMenu &st() const {
		return _st;
	}
	[[nodiscard]] QRect inner() const {
		return _inner;
	}
	[[nodiscard]] rpl::producer<AnimatePhase> animatePhaseValue() const {
		return _animatePhase.value();
	}

	not_null<Menu::ItemBase*> addAction(
		base::unique_qptr<Menu::ItemBase> widget);
	not_null<Menu::Action*> addAction(
		const QString &text,
		Fn<void()> callback,
		const style::icon *icon = nullptr,
		const style::icon *iconOver = nullptr);
	not_null<Menu::Action*> addAction(
		const QString &text,
		std::unique_ptr<PopupMenu> submenu,
		const style::icon *icon = nullptr,
		const style::icon *iconOver = nullptr);
	not_null<Menu::ItemBase*> addSeparator(
		const style::MenuSeparator *st = nullptr);
	not_null<Menu::ItemBase*> insertAction(
		int position,
		base::unique_qptr<Menu::ItemBase> widget);
	void removeAction(int position);
	void clearActions();

	[[nodiscard]] auto items() const
		-> const std::vector<base::unique_qptr<Menu::ItemBase>> &;
	[[nodiscard]] not_null<PopupMenu*> ensureSubmenu(
		not_null<Menu::ItemBase*> action,
		const style::PopupMenu &st);
	void removeSubmenu(not_null<Menu::ItemBase*> action);
	bool showSubmenuFromKeyboard(not_null<Menu::ItemBase*> item);
	void checkSubmenuShow();
	bool empty() const;

	void deleteOnHide(bool del);
	void popup(const QPoint &p);
	void popup(const QPoint &p, Menu::TriggeredSource source);
	[[nodiscard]] static QPoint ConstrainToParentScreen(
		not_null<PopupMenu*> menu,
		QPoint globalPos);
	bool prepareGeometryFor(const QPoint &p);
	void popupPrepared();
	void hideMenu(bool fast = false);
	void refreshAnimationCache();
	void setTopShift(int topShift);
	void setForceWidth(int forceWidth);
	void setForcedOrigin(PanelAnimation::Origin origin);
	void setForcedVerticalOrigin(VerticalOrigin origin);
	void setAdditionalMenuPadding(QMargins padding, QMargins margins);
	[[nodiscard]] QMargins additionalMenuPadding() const;
	[[nodiscard]] QMargins additionalMenuMargins() const;

	[[nodiscard]] PanelAnimation::Origin preparedOrigin() const;
	[[nodiscard]] QMargins preparedPadding() const;
	[[nodiscard]] QMargins preparedMargins() const;
	[[nodiscard]] bool useTransparency() const;

	[[nodiscard]] int scrollTop() const;
	[[nodiscard]] rpl::producer<int> scrollTopValue() const;

	void setDestroyedCallback(Fn<void()> callback) {
		_destroyedCallback = std::move(callback);
	}
	void discardParentReActivate() {
		_reactivateParent = false;
	}

	[[nodiscard]] not_null<Menu::Menu*> menu() const {
		return _menu;
	}

	struct ShowState {
		float64 opacity = 1.;
		float64 widthProgress = 1.;
		float64 heightProgress = 1.;
		int appearingWidth = 0;
		int appearingHeight = 0;
		bool appearing = false;
		bool toggling = false;
	};
	[[nodiscard]] rpl::producer<ShowState> showStateValue() const;

	void setClearLastSeparator(bool clear);

	void stashContent(Fn<void(not_null<PopupMenu*>)> fillNew);
	void swapStashed(SwitchDirection direction);
	[[nodiscard]] bool hasStashedContent() const;

protected:
	void paintEvent(QPaintEvent *e) override;
	void focusOutEvent(QFocusEvent *e) override;
	void hideEvent(QHideEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;

	bool eventFilter(QObject *o, QEvent *e) override;
	bool focusNextPrevChild(bool next) override;

private:
	struct SubmenuAim;

	void paintBg(QPainter &p);
	void paintGround(QPainter &p);
	void hideFast();
	void setOrigin(PanelAnimation::Origin origin);
	void showAnimated(PanelAnimation::Origin origin);
	void hideAnimated();

	QImage grabForPanelAnimation();
	void prepareShowAnimation();
	void startShowAnimation();
	void startOpacityAnimation(bool hiding);
	void prepareCache();
	void childHiding(PopupMenu *child);

	void showAnimationCallback();
	void opacityAnimationCallback();

	void init();

	void finishSwitchAnimation();

	void hideFinished();
	void showStarted();
	void fireCurrentShowState();

	using TriggeredSource = Menu::TriggeredSource;
	void validateCompositingSupport();
	void handleMenuResize();
	void handleActivated(const Menu::CallbackData &data);
	void handleTriggered(const Menu::CallbackData &data);
	void forwardKeyPress(not_null<QKeyEvent*> e);
	bool handleKeyPress(int key);
	void forwardMouseMove(QPoint globalPosition) {
		_menu->handleMouseMove(globalPosition);
	}
	void handleMouseMove(QPoint globalPosition);
	void forwardMousePress(QPoint globalPosition) {
		_menu->handleMousePress(globalPosition);
	}
	void handleMousePress(QPoint globalPosition);
	void forwardMouseRelease(QPoint globalPosition) {
		_menu->handleMouseRelease(globalPosition);
	}
	void handleMouseRelease(QPoint globalPosition);

	not_null<PopupMenu*> attachSubmenu(
		not_null<Menu::ItemBase*> item,
		base::unique_qptr<PopupMenu> submenu);
	bool popupSubmenuFromAction(const Menu::CallbackData &data);
	void popupSubmenu(
		not_null<Menu::ItemBase*> action,
		not_null<PopupMenu*> submenu,
		int actionTop,
		TriggeredSource source);
	[[nodiscard]] not_null<SubmenuAim*> submenuAim();
	[[nodiscard]] bool insideSubmenuAim(QPoint position) const;
	void watchMouseMoves();
	void handleMouseMoved(QPoint globalPosition);
	void clearSubmenuAim();
	bool prepareGeometryFor(
		const QPoint &p,
		PopupMenu *parent,
		QWidget *parentActionWidget,
		TriggeredSource source);
	void showPrepared(TriggeredSource source);
	void updateRoundingOverlay();

	void refreshBackdrop();
	void updateBackdrop(const PanelAnimation::PaintState &state);
	void updateBackdrop(const QRect &shown, float64 opacity);
	[[nodiscard]] bool seeThrough() const;
	[[nodiscard]] QMargins shadowExtend() const;
	[[nodiscard]] bool ownShadow() const;
	[[nodiscard]] ShowState prepareShowState(
		const PanelAnimation::PaintState &state) const;

	const style::PopupMenu &_st;
	const Menu::FrameSizes _frame;

	RoundRect _roundRect;
	BoxShadow _boxShadow;
	std::unique_ptr<PopupBackdrop> _backdrop;
	object_ptr<ScrollArea> _scroll;
	not_null<Menu::Menu*> _menu;
	object_ptr<RpWidget> _roundingOverlay = { nullptr };

	base::flat_map<
		not_null<Menu::ItemBase*>,
		base::unique_qptr<PopupMenu>> _submenus;

	PopupMenu *_parent = nullptr;
	QPointer<Menu::ItemBase> _owningAction;

	QRect _inner;
	QMargins _padding;
	QMargins _margins;
	QMargins _additionalMenuPadding;
	QMargins _additionalMenuMargins;

	QPointer<PopupMenu> _activeSubmenu;

	// Filled in only while a submenu of this menu is shown.
	std::unique_ptr<SubmenuAim> _submenuAim;

	std::optional<VerticalOrigin> _forcedVerticalOrigin;
	PanelAnimation::Origin _origin = PanelAnimation::Origin::TopLeft;
	std::optional<PanelAnimation::Origin> _forcedOrigin;
	AppearMotion _appear;
	style::PanelAnimation _showAnimationStyle;
	std::unique_ptr<PanelAnimation> _showAnimation;
	Animations::Simple _a_show;
	rpl::event_stream<ShowState> _showStateChanges;
	rpl::variable<AnimatePhase> _animatePhase = AnimatePhase::Hidden;

	bool _useTransparency = true;
	bool _hiding = false;
	QPixmap _cache;
	Animations::Simple _a_opacity;

	bool _deleteOnHide = true;
	bool _triggering = false;
	bool _deleteLater = false;
	bool _reactivateParent = true;
	bool _grabbingForPanelAnimation = false;
	bool _refreshingAnimationCache = false;

	TouchForward _touchForward;
	int _touchBeginCounter = 0;
	int _topShift = 0;
	bool _clearLastSeparator = true;
	bool _keepingDelayedActivationPaused = false;

	Fn<void()> _destroyedCallback;

	struct StashedContent {
		object_ptr<QWidget> wrap = { nullptr };
		not_null<Menu::Menu*> menu;
	};
	std::unique_ptr<StashedContent> _stashedContent;

	void setupMenuWidget();
	void swapWithStashed();
	[[nodiscard]] int computePositionShift(int targetScrollHeight) const;

	struct SwitchState {
		QPixmap oldSnapshot;
		QPixmap newSnapshot;
		object_ptr<RpWidget> overlay = { nullptr };
		Animations::Simple animation;
		int fromScrollHeight = 0;
		int toScrollHeight = 0;
		int positionShift = 0;
		int baseY = 0;
		SwitchDirection direction = SwitchDirection::LeftToRight;
	};
	std::unique_ptr<SwitchState> _switchState;
	void startSwitchAnimation(not_null<SwitchState*> raw, float64 from);

};

// Where to show a context menu for the given event: at the mouse cursor for
// a mouse-invoked one, on the anchor for a keyboard-invoked one - the mouse
// may sit nowhere near the control then (or outside the window altogether),
// and the position Qt puts into the keyboard event is no help either, it is
// synthesized from the input method rect, which plain controls leave empty.
// The rect is in the anchor's coordinates and defaults to its whole area -
// pass one to anchor on a painted element inside the anchor widget.
[[nodiscard]] QPoint ContextMenuPosition(
	not_null<QWidget*> anchor,
	not_null<QContextMenuEvent*> e);
[[nodiscard]] QPoint ContextMenuPosition(
	not_null<QWidget*> anchor,
	not_null<QContextMenuEvent*> e,
	QRect rect);

} // namespace Ui
