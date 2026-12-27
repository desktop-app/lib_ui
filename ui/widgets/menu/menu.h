// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "base/unique_qptr.h"
#include "ui/rp_widget.h"
#include "ui/widgets/menu/menu_common.h"

namespace Ui {
struct ScrollToRequest;
} // namespace Ui

namespace style {
struct Menu;
struct MenuSeparator;
} // namespace style

namespace st {
extern const style::Menu &defaultMenu;
} // namespace st

namespace Ui::Menu {

class Action;
class ItemBase;
class RippleAnimation;
class Surface;

class Menu : public RpWidget {
public:
	Menu(QWidget *parent, const style::Menu &st = st::defaultMenu);
	~Menu();

	[[nodiscard]] const style::Menu &st() const {
		return _st;
	}

	not_null<ItemBase*> addAction(base::unique_qptr<ItemBase> widget);
	not_null<Action*> addAction(
		const QString &text,
		Fn<void()> callback,
		const style::icon *icon = nullptr,
		const style::icon *iconOver = nullptr);
	not_null<ItemBase*> addSeparator(
		const style::MenuSeparator *st = nullptr);
	not_null<ItemBase*> insertAction(
		int position,
		base::unique_qptr<ItemBase> widget);
	void removeAction(int position);
	void clearActions();
	void clearLastSeparator();
	void finishAnimating();

	// Before the first show, a grab for the show animation included.
	void prepareToShow();
	[[nodiscard]] bool hasSurface() const;
	[[nodiscard]] bool rowsPaintPictures() const;

	// Something else is seen behind the rows, nothing fills it then.
	void setSeeThrough(bool seeThrough);
	[[nodiscard]] bool seeThrough() const {
		return _seeThrough;
	}

	void rowsChanged();

	bool empty() const;

	void clearSelection();

	// Global position of the last mouse event over this menu.
	[[nodiscard]] QPoint lastMouseGlobal() const;
	void setLastMouseGlobal(QPoint position);
	void setMouseMovedCallback(Fn<void(QPoint globalPosition)> callback) {
		_mouseMovedCallback = std::move(callback);
	}

	// While frozen mouse moves don't change the selected item.
	[[nodiscard]] bool mouseSelectionFrozen() const {
		return _mouseSelectionFrozen;
	}
	void setMouseSelectionFrozen(bool frozen) {
		_mouseSelectionFrozen = frozen;
	}

	void setChildShownAction(ItemBase *item);
	void setInputSource(TriggeredSource source);
	void setShowSource(TriggeredSource source);
	void setForceWidth(int forceWidth);

	[[nodiscard]] auto items() const
		-> const std::vector<base::unique_qptr<ItemBase>> &;

	void setActivatedCallback(Fn<void(const CallbackData &data)> callback) {
		_activatedCallback = std::move(callback);
	}
	void setTriggeredCallback(Fn<void(const CallbackData &data)> callback) {
		_triggeredCallback = std::move(callback);
	}

	[[nodiscard]] ItemBase *findSelectedAction() const;

	void setKeyPressDelegate(Fn<bool(int key)> delegate) {
		_keyPressDelegate = std::move(delegate);
	}
	void handleKeyPress(not_null<QKeyEvent*> e);

	void setMouseMoveDelegate(Fn<void(QPoint globalPosition)> delegate) {
		_mouseMoveDelegate = std::move(delegate);
	}
	void handleMouseMove(QPoint globalPosition);

	void setMousePressDelegate(Fn<void(QPoint globalPosition)> delegate) {
		_mousePressDelegate = std::move(delegate);
	}
	void handleMousePress(QPoint globalPosition);

	void setMouseReleaseDelegate(Fn<void(QPoint globalPosition)> delegate) {
		_mouseReleaseDelegate = std::move(delegate);
	}
	// Returns whether the release should click the original pressed row.
	bool handleMouseRelease(
		QPoint globalPosition,
		ItemBase *pressedItem = nullptr,
		Qt::MouseButton button = Qt::LeftButton);

	void handlePressedOutside(QPoint globalPosition);

	void setSelected(int selected, bool isMouseSelection);

	[[nodiscard]] bool hasMouseMoved(const QPoint &globalPosition) const;
	[[nodiscard]] bool acceptMouseHover(QPoint globalPosition);
	bool takeMouseControl();
	void mouseMoved();

	[[nodiscard]] rpl::producer<> resizesFromInner() const;
	[[nodiscard]] rpl::producer<ScrollToRequest> scrollToRequests() const;

protected:
	void showEvent(QShowEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;

private:
	enum class MouseState : uchar {
		Opening,
		KeyboardSelection,
		Active,
	};

	void updateSelected(QPoint globalPosition);
	void init();

	void clearMouseSelection();

	void itemPressed(TriggeredSource source);

	[[nodiscard]] int recountWidth() const;
	[[nodiscard]] int recountHeight() const;
	void resizeFromInner(int w, int h);

	[[nodiscard]] QRect visibleRect() const;
	void visibleTopBottomUpdated(
		int visibleTop,
		int visibleBottom) override;

	const style::Menu &_st;
	const RowSizes _sizes;
	std::optional<QPoint> _lastMouseGlobal;
	Fn<void(QPoint globalPosition)> _mouseMovedCallback;
	bool _mouseSelectionFrozen = false;
	bool _seeThrough = false;

	Fn<void(const CallbackData &data)> _activatedCallback;
	Fn<void(const CallbackData &data)> _triggeredCallback;
	Fn<bool(int key)> _keyPressDelegate;
	Fn<void(QPoint globalPosition)> _mouseMoveDelegate;
	Fn<void(QPoint globalPosition)> _mousePressDelegate;
	Fn<void(QPoint globalPosition)> _mouseReleaseDelegate;

	std::vector<base::unique_qptr<ItemBase>> _items;
	std::unique_ptr<Surface> _surface;
	bool _surfaceAsked = false;

	int _forceWidth = 0;
	int _visibleTop = 0;
	int _visibleBottom = 0;
	bool _lastSelectedByMouse = false;
	bool _pressedOutside = false;
	MouseState _mouseState = MouseState::Opening;

	int _motions = 0;
	QPoint _mousePopupPosition;

	QPointer<ItemBase> _childShownAction;

	rpl::event_stream<> _resizesFromInner;
	rpl::event_stream<ScrollToRequest> _scrollToRequests;

};

} // namespace Ui::Menu
