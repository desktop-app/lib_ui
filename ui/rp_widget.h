// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "base/unique_qptr.h"
#include "ui/style/style_core_direction.h"

#include <rpl/event_stream.h>
#include <rpl/map.h>
#include <rpl/variable.h>
#include <rpl/distinct_until_changed.h>

#include <QtWidgets/QWidget>
#include <QtCore/QPointer>
#include <QtGui/QtEvents>
#include <QAccessible>

namespace Ui::Accessible {
struct Items;
} // namespace Ui::Accessible

namespace Ui {

class RpWidget;

void ToggleChildrenVisibility(not_null<QWidget*> widget, bool visible);

void ResizeFitChild(
	not_null<RpWidget*> parent,
	not_null<RpWidget*> child,
	int heightMin = 0);

// Rewire the visual Tab order of every container above this widget that keeps
// one - for a Tab-focusable widget created or replaced deeper in the tree than
// those containers watch. See RpWidget::setVisualTabOrder.
void RefreshVisualTabOrder(not_null<QWidget*> widget);

template <typename Widget, typename Traits>
class RpWidgetBase;

class RpWidgetWrap {
public:
	virtual ~RpWidgetWrap() = default;

	[[nodiscard]] virtual QWidget *rpWidget() = 0;
	[[nodiscard]] virtual const QWidget *rpWidget() const = 0;

	[[nodiscard]] rpl::producer<not_null<QEvent*>> events() const;
	// Existing subscriptions to geometryValue(), sizeValue(), heightValue(),
	// widthValue(), positionValue(), leftValue(), and topValue() are fed by
	// delivered move/resize events. While hidden, a geometry change may leave
	// the last emitted value unchanged until pending events are delivered.
	// Use naturalWidthValue() for width maintained by setNaturalWidth() when
	// that value must emit synchronously while hidden.
	[[nodiscard]] rpl::producer<QRect> geometryValue() const;
	[[nodiscard]] rpl::producer<QSize> sizeValue() const;
	[[nodiscard]] rpl::producer<int> heightValue() const;
	[[nodiscard]] rpl::producer<int> widthValue() const;
	[[nodiscard]] rpl::producer<QPoint> positionValue() const;
	[[nodiscard]] rpl::producer<int> leftValue() const;
	[[nodiscard]] rpl::producer<int> topValue() const;
	[[nodiscard]] virtual rpl::producer<int> desiredHeightValue() const;
	[[nodiscard]] rpl::producer<bool> shownValue() const;
	[[nodiscard]] rpl::producer<not_null<QScreen*>> screenValue() const;
	[[nodiscard]] rpl::producer<qreal> dpiValue() const;
	[[nodiscard]] rpl::producer<qreal> dprValue() const;
	[[nodiscard]] rpl::producer<bool> windowActiveValue() const;
	[[nodiscard]] rpl::producer<QRect> paintRequest() const;
	void paintOn(Fn<void(QPainter&)> callback);
	[[nodiscard]] rpl::producer<> alive() const;
	[[nodiscard]] rpl::producer<> death() const;
	[[nodiscard]] rpl::producer<> macWindowDeactivateEvents() const;
	[[nodiscard]] rpl::producer<WId> winIdValue() const;

	[[nodiscard]] virtual QMargins getMargins() const;
	[[nodiscard]] bool externalWidthWasSet() const;

	// Get the size of the widget as it should be.
	// Negative return value means no default width.
	[[nodiscard]] int naturalWidth() const;
	[[nodiscard]] rpl::producer<int> naturalWidthValue() const;
	void setNaturalWidth(int value);

	// Resizes content and counts natural widget height for the desired width.
	virtual int resizeGetHeight(int newWidth) {
		return heightNoMargins();
	}

	[[nodiscard]] QRect rectNoMargins() const {
		return rpWidget()->rect().marginsRemoved(getMargins());
	}

	[[nodiscard]] int widthNoMargins() const {
		return rectNoMargins().width();
	}

	[[nodiscard]] int heightNoMargins() const {
		return rectNoMargins().height();
	}

	[[nodiscard]] int bottomNoMargins() const {
		const auto g = rpWidget()->geometry().marginsRemoved(getMargins());
		return g.y() + g.height();
	}

	[[nodiscard]] QSize sizeNoMargins() const {
		return rectNoMargins().size();
	}

	template <typename Error, typename Generator>
	void showOn(rpl::producer<bool, Error, Generator> &&shown) {
		std::move(
			shown
		) | rpl::on_next([this](bool visible) {
			callSetVisible(visible);
		}, lifetime());
	}

	[[nodiscard]] rpl::lifetime &lifetime();

protected:
	bool handleEvent(QEvent *event);
	virtual bool eventHook(QEvent *event) = 0;

private:
	template <typename Widget, typename Traits>
	friend class RpWidgetBase;

	static constexpr auto kNaturalWidthAny = uint32(0x7FFFFFFF);

	struct EventStreams {
		rpl::event_stream<not_null<QEvent*>> events;
		rpl::event_stream<QRect> geometry;
		rpl::event_stream<QRect> paint;
		rpl::event_stream<bool> shown;
		rpl::event_stream<not_null<QScreen*>> screen;
		rpl::event_stream<qreal> dpr;
		rpl::event_stream<int> naturalWidthChanges;
		rpl::event_stream<bool> windowActive;
		rpl::event_stream<WId> winId;
		rpl::event_stream<> alive;
		uint32 naturalWidth : 31 = kNaturalWidthAny;
		uint32 externalWidthWasSet : 1 = 0;
	};
	struct Initer {
		Initer(QWidget *parent, bool setZeroGeometry);
		~Initer();

		mutable std::unique_ptr<Accessible::Items> accessibleItems;
	};

	virtual void callSetVisible(bool visible) = 0;
	virtual void callResizeToNaturalWidth() = 0;

	void visibilityChangedHook(bool wasVisible, bool nowVisible);
	[[nodiscard]] EventStreams &eventStreams() const;

	mutable std::unique_ptr<EventStreams> _eventStreams;
	rpl::lifetime _lifetime;

};

struct RpWidgetDefaultTraits {
	static constexpr bool kSetZeroGeometry = true;
};

template <typename Widget, typename Traits = RpWidgetDefaultTraits>
class RpWidgetBase : public Widget, public RpWidgetWrap {
	using Self = RpWidgetBase<Widget, Traits>;

public:
	using Widget::Widget;

	~RpWidgetBase() {
		base::take(_lifetime);
		base::take(_eventStreams);
	}

	void hideChildren() {
		Ui::ToggleChildrenVisibility(this, false);
	}
	void showChildren() {
		Ui::ToggleChildrenVisibility(this, true);
	}

	void moveToLeft(int x, int y, int outerw = 0) {
		auto margins = getMargins();
		x -= margins.left();
		y -= margins.top();
		Widget::move(
			(style::RightToLeft()
				? ((outerw > 0
					? outerw
					: Widget::parentWidget()->width())
					- x
					- Widget::width())
				: x),
			y);
	}
	void moveToRight(int x, int y, int outerw = 0) {
		auto margins = getMargins();
		x -= margins.right();
		y -= margins.top();
		Widget::move(
			(style::RightToLeft()
				? x
				: ((outerw > 0
					? outerw
					: Widget::parentWidget()->width())
					- x
					- Widget::width())),
			y);
	}
	void setGeometryToLeft(const QRect &r, int outerw = 0) {
		setGeometryToLeft(r.x(), r.y(), r.width(), r.height(), outerw);
	}
	void setGeometryToLeft(int x, int y, int w, int h, int outerw = 0) {
		auto margins = getMargins();
		x -= margins.left();
		y -= margins.top();
		w -= margins.left() - margins.right();
		h -= margins.top() - margins.bottom();
		Widget::setGeometry(
			(style::RightToLeft()
				? ((outerw > 0
					? outerw
					: Widget::parentWidget()->width()) - x - w)
				: x),
			y,
			w,
			h);
	}
	void setGeometryToRight(const QRect &r, int outerw = 0) {
		setGeometryToRight(r.x(), r.y(), r.width(), r.height(), outerw);
	}
	void setGeometryToRight(int x, int y, int w, int h, int outerw = 0) {
		auto margins = getMargins();
		x -= margins.right();
		y -= margins.top();
		w -= margins.left() - margins.right();
		h -= margins.top() - margins.bottom();
		Widget::setGeometry(
			(style::RightToLeft()
				? x
				: ((outerw > 0
					? outerw
					: Widget::parentWidget()->width()) - x - w)),
			y,
			w,
			h);
	}
	[[nodiscard]] QPoint myrtlpoint(int x, int y) const {
		return style::rtlpoint(x, y, Widget::width());
	}
	[[nodiscard]] QPoint myrtlpoint(const QPoint point) const {
		return style::rtlpoint(point, Widget::width());
	}
	[[nodiscard]] QRect myrtlrect(int x, int y, int w, int h) const {
		return style::rtlrect(x, y, w, h, Widget::width());
	}
	[[nodiscard]] QRect myrtlrect(const QRect &rect) const {
		return style::rtlrect(rect, Widget::width());
	}
	void rtlupdate(const QRect &rect) {
		Widget::update(myrtlrect(rect));
	}
	void rtlupdate(int x, int y, int w, int h) {
		Widget::update(myrtlrect(x, y, w, h));
	}

	[[nodiscard]] QPoint mapFromGlobal(const QPoint &point) const {
		return Widget::mapFromGlobal(point);
	}
	[[nodiscard]] QPoint mapToGlobal(const QPoint &point) const {
		return Widget::mapToGlobal(point);
	}
	[[nodiscard]] QRect mapFromGlobal(const QRect &rect) const {
		return QRect(mapFromGlobal(rect.topLeft()), rect.size());
	}
	[[nodiscard]] QRect mapToGlobal(const QRect &rect) const {
		return QRect(mapToGlobal(rect.topLeft()), rect.size());
	}

	[[nodiscard]] QWidget *rpWidget() final {
		return this;
	}
	[[nodiscard]] const QWidget *rpWidget() const final {
		return this;
	}
	void setVisible(bool visible) final {
		auto wasVisible = !this->isHidden();
		setVisibleHook(visible);
		visibilityChangedHook(wasVisible, !this->isHidden());
	}

	// Count new height for width=newWidth and resize to it.
	void resizeToWidth(int newWidth, bool internal = false) {
		if (!internal) {
			eventStreams().externalWidthWasSet = 1;
		}
		const auto margins = getMargins();
		const auto fullWidth = margins.left() + newWidth + margins.right();
		const auto fullHeight = margins.top()
			+ resizeGetHeight(newWidth)
			+ margins.bottom();
		const auto newSize = QSize(fullWidth, fullHeight);
		if (newSize != Widget::size()) {
			Widget::resize(newSize);
			Widget::update();
		}
	}

protected:
	bool event(QEvent *event) final {
		return handleEvent(event);
	}
	bool eventHook(QEvent *event) override {
		return Widget::event(event);
	}
	virtual void setVisibleHook(bool visible) {
		Widget::setVisible(visible);
	}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	void enterEvent(QEnterEvent *e) final {
		if (auto parent = rparent()) {
			parent->leaveToChildEvent(e, this);
		}
		return enterEventHook(e);
	}
#else // Qt >= 6.0.0
	void enterEvent(QEvent *e) final {
		if (auto parent = rparent()) {
			parent->leaveToChildEvent(e, this);
		}
		return enterEventHook(static_cast<QEnterEvent*>(e));
	}
#endif // Qt < 6.0.0
	virtual void enterEventHook(QEnterEvent *e) {
		return Widget::enterEvent(e);
	}

	void leaveEvent(QEvent *e) final {
		if (auto parent = rparent()) {
			parent->enterFromChildEvent(e, this);
		}
		return leaveEventHook(e);
	}
	virtual void leaveEventHook(QEvent *e) {
		return Widget::leaveEvent(e);
	}

	[[nodiscard]] Accessible::Items &accessibleItems() const {
		if (!_initer.accessibleItems) {
			_initer.accessibleItems = std::make_unique<Accessible::Items>();
		}
		return *_initer.accessibleItems;
	}

private:
	void callSetVisible(bool visible) final {
		Self::setVisible(visible); // Save one virtual method invocation.
	}
	void callResizeToNaturalWidth() final {
		const auto natural = naturalWidth();
		resizeToWidth((natural >= 0) ? natural : widthNoMargins(), true);
	}

	[[nodiscard]] RpWidget *rparent() {
		return qobject_cast<RpWidget*>(Widget::parentWidget());
	}

	Initer _initer = { this, Traits::kSetZeroGeometry };

	friend class RpWidget;

};

// Add required fields from QAccessible::State when necessary.
// Don't forget to amend the AccessibilityState::writeTo implementation.
// This one allows universal initialization, like { .checkable = true }.
// The "x of y" of a child of a list, painted or a real widget, reported to
// a screen reader as PositionInSet / SizeOfSet: the 1-based position of the
// child within the set of its siblings and the size of that set. A zero
// position means the child is not one of the set, like a divider row
// between the items or a separator of a menu.
struct AccessibilitySetPosition {
	int position = 0;
	int size = 0;
};

struct AccessibilityState {
	bool checkable : 1 = false;
	bool checked : 1 = false;
	bool extSelectable : 1 = false;
	bool multiSelectable : 1 = false;
	bool pressed : 1 = false;
	bool readOnly : 1 = false;
	bool selectable : 1 = false;
	bool selected : 1 = false;
	bool collapsed : 1 = false;
	bool expandable : 1 = false;
	bool expanded : 1 = false;

	void writeTo(QAccessible::State &state);
};

// Numeric value of a control that picks a point on a range (e.g. a slider).
struct AccessibilityValueRange {
	double current = 0.;
	double minimum = 0.;
	double maximum = 0.;
	double step = 1.;
};

class RpWidget : public RpWidgetBase<QWidget> {
	// The Q_OBJECT meta info is used for qobject_cast above!
	Q_OBJECT

public:
	explicit RpWidget(QWidget *parent = nullptr);
	virtual ~RpWidget();

	// Resize to minimum of natural width and available width.
	void resizeToNaturalWidth(int newWidth) {
		const auto natural = naturalWidth();
		resizeToWidth((natural >= 0)
			? std::min(newWidth, natural)
			: newWidth);
	}

	// Updates the area that is visible inside the scroll container.
	void setVisibleTopBottom(int visibleTop, int visibleBottom) {
		const auto max = std::max(height(), 0);
		visibleTopBottomUpdated(
			std::clamp(visibleTop, 0, max),
			std::clamp(visibleBottom, 0, max));
	}

	[[nodiscard]] virtual QAccessibleInterface *accessibilityCreate();
	[[nodiscard]] virtual QAccessible::Role accessibilityRole();
	[[nodiscard]] virtual Qt::FocusPolicy accessibilityFocusPolicy();
	[[nodiscard]] virtual QString accessibilityName();
	void accessibilityNameChanged();
	[[nodiscard]] virtual QString accessibilityDescription();
	void accessibilityDescriptionChanged();
	[[nodiscard]] virtual AccessibilityState accessibilityState() const;
	void accessibilityStateChanged(AccessibilityState changes);
	[[nodiscard]] virtual QString accessibilityValue() const;
	// Announces a new value: the text, and on Windows also the number of a
	// control that reports an accessibilityValueRange().
	void accessibilityValueChanged();

	// Numeric range value of a slider-like control. nullopt (the default)
	// means the widget exposes no range; a widget returning one gets
	// QAccessibleValueInterface, which the platform maps to a range value
	// pattern so a screen reader can read and change the number.
	[[nodiscard]] virtual std::optional<AccessibilityValueRange> accessibilityValueRange() const;
	// The platform may deliver the new value on a background thread.
	virtual void accessibilitySetValue(double value);
	// A message a screen reader speaks as it is, without a focus change:
	// the emoji just inserted while the focus stays in the panel, say.
	// Assertive interrupts what is being spoken, polite waits for it.
	void accessibilityAnnounce(const QString &message, bool assertive = false);
	[[nodiscard]] virtual QStringList accessibilityActionNames();
	virtual void accessibilityDoAction(const QString &name);
	[[nodiscard]] virtual int accessibilityChildCount() const;

	// Real child widgets in accessibility (visual) order, when it differs from
	// the QObject child order (e.g. a reorderable VerticalLayout). Empty means
	// use the default QWidget enumeration.
	[[nodiscard]] virtual std::vector<not_null<QWidget*>> accessibilityChildWidgets() const;

	// Orientation of an ordered container (e.g. a list), exposed to UIA so a
	// screen reader can announce a horizontal/vertical arrangement. nullopt (the
	// default) means the widget reports no orientation.
	[[nodiscard]] virtual std::optional<Qt::Orientation> accessibilityOrientation() const;

	// Opt-in for a single-selection list whose accessible focus tracks its
	// selected item: the accessible wrapper exposes QAccessibleSelectionInterface
	// and forwards container SetFocus/focusChild to the selected child. Default
	// false - a plain list (e.g. message history, which keeps focus and selection
	// separate) must not get this behaviour just from reporting the List role.
	[[nodiscard]] virtual bool accessibilitySelectionList() const;

	[[nodiscard]] virtual RpWidget *accessibilityParent() const;
	[[nodiscard]] virtual QAccessibleInterface* accessibilityChildInterface(int index) const;
	[[nodiscard]] virtual QString accessibilityChildName(int index) const;
	void accessibilityChildNameChanged(int index);
	[[nodiscard]] virtual QString accessibilityChildDescription(int index) const;
	void accessibilityChildDescriptionChanged(int index);
	[[nodiscard]] virtual QString accessibilityChildValue(int index) const;
	void accessibilityChildValueChanged(int index);
	[[nodiscard]] virtual QAccessible::State accessibilityChildState(int index) const;
	void accessibilityChildStateChanged(int index, AccessibilityState changes);
	// Replaces the selected-state notification after the owner updates its state.
	void accessibilityChildSelectionChanged(int index);
	[[nodiscard]] virtual QAccessible::Role accessibilityChildRole() const;

	// The role of one child where it differs from the list-wide one above:
	// a divider row between the items of a list is a Separator, not one
	// more item. Defaults to accessibilityChildRole().
	[[nodiscard]] virtual QAccessible::Role accessibilityChildRoleAt(
		int index) const;

	// By default every child is one of the set; a list with rows outside
	// it (or a menu with separators) overrides this to skip them, see
	// AccessibilitySetPosition. Applies to painted children and to the
	// real child widgets of accessibilityChildWidgets() alike.
	[[nodiscard]] virtual AccessibilitySetPosition accessibilityChildSetPosition(
		int index) const;

	// The "x of y" of this widget itself. By default it is placed by the
	// owner that lists it among its real child widgets (see above); a widget
	// whose set is not the children of one owner, like a radio button of a
	// group, overrides this.
	[[nodiscard]] virtual AccessibilitySetPosition accessibilitySetPosition() const;

	[[nodiscard]] virtual QRect accessibilityChildRect(int index) const;
	[[nodiscard]] virtual int accessibilityChildColumnCount(int row) const;
	[[nodiscard]] virtual QAccessible::Role accessibilityChildSubItemRole() const;
	[[nodiscard]] virtual QString accessibilityChildSubItemName(int row, int column) const;
	[[nodiscard]] virtual QString accessibilityChildSubItemDescription(int row, int column) const;
	[[nodiscard]] virtual QString accessibilityChildSubItemIdentifier(int row, int column) const;
	[[nodiscard]] virtual QString accessibilityChildSubItemValue(int row, int column) const;

	// Announces a child as the one holding accessible focus. Meant for a
	// browse position that moves while keyboard focus stays put - arrow keys
	// inside a painted list, say. Taking keyboard focus needs no call: that
	// raises a focus event of its own which the platform resolves through
	// focusChild(), so announcing the child here as well reads it twice; make
	// sure focusChild() points at the right one before focus-in returns
	// instead. (On Windows that resolution needs Qt 6.2 or the focus child
	// notification backported into the 5.15 build.)
	void accessibilityChildFocused(int index);

	// Per-child opt-in for the accessibility action interface (SetFocus /
	// Invoke / SelectionItem.Select). Returns false by default, so painted
	// lists do not advertise actions they cannot perform. A widget that
	// returns true must support all three meaningfully, because the Windows
	// UIA bridge exposes SetFocus and SelectionItem regardless of
	// actionNames() once an action interface is present.
	[[nodiscard]] virtual bool accessibilityChildSupportsActions(
		int index) const;

	// Stable identity of a child, used to keep an action bound to the row the
	// assistive technology actually referenced even if the model reorders or
	// replaces the row at that index. Returns 0 ("no stable identity") by
	// default; a widget opting into actions must provide a non-zero token and
	// implement accessibilityChildIndexByIdentity().
	[[nodiscard]] virtual quintptr accessibilityChildIdentity(
		int index) const;
	[[nodiscard]] virtual int accessibilityChildIndexByIdentity(
		quintptr identity) const;

	// Actions are dispatched by stable identity (resolved on the main thread
	// by the owner) rather than by index, so a queued action never operates
	// on a replacement row.
	virtual void accessibilityChildSetFocus(quintptr identity);
	virtual void accessibilityChildActivate(quintptr identity);

	// The showMenu action of a child that reports itself expandable: the
	// assistive technology expands it with it when collapsed, and
	// collapses it when expanded - a picker of variants opened over an
	// item, say. Advertised only with the expandable state.
	virtual void accessibilityChildShowMenu(quintptr identity);

	// Keep this widget's Tab-focusable children ordered in the focus chain
	// by visual position (row bands top-to-bottom, left-to-right within a
	// band, mirrored in RTL) instead of widget creation order. The chain is
	// rewired only among this widget's own children, lazily on Tab handling
	// and after layout changes - and then only when the order came out
	// different from the last wiring, so a scroll step or an animation
	// frame that keeps it costs next to nothing. Traversal is still done by
	// the default implementation - so the existing focusNextPrevChild
	// overloads (like the layer blocking in base::FocusNextPrevChildBlocked)
	// keep working: they walk the focus chain and simply see the visual
	// order in it.
	//
	// A child may hold any number of Tab stops - all of them are placed,
	// keeping the order they already have in the chain, so a nested
	// container that orders its own children composes with this one and
	// isn't undone by it.
	//
	// The state this needs is attached to the widget only when it is enabled,
	// so widgets that never ask for it store nothing.
	void setVisualTabOrder(bool enabled);

	// Mark this widget as floating over its siblings instead of being laid
	// out next to them, so the container above places it after the content
	// it covers. Position alone can't say that - "on top of" is not a
	// direction - and leaving it to geometry makes the order depend on where
	// the overlay happens to sit: one covering the whole child, or sitting
	// on the side the reading order starts from, would come before it.
	void setVisualTabOrderOverlay(bool overlay);

	// The lazy rewiring above triggers on Tab handling inside this widget,
	// on layout and visibility changes of its children, and when the screen
	// reader mode changes. A container that changes which widget is
	// Tab-focusable outside of those - like a list moving its roving
	// Tab-stop from the arrow keys - must call this right after such a
	// change, or a Tab entering from outside still sees the old chain. For
	// a widget created deeper in the tree, where the container sees
	// nothing, call Ui::RefreshVisualTabOrder with it instead.
	void refreshVisualTabOrder();

protected:
	// e - from enterEvent() of child RpWidget
	virtual void leaveToChildEvent(QEvent *e, QWidget *child) {
	}

	// e - from leaveEvent() of child RpWidget
	virtual void enterFromChildEvent(QEvent *e, QWidget *child) {
	}

	void setChildVisibleTopBottom(
			RpWidget *child,
			int visibleTop,
			int visibleBottom) {
		if (child) {
			auto top = child->y();
			child->setVisibleTopBottom(
				visibleTop - top,
				visibleBottom - top);
		}
	}

	virtual void visibleTopBottomUpdated(
		int visibleTop,
		int visibleBottom) {
	}

	bool focusNextPrevChild(bool next) override;

	template <typename OtherWidget, typename OtherTraits>
	friend class RpWidgetBase;

};

struct VisibleRange {
	int top = 0;
	int bottom = 0;

	friend inline bool operator==(VisibleRange, VisibleRange) = default;
};
class VisibleRangeWidget final : public RpWidget {
public:
	using RpWidget::RpWidget;

	[[nodiscard]] rpl::producer<VisibleRange> visibleRange() const {
		return _visibleRange.value();
	}
private:
	void visibleTopBottomUpdated(
			int visibleTop,
			int visibleBottom) override {
		_visibleRange = VisibleRange{ visibleTop, visibleBottom };
	}

	rpl::variable<VisibleRange> _visibleRange;

};

} // namespace Ui
