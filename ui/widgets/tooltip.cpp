// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/tooltip.h"

#include "ui/integration.h"
#include "ui/ui_utility.h"
#include "ui/painter.h"
#include "ui/platform/ui_platform_utility.h"
#include "ui/widgets/bubble_surface.h"
#include "ui/widgets/shadow.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/buttons.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/qt_object_factory.h"
#include "base/invoke_queued.h"
#include "styles/style_widgets.h"

#include <QtGui/QScreen>
#include <QtGui/QWindow>
#include <QtWidgets/QApplication>

#ifndef DESKTOP_APP_DISABLE_PRIVATE_QT_API
#include <qpa/qplatformwindow_p.h>
#endif // !DESKTOP_APP_DISABLE_PRIVATE_QT_API

namespace Ui {
namespace {

[[nodiscard]] BubbleSizes ImportantSizes(const style::ImportantTooltip &st) {
	return Integration::Instance().bubbleSizes(
		BubbleKind::Important,
		{ .padding = st.padding, .radius = st.radius });
}

} // namespace

style::BoxShadow BubbleShadow(const BubbleSizes &sizes) {
	return {
		.blurRadius = sizes.shadowBlur,
		.offset = QPoint(0, sizes.shadowTop),
		.opacity = sizes.shadowPercent / 100.,
	};
}

Tooltip *TooltipInstance = nullptr;

const style::Tooltip *AbstractTooltipShower::tooltipSt() const {
	return &st::defaultTooltip;
}

AbstractTooltipShower::~AbstractTooltipShower() {
	if (TooltipInstance && TooltipInstance->_shower == this) {
		TooltipInstance->_shower = 0;
	}
}

Tooltip::Tooltip() : RpWidget(nullptr) {
	TooltipInstance = this;

	setWindowFlags(Qt::WindowFlags(Qt::FramelessWindowHint) | Qt::BypassWindowManagerHint | Qt::NoDropShadowWindowHint | Qt::ToolTip);
	setAttribute(Qt::WA_NoSystemBackground, true);
	setAttribute(Qt::WA_TranslucentBackground, true);

	_showTimer.setCallback([=] { performShow(); });
	_hideByLeaveTimer.setCallback([=] { Hide(); });
}

void Tooltip::performShow() {
	if (_shower) {
		auto text = _shower->tooltipWindowActive()
			? _shower->tooltipText()
			: QString();
		if (text.isEmpty()) {
			Hide();
		} else {
			TooltipInstance->popup(_shower->tooltipPos(), text, _shower->tooltipSt());
		}
	}
}

bool Tooltip::eventFilter(QObject *o, QEvent *e) {
	if (e->type() == QEvent::Leave) {
		_hideByLeaveTimer.callOnce(10);
	} else if (e->type() == QEvent::Enter) {
		_hideByLeaveTimer.cancel();
	} else if (e->type() == QEvent::MouseMove) {
		if ((QCursor::pos() - _point).manhattanLength() > QApplication::startDragDistance()) {
			Hide();
		}
	}
	return RpWidget::eventFilter(o, e);
}

Tooltip::~Tooltip() {
	if (TooltipInstance == this) {
		TooltipInstance = nullptr;
	}
}

void Tooltip::popup(const QPoint &m, const QString &text, const style::Tooltip *st) {
	if (!_isEventFilter) {
		_isEventFilter = true;
		QCoreApplication::instance()->installEventFilter(this);
	}
	if (!_surface) {
		_surface = Integration::Instance().createBubbleSurface(this);
	}

	_point = m;
	_st = st;
	_text = Text::String(_st->textStyle, text, kPlainTextOptions, 1);
	if (!_text.maxWidth() || !_text.minHeight()) {
		Hide();
		return;
	}
	accessibilityNameChanged();

	const auto sizes = Integration::Instance().bubbleSizes(
		BubbleKind::Tooltip,
		{ .padding = _st->textPadding, .radius = st::roundRadiusSmall });
	_padding = sizes.padding;
	_radius = sizes.radius;

	_useTransparency = Platform::TranslucentWindowsSupported();
	const auto shaded = _surface && _useTransparency && sizes.shadowPercent;
	_shadow = shaded
		? std::make_unique<BoxShadow>(BubbleShadow(sizes))
		: nullptr;
	// Above the pointer only so much is free between it and the tooltip.
	_room = shaded ? std::min(sizes.shadowBlur, int(_st->skip)) : 0;
	setAttribute(Qt::WA_OpaquePaintEvent, !_useTransparency);

	int32 addw = 2 * st::lineWidth + _padding.left() + _padding.right();
	int32 addh = 2 * st::lineWidth + _padding.top() + _padding.bottom();

	// count tooltip size
	QSize s(addw + _text.maxWidth(), addh + _text.minHeight());
	if (s.width() > _st->widthMax) {
		s.setWidth(addw + _text.countWidth(_st->widthMax - addw));
		s.setHeight(addh + _text.countHeight(s.width() - addw));
	}
	int32 maxh = addh + (_st->linesMax * _st->textStyle.font->height);
	if (s.height() > maxh) {
		s.setHeight(maxh);
	}

	// count tooltip position
	QPoint p(m + _st->shift);
	if (style::RightToLeft()) {
		p.setX(m.x() - s.width() - _st->shift.x());
	}
	if (s.width() < 2 * _st->shift.x()) {
		p.setX(m.x() - (s.width() / 2));
	}

#if QT_VERSION >= QT_VERSION_CHECK(6, 11, 0) && defined QT_FEATURE_wayland && QT_CONFIG(wayland) && !defined DESKTOP_APP_DISABLE_PRIVATE_QT_API
	using namespace QNativeInterface::Private;
	create();
	if (const auto native
			= windowHandle()->nativeInterface<QWaylandWindow>()) {
		// Tooltip::performShow ensures our window is active
		const auto w = not_null(QApplication::activeWindow())->pos();
		native->setParentControlGeometry(
			QRect(
				QPoint(
					m.x() - w.x() + _st->shift.x(),
					m.y() - w.y() - _st->skip),
				QSize(-_st->shift.x() * 2, _st->shift.y() + _st->skip)));
		// even though Qt has tooltip type, our tooltip behaves like a menu
		// (bottom left origin, no flip_x)
		native->setExtendedWindowType(QWaylandWindow::Menu);
	}
#endif // Qt >= 6.11.0 && wayland && !DESKTOP_APP_DISABLE_PRIVATE_QT_API

	const auto screen = QGuiApplication::screenAt(m);
	if (screen) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0) && !defined(Q_OS_MACOS)
		setScreen(screen);
#else // Qt >= 6.0.0
		createWinId();
		windowHandle()->setScreen(screen);
#endif // Qt < 6.0.0

		// adjust tooltip position
		const auto r = screen->availableGeometry();
		if (r.x() + r.width() - _st->skip < p.x() + s.width() && p.x() + s.width() > m.x()) {
			p.setX(std::max(
				r.x() + r.width() - int32(_st->skip) - s.width(),
				m.x() - s.width()));
		}
		if (r.x() + _st->skip > p.x() && p.x() < m.x()) {
			p.setX(std::min(m.x(), r.x() + int32(_st->skip)));
		}
		if (r.y() + r.height() - _st->skip < p.y() + s.height()) {
			p.setY(m.y() - s.height() - _st->skip);
		}
		if (r.y() > p.x()) {
			p.setY(std::min(
				m.y() + _st->shift.y(),
				r.y() + r.height() - s.height()));
		}
	}

	move(p - QPoint(_room, _room));
	setFixedSize(s + 2 * QSize(_room, _room));
	if (_surface) {
		const auto border = style::margins(
			st::lineWidth,
			st::lineWidth,
			st::lineWidth,
			st::lineWidth);
		_surface->show({
			.tooltip = _st,
			.sizes = { .padding = _padding + border, .radius = _radius },
			.inner = bubbleRect(),
			.text = text,
			.lines = shownLines(),
		});
	}

	_hideByLeaveTimer.cancel();
	show();
}

QRect Tooltip::bubbleRect() const {
	return rect().marginsRemoved({ _room, _room, _room, _room });
}

int Tooltip::shownLines() const {
	return (bubbleRect().height()
		- 2 * st::lineWidth
		- _padding.top()
		- _padding.bottom()) / _st->textStyle.font->height;
}

void Tooltip::paintEvent(QPaintEvent *e) {
	if (_surface && _useTransparency) {
		if (_shadow) {
			auto p = QPainter(this);
			const auto bubble = bubbleRect();
			const auto radius = std::min(_radius, bubble.height() / 2);
			_shadow->paint(p, bubble, radius);
		}
		return;
	}
	auto p = QPainter(this);

	if (_useTransparency) {
		p.setPen(_st->textBorder);
		p.setBrush(_st->textBg);
		PainterHighQualityEnabler hq(p);
		p.drawRoundedRect(QRectF(0.5, 0.5, width() - 1., height() - 1.), _radius, _radius);
	} else {
		p.fillRect(rect(), _st->textBg);

		p.fillRect(QRect(0, 0, width(), st::lineWidth), _st->textBorder);
		p.fillRect(QRect(0, height() - st::lineWidth, width(), st::lineWidth), _st->textBorder);
		p.fillRect(QRect(0, st::lineWidth, st::lineWidth, height() - 2 * st::lineWidth), _st->textBorder);
		p.fillRect(QRect(width() - st::lineWidth, st::lineWidth, st::lineWidth, height() - 2 * st::lineWidth), _st->textBorder);
	}
	const auto lines = shownLines();

	p.setPen(_st->textFg);
	_text.drawElided(p, st::lineWidth + _padding.left(), st::lineWidth + _padding.top(), width() - 2 * st::lineWidth - _padding.left() - _padding.right(), lines);
}

void Tooltip::hideEvent(QHideEvent *e) {
	if (TooltipInstance == this) {
		Hide();
	}
}

void Tooltip::Show(int32 delay, const AbstractTooltipShower *shower) {
	if (!TooltipInstance) {
		new Tooltip();
	}
	TooltipInstance->_shower = shower;
	if (delay >= 0) {
		TooltipInstance->_showTimer.callOnce(delay);
	} else {
		TooltipInstance->performShow();
	}
}

void Tooltip::Hide() {
	if (auto instance = TooltipInstance) {
		TooltipInstance = nullptr;
		instance->_showTimer.cancel();
		instance->_hideByLeaveTimer.cancel();
		instance->hide();
		InvokeQueued(instance, [=] { instance->deleteLater(); });
	}
}

ImportantTooltip::ImportantTooltip(
	QWidget *parent,
	object_ptr<RpWidget> content,
	const style::ImportantTooltip &st)
: RpWidget(parent)
, _st(st)
, _surface(Integration::Instance().createBubbleSurface(this))
, _padding(ImportantSizes(st).padding)
, _radius(ImportantSizes(st).radius)
, _content(std::move(content)) {
	_content->setParent(this);
	_hideTimer.setCallback([this] { toggleAnimated(false); });
	hide();

	_content->widthValue(
	) | rpl::on_next([=] {
		resizeToContent();
	}, lifetime());
}

ImportantTooltip::~ImportantTooltip() = default;

void ImportantTooltip::pointAt(
		QRect area,
		RectParts side,
		Fn<QPoint(QSize)> countPosition) {
	_countPosition = std::move(countPosition);
	_area = area;
	countApproachSide(side);
	resizeToContent();
	update();
}

void ImportantTooltip::resizeToContent() {
	auto size = _content->rect().marginsAdded(_padding).size();
	size.setHeight(size.height() + _st.arrow);
	if (size.width() < 2 * (_st.arrowSkipMin + _st.arrow)) {
		size.setWidth(2 * (_st.arrowSkipMin + _st.arrow));
	}
	if (_side & RectPart::Right) {
		size.setWidth(size.width() + _st.arrow);
	}
	setFixedSize(size);
	updateContentPosition();
	updateGeometry();
}

void ImportantTooltip::updateContentPosition() {
	auto contentTop = _padding.top();
	if (_side & RectPart::Bottom) {
		contentTop += _st.arrow;
	}
	_content->moveToLeft(_padding.left(), contentTop);
	updateSurface();
}

void ImportantTooltip::updateSurface() {
	if (!_surface) {
		return;
	}
	const auto side = (_side & RectPart::Top)
		? RectPart::Bottom
		: (_side & RectPart::Bottom)
		? RectPart::Top
		: (_side & RectPart::Right)
		? RectPart::Right
		: RectPart::None;
	const auto middle = _area.x() + (_area.width() / 2);
	_surface->show({
		.important = &_st,
		.sizes = { .padding = _padding, .radius = _radius },
		.inner = countInner(),
		.arrowSide = side,
		.arrowLeft = middle - x() - _st.arrow,
	});
}

void ImportantTooltip::countApproachSide(RectParts preferSide) {
	Expects(parentWidget() != nullptr);

	auto requiredSpace = countInner().height() + _st.shift + _st.arrow;
	auto available = parentWidget()->rect();
	auto availableAbove = _area.y() - available.y();
	auto availableBelow = (available.y() + available.height()) - (_area.y() + _area.height());
	auto allowedAbove = (availableAbove >= requiredSpace + _st.margin.top());
	auto allowedBelow = (availableBelow >= requiredSpace + _st.margin.bottom());
	if ((allowedAbove && allowedBelow) || (!allowedAbove && !allowedBelow)) {
		_side = preferSide;
	} else if (preferSide & RectPart::Right) {
		_side = preferSide;
	} else {
		_side = (allowedAbove ? RectPart::Top : RectPart::Bottom)
			| (preferSide & (RectPart::Left | RectPart::Center));
	}
}

void ImportantTooltip::toggleAnimated(bool visible) {
	if (_visible != visible) {
		updateGeometry();
		_visible = visible;
		refreshAnimationCache();
		if (_visible) {
			show();
		} else if (isHidden()) {
			return;
		}
		hideChildren();
		_visibleAnimation.start([this] { animationCallback(); }, _visible ? 0. : 1., _visible ? 1. : 0., _st.duration, anim::easeOutCirc);
	} else if (visible && isHidden()) {
		show();
	}
}

void ImportantTooltip::hideAfter(crl::time timeout) {
	_hideTimer.callOnce(timeout);
}

void ImportantTooltip::animationCallback() {
	updateGeometry();
	update();
	checkAnimationFinish();
}

void ImportantTooltip::refreshAnimationCache() {
	if (!_cache.isNull()) {
		return;
	}
	auto animation = base::take(_visibleAnimation);
	auto visible = std::exchange(_visible, true);
	showChildren();
	_cache = GrabWidget(this);
	_visible = base::take(visible);
	_visibleAnimation = base::take(animation);
}

void ImportantTooltip::toggleFast(bool visible) {
	if (_visible == isHidden()) {
		setVisible(_visible);
	}
	if (_visibleAnimation.animating() || _visible != visible) {
		_visibleAnimation.stop();
		_visible = visible;
		checkAnimationFinish();
	}
}

void ImportantTooltip::checkAnimationFinish() {
	if (!_visibleAnimation.animating()) {
		_cache = QPixmap();
		showChildren();
		setVisible(_visible);
		if (_visible) {
			update();
		} else if (_hiddenCallback) {
			_hiddenCallback();
		}
	}
}

QPoint ImportantTooltip::countPosition() const {
	Expects(parentWidget() != nullptr);

	auto parent = parentWidget();
	auto areaMiddle = _area.x() + (_area.width() / 2);
	auto left = areaMiddle - (width() / 2);
	if (_side & RectPart::Left) {
		left = areaMiddle + _st.arrowSkip - width();
	} else if (_side & RectPart::Right) {
		left = areaMiddle - _st.arrowSkip;
	}
	accumulate_min(left, parent->width() - _st.margin.right() - width());
	accumulate_max(left, _st.margin.left());
	accumulate_max(left, areaMiddle + _st.arrow + _st.arrowSkipMin - width());
	accumulate_min(left, areaMiddle - _st.arrow - _st.arrowSkipMin);

	const auto top = (_side & RectPart::Top)
		? (_area.y() - height())
		: (_area.y() + _area.height());
	return { left, top };
}

void ImportantTooltip::updateGeometry() {
	const auto position = _countPosition
		? _countPosition(size())
		: countPosition();
	const auto isTop = (_side & RectPart::Top);
	const auto isBottom = (_side & RectPart::Bottom);
	const auto shift = anim::interpolate(
		(isTop || (_side & RectPart::Left)) ? -_st.shift : _st.shift,
		0,
		_visibleAnimation.value(_visible ? 1. : 0.));
	move(
		position.x() + (isTop || isBottom ? 0 : shift),
		position.y() + (isTop || isBottom ? shift : 0));
	updateSurface();
}

void ImportantTooltip::resizeEvent(QResizeEvent *e) {
	updateContentPosition();
}

QRect ImportantTooltip::countInner() const {
	return _content->geometry().marginsAdded(_padding);
}

void ImportantTooltip::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);

	auto inner = countInner();
	if (!_cache.isNull()) {
		auto opacity = _visibleAnimation.value(_visible ? 1. : 0.);
		p.setOpacity(opacity);
		p.drawPixmap(0, 0, _cache);
	} else {
		if (!_visible || _surface) {
			return;
		}
		p.setBrush(_st.bg);
		p.setPen(Qt::NoPen);
		PainterHighQualityEnabler hq(p);
		p.drawRoundedRect(inner, _radius, _radius);

		const auto arrow = _st.arrow;
		auto areaMiddle = _area.x() + (_area.width() / 2) - x();
		auto arrowLeft = areaMiddle - arrow;
		auto path = QPainterPath();
		if (_side & RectPart::Top) {
			const auto r = style::rtlrect(
				arrowLeft,
				inner.y() + inner.height(),
				2 * arrow,
				arrow,
				width());
			path.moveTo(r.x(), r.y());
			path.lineTo(r.x() + 2 * arrow, r.y());
			path.lineTo(r.x() + arrow, r.y() + arrow);
		} else if (_side & RectPart::Bottom) {
			const auto r = style::rtlrect(
				arrowLeft,
				inner.y() - arrow,
				2 * arrow,
				arrow,
				width());
			path.moveTo(r.x(), r.y() + arrow);
			path.lineTo(r.x() + 2 * arrow, r.y() + arrow);
			path.lineTo(r.x() + arrow, r.y());
		} else if (_side & RectPart::Right) {
			const auto r = style::rtlrect(
				inner.x() + inner.width(),
				inner.y() + (inner.height() - arrow) / 2,
				arrow,
				2 * arrow,
				width());
			path.moveTo(r.x(), r.y());
			path.lineTo(r.x(), r.y() + 2 * arrow);
			path.lineTo(r.x() + arrow, r.y() + arrow);
		}
		p.drawPath(path);
	}
}

[[nodiscard]] int FindNiceTooltipWidth(
		int minWidth,
		int maxWidth,
		Fn<int(int width)> heightForWidth) {
	Expects(minWidth >= 0);
	Expects(maxWidth >= minWidth);

	const auto desired = heightForWidth(maxWidth);
	while (maxWidth - minWidth > 1) {
		const auto middle = (minWidth + maxWidth) / 2;
		if (heightForWidth(middle) > desired) {
			minWidth = middle;
		} else {
			maxWidth = middle;
		}
	}
	return maxWidth;
}

object_ptr<FlatLabel> MakeNiceTooltipLabel(
		QWidget *parent,
		rpl::producer<TextWithEntities> &&text,
		int maxWidth,
		const style::FlatLabel &st,
		const style::PopupMenu &stMenu,
		const Text::MarkedContext &context) {
	Expects(st.minWidth > 0);
	Expects(st.minWidth < maxWidth);

	auto result = object_ptr<FlatLabel>(
		parent,
		rpl::duplicate(text),
		st,
		stMenu,
		context);
	const auto raw = result.data();
	std::move(text) | rpl::on_next([=, &st] {
		raw->resizeToWidth(std::min(maxWidth, raw->textMaxWidth()));
		const auto desired = raw->textMaxWidth();
		if (desired <= maxWidth) {
			raw->resizeToWidth(desired);
			// An unchanged natural width won't resize a hidden wrap.
			SendPendingMoveResizeEvents(raw);
			return;
		}
		raw->resizeToWidth(maxWidth);
		const auto niceWidth = FindNiceTooltipWidth(
			st.minWidth,
			maxWidth,
			[&](int width) {
				raw->resizeToWidth(width);
				return raw->heightNoMargins();
			});
		raw->resizeToWidth(niceWidth);
		raw->setNaturalWidth(niceWidth);
	}, raw->lifetime());
	return result;
}

object_ptr<RpWidget> MakeTooltipWithClose(
		not_null<QWidget*> parent,
		rpl::producer<TextWithEntities> text,
		int maxWidth,
		const style::FlatLabel &labelSt,
		const style::IconButton &closeSt,
		const style::margins &padding,
		Fn<void()> hide) {
	const auto size = closeSt.width;
	auto result = object_ptr<PaddingWrap<FlatLabel>>(
		parent,
		MakeNiceTooltipLabel(
			parent,
			std::move(text),
			maxWidth,
			labelSt),
		(padding + QMargins(0, 0, size - padding.right(), 0)));
	const auto button = CreateChild<IconButton>(
		result.data(),
		closeSt);
	button->setAccessibleName(Integration::Instance().phraseButtonClose());
	result->sizeValue(
	) | rpl::on_next([=](QSize size) {
		button->resize(button->width(), size.height());
		button->moveToRight(0, 0, size.width());
	}, button->lifetime());
	button->setClickedCallback(std::move(hide));
	return result;
}

namespace {

class TooltipShower final : public AbstractTooltipShower {
public:
	TooltipShower(not_null<RpWidget*> widget, Fn<QString()> text)
	: _widget(widget), _text(std::move(text)) {
	}

	QString tooltipText() const override {
		return _text ? _text() : QString();
	}

	QPoint tooltipPos() const override {
		return QCursor::pos();
	}

	bool tooltipWindowActive() const override {
		return _widget->window() && _widget->window()->isActiveWindow();
	}

private:
	not_null<RpWidget*> _widget;
	Fn<QString()> _text;

};

} // namespace

void InstallTooltip(
		not_null<RpWidget*> widget,
		Fn<QString()> text,
		const style::Tooltip *st) {
	const auto shower = widget->lifetime().make_state<TooltipShower>(
		widget,
		std::move(text));

	widget->events() | rpl::on_next([=](not_null<QEvent*> e) {
		if (e->type() == QEvent::Enter) {
			Tooltip::Show(1000, shower);
		} else if (e->type() == QEvent::Leave) {
			Tooltip::Hide();
		}
	}, widget->lifetime());
}

} // namespace Ui
