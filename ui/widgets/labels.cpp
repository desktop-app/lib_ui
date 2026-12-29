// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/labels.h"

#include "base/invoke_queued.h"
#include "ui/text/text_entity.h"
#include "ui/text/text_extended_data.h"
#include "ui/effects/animation_value.h"
#include "ui/effects/animations.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/box_content_divider.h"
#include "ui/basic_click_handlers.h" // UrlClickHandler
#include "ui/inactive_press.h"
#include "ui/painter.h"
#include "ui/integration.h"
#include "ui/ui_utility.h"
#include "base/qt/qt_common_adapters.h"
#include "styles/style_layers.h"
#include "styles/palette.h"

#include <QtWidgets/QApplication>
#include <QtGui/QClipboard>
#include <QtGui/QDrag>
#include <QtGui/QtEvents>
#include <QtGui/QWindow>
#include <QtCore/QMimeData>

namespace Ui {
namespace {

TextParseOptions _labelOptions = {
	TextParseMultiline, // flags
	0, // maxw
	0, // maxh
	Qt::LayoutDirectionAuto, // dir
};

TextParseOptions _labelMarkedOptions = {
	TextParseMultiline | TextParseLinks | TextParseHashtags | TextParseMentions | TextParseBotCommands | TextParseMarkdown, // flags
	0, // maxw
	0, // maxh
	Qt::LayoutDirectionAuto, // dir
};

} // namespace

CrossFadeAnimation::CrossFadeAnimation(
		style::color bg,
		Data &&was,
		Data &&now)
: _bg(bg) {
	const auto maxLines = std::max(
		was.lineWidths.size(),
		now.lineWidths.size());
	auto fillDataTill = [&](Data &data) {
		for (auto i = data.lineWidths.size(); i != maxLines; ++i) {
			data.lineWidths.push_back(-1);
		}
	};
	fillDataTill(was);
	fillDataTill(now);
	auto preparePart = [](const Data &data, int index, const Data &other) {
		auto result = CrossFadeAnimation::Part();
		auto lineWidth = data.lineWidths[index];
		if (lineWidth < 0) {
			lineWidth = other.lineWidths[index];
		}
		const auto pixelRatio = style::DevicePixelRatio();
		auto fullWidth = data.full.width() / pixelRatio;
		auto top = index * data.lineHeight + data.lineAddTop;
		auto left = 0;
		if (data.align & Qt::AlignHCenter) {
			left += (fullWidth - lineWidth) / 2;
		} else if (data.align & Qt::AlignRight) {
			left += (fullWidth - lineWidth);
		}
		auto snapshotRect = data.full.rect().intersected(QRect(left * pixelRatio, top * pixelRatio, lineWidth * pixelRatio, data.font->height * pixelRatio));
		if (!snapshotRect.isEmpty()) {
			result.snapshot = PixmapFromImage(data.full.copy(snapshotRect));
			result.snapshot.setDevicePixelRatio(pixelRatio);
		}
		result.position = data.position + QPoint(data.margin.left() + left, data.margin.top() + top);
		return result;
	};
	for (int i = 0; i != maxLines; ++i) {
		addLine(preparePart(was, i, now), preparePart(now, i, was));
	}
}

void CrossFadeAnimation::addLine(Part was, Part now) {
	_lines.push_back(Line(std::move(was), std::move(now)));
}

void CrossFadeAnimation::paintFrame(QPainter &p, float64 dt) {
	auto progress = anim::linear(1., dt);
	paintFrame(p, progress, 1. - progress, progress);
}

void CrossFadeAnimation::paintFrame(
		QPainter &p,
		float64 positionReady,
		float64 alphaWas,
		float64 alphaNow) {
	if (_lines.isEmpty()) return;

	for (const auto &line : std::as_const(_lines)) {
		paintLine(p, line, positionReady, alphaWas, alphaNow);
	}
}

void CrossFadeAnimation::paintLine(
		QPainter &p,
		const Line &line,
		float64 positionReady,
		float64 alphaWas,
		float64 alphaNow) {
	auto &snapshotWas = line.was.snapshot;
	auto &snapshotNow = line.now.snapshot;
	if (snapshotWas.isNull() && snapshotNow.isNull()) {
		// This can happen if both labels have an empty line or if one
		// label has an empty line where the second one already ended.
		// In this case lineWidth is zero and snapshot is null.
		return;
	}

	const auto pixelRatio = style::DevicePixelRatio();
	auto positionWas = line.was.position;
	auto positionNow = line.now.position;
	auto left = anim::interpolate(positionWas.x(), positionNow.x(), positionReady);
	auto topDelta = (snapshotNow.height() / pixelRatio) - (snapshotWas.height() / pixelRatio);
	auto widthDelta = (snapshotNow.width() / pixelRatio) - (snapshotWas.width() / pixelRatio);
	auto topWas = anim::interpolate(positionWas.y(), positionNow.y() + topDelta, positionReady);
	auto topNow = topWas - topDelta;

	p.setOpacity(alphaWas);
	if (!snapshotWas.isNull()) {
		p.drawPixmap(left, topWas, snapshotWas);
		if (topDelta > 0) {
			p.fillRect(left, topWas - topDelta, snapshotWas.width() / pixelRatio, topDelta, _bg);
		}
		if (widthDelta > 0) {
			p.fillRect(left + (snapshotWas.width() / pixelRatio), topNow, widthDelta, snapshotNow.height() / pixelRatio, _bg);
		}
	}

	p.setOpacity(alphaNow);
	if (!snapshotNow.isNull()) {
		p.drawPixmap(left, topNow, snapshotNow);
		if (topDelta < 0) {
			p.fillRect(left, topNow + topDelta, snapshotNow.width() / pixelRatio, -topDelta, _bg);
		}
		if (widthDelta < 0) {
			p.fillRect(left + (snapshotNow.width() / pixelRatio), topWas, -widthDelta, snapshotWas.height() / pixelRatio, _bg);
		}
	}
}

LabelSimple::LabelSimple(
	QWidget *parent,
	const style::LabelSimple &st,
	const QString &value)
: RpWidget(parent)
, _st(st) {
	setText(value);
}

void LabelSimple::setText(const QString &value, bool *outTextChanged) {
	if (_fullText == value) {
		if (outTextChanged) *outTextChanged = false;
		return;
	}
	accessibilityNameChanged();

	_fullText = value;
	_fullTextWidth = _st.font->width(_fullText);
	if (!_st.maxWidth || _fullTextWidth <= _st.maxWidth) {
		_text = _fullText;
		_textWidth = _fullTextWidth;
	} else {
		auto newText = _st.font->elided(_fullText, _st.maxWidth);
		if (newText == _text) {
			if (outTextChanged) *outTextChanged = false;
			return;
		}
		_text = newText;
		_textWidth = _st.font->width(_text);
	}
	resize(_textWidth, _st.font->height);
	update();
	if (outTextChanged) *outTextChanged = true;
}

void LabelSimple::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);

	p.setFont(_st.font);
	p.setPen(_st.textFg);
	Ui::DrawTextLeft(p, 0, 0, width(), _text, _textWidth);
}

FlatLabel::FlatLabel(
	QWidget *parent,
	const style::FlatLabel &st,
	const style::PopupMenu &stMenu)
: RpWidget(parent)
, _text(st.minWidth ? st.minWidth : kQFixedMax)
, _st(st)
, _stMenu(stMenu)
, _touchSelectTimer([=] { touchSelect(); }) {
	init();
}

FlatLabel::FlatLabel(
	QWidget *parent,
	const QString &text,
	const style::FlatLabel &st,
	const style::PopupMenu &stMenu)
: RpWidget(parent)
, _text(st.minWidth ? st.minWidth : kQFixedMax)
, _st(st)
, _stMenu(stMenu)
, _touchSelectTimer([=] { touchSelect(); }) {
	setText(text);
	init();
}

FlatLabel::FlatLabel(
	QWidget *parent,
	rpl::producer<QString> &&text,
	const style::FlatLabel &st,
	const style::PopupMenu &stMenu)
: RpWidget(parent)
, _text(st.minWidth ? st.minWidth : kQFixedMax)
, _st(st)
, _stMenu(stMenu)
, _touchSelectTimer([=] { touchSelect(); }) {
	textUpdated();
	std::move(
		text
	) | rpl::on_next([this](const QString &value) {
		setText(value);
	}, lifetime());
	init();
}

FlatLabel::FlatLabel(
	QWidget *parent,
	rpl::producer<TextWithEntities> &&text,
	const style::FlatLabel &st,
	const style::PopupMenu &stMenu,
	const Text::MarkedContext &context)
: RpWidget(parent)
, _text(st.minWidth ? st.minWidth : kQFixedMax)
, _st(st)
, _stMenu(stMenu)
, _touchSelectTimer([=] { touchSelect(); }) {
	textUpdated();
	std::move(
		text
	) | rpl::on_next([=](const TextWithEntities &value) {
		setMarkedText(value, context);
	}, lifetime());
	init();
}

void FlatLabel::init() {
	_contextCopyText = Integration::Instance().phraseContextCopyText();
}

void FlatLabel::textUpdated() {
	accessibilityNameChanged();
	if (_skipBlockWidth > 0 && _skipBlockHeight > 0) {
		_text.updateSkipBlock(_skipBlockWidth, _skipBlockHeight);
	}
	refreshSize();
	setMouseTracking(_selectable || _text.hasLinks());
	setAttribute(Qt::WA_AcceptTouchEvents, _selectable);
	if (_text.hasSpoilers()) {
		_text.setSpoilerLinkFilter([weak = base::make_weak(this)](
				const ClickContext &context) {
			return (context.button == Qt::LeftButton) && weak;
		});
	}
	if (_text.hasCollapsedBlockquots()) {
		_text.setBlockquoteExpandCallback([this](int, bool) {
			refreshSize();
			update();
		});
	}
	update();
	_drawnChanges.fire({});
}

void FlatLabel::setText(const QString &text) {
	_text.setText(_st.style, text, _labelOptions);
	textUpdated();
}

void FlatLabel::setMarkedText(
		const TextWithEntities &textWithEntities,
		Text::MarkedContext context) {
	context.repaint = [=] { update(); };
	_text.setMarkedText(
		_st.style,
		textWithEntities,
		_labelMarkedOptions,
		context);
	if (_text.hasCustomEmoji()) {
		_customEmojiFactory = std::move(context.customEmojiFactory);
		++_customEmojiVersion;
	}
	textUpdated();
}

void FlatLabel::setSelectable(bool selectable) {
	if (_selectable != selectable) {
		_selection = { 0, 0 };
		_savedSelection = { 0, 0 };
		_selectable = selectable;
		cancelTouchInProgress();
		setMouseTracking(_selectable || _text.hasLinks());
		setAttribute(Qt::WA_AcceptTouchEvents, _selectable);
		_drawnChanges.fire({});
	}
}

void FlatLabel::setDoubleClickSelectsParagraph(bool doubleClickSelectsParagraph) {
	_doubleClickSelectsParagraph = doubleClickSelectsParagraph;
}

void FlatLabel::setContextCopyText(const QString &copyText) {
	_contextCopyText = copyText;
}

void FlatLabel::setBreakEverywhere(bool breakEverywhere) {
	_breakEverywhere = breakEverywhere;
	_drawnChanges.fire({});
}

void FlatLabel::setElisionMiddle(bool elisionMiddle) {
	if (_elisionMiddle != elisionMiddle) {
		_elisionMiddle = elisionMiddle;
		update();
		_drawnChanges.fire({});
	}
}

void FlatLabel::setTryMakeSimilarLines(bool tryMakeSimilarLines) {
	_tryMakeSimilarLines = tryMakeSimilarLines;
	_drawnChanges.fire({});
}

void FlatLabel::setSkipBlock(int width, int height) {
	if (_skipBlockWidth == width && _skipBlockHeight == height) {
		return;
	}
	_skipBlockWidth = width;
	_skipBlockHeight = height;
	if (width > 0 && height > 0) {
		_text.updateSkipBlock(width, height);
	} else {
		_text.removeSkipBlock();
	}
	refreshSize();
	_drawnChanges.fire({});
}

void FlatLabel::setColors(std::span<Text::SpecialColor> colors) {
	_colors = colors;
	update();
	_drawnChanges.fire({});
}

int FlatLabel::resizeGetHeight(int newWidth) {
	_textWidth = countTextWidth(newWidth);
	return countTextHeight(_textWidth);
}

TextWithEntities FlatLabel::toTextWithEntities(
		TextSelection selection) const {
	return _text.toTextWithEntities(selection);
}

int FlatLabel::textMaxWidth() const {
	return _text.maxWidth();
}

QMargins FlatLabel::getMargins() const {
	return _st.margin;
}

int FlatLabel::countTextWidth(int newWidth) const {
	const auto available = newWidth;
	if (newWidth > 0
		&& newWidth < _text.maxWidth()
		&& _tryMakeSimilarLines) {
		auto large = newWidth;
		auto small = std::max(newWidth / 2, _st.minWidth);
		const auto largeHeight = _text.countHeight(large, _breakEverywhere);
		while (large - small > 1) {
			const auto middle = (large + small) / 2;
			if (largeHeight == _text.countHeight(middle, _breakEverywhere)) {
				large = middle;
			} else {
				small = middle;
			}
		}
		return large;
	}
	return available;
}

int FlatLabel::countTextHeight(int textWidth) {
	_fullTextHeight = _text.countHeight(textWidth, _breakEverywhere);
	return _st.maxHeight
		? std::min(_fullTextHeight, _st.maxHeight)
		: _fullTextHeight;
}

void FlatLabel::refreshSize() {
	setNaturalWidth(textMaxWidth());
	resizeToWidth(widthNoMargins(), true);
}

void FlatLabel::setPreCache(Fn<not_null<Text::QuotePaintCache*>()> make) {
	_preCacheCallback = std::move(make);
	update();
}

void FlatLabel::setBlockquoteCache(
		Fn<not_null<Text::QuotePaintCache*>()> make) {
	_blockquoteCacheCallback = std::move(make);
	update();
}

bool FlatLabel::allowTextSelectionByHandler(
		const ClickHandlerPtr &handler) const {
	return _selectable
		&& (dynamic_cast<Text::BlockquoteClickHandler*>(handler.get())
			|| dynamic_cast<Text::PreClickHandler*>(handler.get()));
}

void FlatLabel::setLink(uint16 index, const ClickHandlerPtr &lnk) {
	_text.setLink(index, lnk);
	_drawnChanges.fire({});
}

void FlatLabel::setLinksTrusted() {
	static const auto TrustedLinksFilter = [](
			const ClickHandlerPtr &link,
			Qt::MouseButton button) {
		if (const auto url = dynamic_cast<UrlClickHandler*>(link.get())) {
			url->UrlClickHandler::onClick({ button });
			return false;
		}
		return true;
	};
	setClickHandlerFilter(TrustedLinksFilter);
}

void FlatLabel::setClickHandlerFilter(ClickHandlerFilter &&filter) {
	_clickHandlerFilter = std::move(filter);
}

void FlatLabel::overrideLinkClickHandler(Fn<void()> handler) {
	setClickHandlerFilter([=](
			const ClickHandlerPtr &link,
			Qt::MouseButton button) {
		if (button != Qt::LeftButton) {
			return true;
		}
		handler();
		return false;
	});
}

void FlatLabel::overrideLinkClickHandler(Fn<void(QString url)> handler) {
	setClickHandlerFilter([=](
			const ClickHandlerPtr &link,
			Qt::MouseButton button) {
		if (button != Qt::LeftButton) {
			return true;
		}
		handler(link->url());
		return false;
	});
}

void FlatLabel::setContextMenuHook(Fn<void(ContextMenuRequest)> hook) {
	_contextMenuHook = std::move(hook);
	_drawnChanges.fire({});
}

void FlatLabel::mouseMoveEvent(QMouseEvent *e) {
	_lastMousePos = e->globalPos();
	dragActionUpdate();
}

void FlatLabel::mousePressEvent(QMouseEvent *e) {
	if (_contextMenu) {
		e->accept();
		return; // ignore mouse press, that was hiding context menu
	}
	dragActionStart(e->globalPos(), e->button());
}

Text::StateResult FlatLabel::dragActionStart(const QPoint &p, Qt::MouseButton button) {
	_lastMousePos = p;
	auto state = dragActionUpdate();

	if (button != Qt::LeftButton) return state;

	ClickHandler::pressed();
	_dragAction = NoDrag;
	_dragWasInactive = WasInactivePress(window());
	if (_dragWasInactive) {
		MarkInactivePress(window(), false);
	}

	if (const auto pressed = ClickHandler::getPressed()) {
		if (!allowTextSelectionByHandler(pressed)) {
			_dragStartPosition = mapFromGlobal(_lastMousePos);
			_dragAction = PrepareDrag;
		}
	}
	if (!_selectable || _dragAction != NoDrag) {
		return state;
	}

	if (_trippleClickTimer.isActive() && (_lastMousePos - _trippleClickPoint).manhattanLength() < QApplication::startDragDistance()) {
		if (state.uponSymbol) {
			_selection = { state.symbol, state.symbol };
			_savedSelection = { 0, 0 };
			_dragSymbol = state.symbol;
			_dragAction = Selecting;
			_selectionType = TextSelectType::Paragraphs;
			updateHover(state);
			_trippleClickTimer.callOnce(QApplication::doubleClickInterval());
			update();
		}
	}
	if (_selectionType != TextSelectType::Paragraphs) {
		_dragSymbol = state.symbol;
		bool uponSelected = state.uponSymbol;
		if (uponSelected) {
			if (_dragSymbol < _selection.from || _dragSymbol >= _selection.to) {
				uponSelected = false;
			}
		}
		if (uponSelected) {
			_dragStartPosition = mapFromGlobal(_lastMousePos);
			_dragAction = PrepareDrag; // start text drag
		} else if (!_dragWasInactive) {
			if (state.afterSymbol) ++_dragSymbol;
			_selection = { _dragSymbol, _dragSymbol };
			_savedSelection = { 0, 0 };
			_dragAction = Selecting;
			update();
		}
	}
	return state;
}

Text::StateResult FlatLabel::dragActionFinish(const QPoint &p, Qt::MouseButton button) {
	_lastMousePos = p;
	auto state = dragActionUpdate();

	auto activated = ClickHandler::unpressed();
	if (_dragAction == Dragging
		|| (_dragAction == Selecting && !_selection.empty())) {
		activated = nullptr;
	} else if (_dragAction == PrepareDrag && button != Qt::RightButton) {
		_selection = { 0, 0 };
		_savedSelection = { 0, 0 };
		update();
	}
	_dragAction = NoDrag;
	_selectionType = TextSelectType::Letters;

	if (activated) {
		// _clickHandlerFilter may delete `this`. In that case we don't want
		// to try to show a context menu or smth like that.
		crl::on_main(this, [=] {
			const auto guard = window();
			if (!_clickHandlerFilter
				|| _clickHandlerFilter(activated, button)) {
				ActivateClickHandler(guard, activated, button);
			}
		});
	}

	if (QGuiApplication::clipboard()->supportsSelection()
		&& !_selection.empty()) {
		TextUtilities::SetClipboardText(
			_text.toTextForMimeData(_selection),
			QClipboard::Selection);
	}

	return state;
}

void FlatLabel::mouseReleaseEvent(QMouseEvent *e) {
	dragActionFinish(e->globalPos(), e->button());
	if (!rect().contains(e->pos())) {
		leaveEvent(e);
	}
}

void FlatLabel::mouseDoubleClickEvent(QMouseEvent *e) {
	auto state = dragActionStart(e->globalPos(), e->button());
	if (((_dragAction == Selecting) || (_dragAction == NoDrag)) && _selectionType == TextSelectType::Letters) {
		if (state.uponSymbol) {
			_dragSymbol = state.symbol;
			_selectionType = _doubleClickSelectsParagraph ? TextSelectType::Paragraphs : TextSelectType::Words;
			if (_dragAction == NoDrag) {
				_dragAction = Selecting;
				_selection = { state.symbol, state.symbol };
				_savedSelection = { 0, 0 };
			}
			mouseMoveEvent(e);

			_trippleClickPoint = e->globalPos();
			_trippleClickTimer.callOnce(QApplication::doubleClickInterval());
		}
	}
}

void FlatLabel::enterEventHook(QEnterEvent *e) {
	_lastMousePos = QCursor::pos();
	dragActionUpdate();
}

void FlatLabel::leaveEventHook(QEvent *e) {
	ClickHandler::clearActive(this);
}

void FlatLabel::focusOutEvent(QFocusEvent *e) {
	if (!_selection.empty()) {
		if (_contextMenu) {
			_savedSelection = _selection;
		}
		_selection = { 0, 0 };
		update();
	}
}

void FlatLabel::focusInEvent(QFocusEvent *e) {
	if (!_savedSelection.empty()) {
		_selection = _savedSelection;
		_savedSelection = { 0, 0 };
		update();
	}
}

void FlatLabel::keyPressEvent(QKeyEvent *e) {
	e->ignore();
	if (e->key() == Qt::Key_Copy || (e->key() == Qt::Key_C && e->modifiers().testFlag(Qt::ControlModifier))) {
		if (!_selection.empty()) {
			copySelectedText();
			e->accept();
		}
#ifdef Q_OS_MACOS
	} else if (e->key() == Qt::Key_E && e->modifiers().testFlag(Qt::ControlModifier)) {
		auto selection = _selection.empty() ? (_contextMenu ? _savedSelection : _selection) : _selection;
		if (!selection.empty()) {
			TextUtilities::SetClipboardText(_text.toTextForMimeData(selection), QClipboard::FindBuffer);
		}
#endif // Q_OS_MACOS
	}
}

void FlatLabel::contextMenuEvent(QContextMenuEvent *e) {
	if (!_contextMenuHook && !_selectable && !_text.hasLinks()) {
		return;
	}

	showContextMenu(e, ContextMenuReason::FromEvent);
}

QTouchEvent *FlatLabel::checkTouchEvent(QEvent *e) {
	const auto type = e->type();
	if (type == QEvent::TouchBegin
		|| type == QEvent::TouchUpdate
		|| type == QEvent::TouchEnd
		|| type == QEvent::TouchCancel) {
		const auto touch = static_cast<QTouchEvent*>(e);
		if (_selectable
			&& touch->device()->type() == base::TouchDevice::TouchScreen) {
			return touch;
		}
	}
	return nullptr;
}

bool FlatLabel::eventHook(QEvent *e) {
	if (const auto touch = checkTouchEvent(e)) {
		const auto result = handleTouchEvent(touch);
		if (result) {
			e->accept();
		} else {
			e->ignore();
		}
		return result;
	}
	return RpWidget::eventHook(e);
}

void FlatLabel::startTouchInProgress() {
	if (_touchInProgress) {
		return;
	} else if (const auto w = window()->windowHandle()) {
		_touchInProgress = true;
		_touchSelectTimer.callOnce(QApplication::startDragTime());
		_touchSelect = false;
		_touchStart = _touchPrevPos = _touchPos;
		w->installEventFilter(this);
	}
}

void FlatLabel::cancelTouchInProgress() {
	_touchInProgress = false;
	_touchSelectTimer.cancel();
	_touchSelect = false;
	_dragAction = NoDrag;
	if (const auto w = window()->windowHandle()) {
		w->removeEventFilter(this);
	}
}

bool FlatLabel::handleTouchEvent(QTouchEvent *e) {
	if (e->type() == QEvent::TouchCancel) {
		cancelTouchInProgress();
		return false;
	}

	if (!e->touchPoints().isEmpty()) {
		_touchPrevPos = _touchPos;
		_touchPos = e->touchPoints().cbegin()->screenPos().toPoint();
	}

	switch (e->type()) {
	case QEvent::TouchBegin: {
		if (_contextMenu) {
			return true;
		} else if (_touchInProgress || e->touchPoints().isEmpty()) {
			return false;
		}
		startTouchInProgress();
	} break;

	case QEvent::TouchUpdate: {
		if (!_touchInProgress) {
			return false;
		} else if (_touchSelect) {
			_lastMousePos = _touchPos;
			dragActionUpdate();
			return true;
		} else if ((_touchPos - _touchStart).manhattanLength()
			>= QApplication::startDragDistance()) {
			cancelTouchInProgress();
			return false;
		}
	} break;

	case QEvent::TouchEnd: {
		if (!_touchInProgress) {
			return false;
		}
		_touchInProgress = false;
		auto weak = base::make_weak(this);
		if (_touchSelect) {
			dragActionFinish(_touchPos, Qt::RightButton);
			QContextMenuEvent contextMenu(QContextMenuEvent::Mouse, mapFromGlobal(_touchPos), _touchPos);
			showContextMenu(&contextMenu, ContextMenuReason::FromTouch);
		} else { // one short tap -- like mouse click
			dragActionStart(_touchPos, Qt::LeftButton);
			dragActionFinish(_touchPos, Qt::LeftButton);
		}
		if (weak) {
			cancelTouchInProgress();
		}
		return true;
	} break;
	}
	return false;
}

bool FlatLabel::eventFilter(QObject *receiver, QEvent *e) {
	if (const auto touch = checkTouchEvent(e)) {
		if (handleTouchEvent(touch)) {
			e->accept();
			return true;
		}
	}
	return QObject::eventFilter(receiver, e);
}

void FlatLabel::showContextMenu(QContextMenuEvent *e, ContextMenuReason reason) {
	if (e->reason() == QContextMenuEvent::Mouse) {
		_lastMousePos = e->globalPos();
	} else {
		_lastMousePos = QCursor::pos();
	}
	const auto state = dragActionUpdate();
	const auto hasSelection = _selectable && !_selection.empty();
	const auto uponSelection = _selectable
		&& ((reason == ContextMenuReason::FromTouch && hasSelection)
			|| (state.uponSymbol
				&& (state.symbol >= _selection.from)
				&& (state.symbol < _selection.to)));

	_contextMenu = base::make_unique_q<PopupMenu>(this, _stMenu);
	const auto request = ContextMenuRequest{
		.menu = _contextMenu.get(),
		.link = ClickHandler::getActive(),
		.selection = _selectable ? _selection : TextSelection(),
		.uponSelection = uponSelection,
		.fullSelection = _selectable && _text.isFullSelection(_selection),
	};

	if (_contextMenuHook) {
		_contextMenuHook(request);
	} else {
		fillContextMenu(request);
	}

	if (_contextMenu->empty()) {
		_contextMenu = nullptr;
	} else {
		_contextMenu->popup(e->globalPos());
		e->accept();
	}
}

void FlatLabel::fillContextMenu(ContextMenuRequest request) {
	if (request.fullSelection && !_contextCopyText.isEmpty()) {
		request.menu->addAction(
			_contextCopyText,
			[=] { copyContextText(); });
	} else if (request.uponSelection && !request.fullSelection) {
		request.menu->addAction(
			Integration::Instance().phraseContextCopySelected(),
			[=] { copySelectedText(); });
	} else if (_selectable
		&& request.selection.empty()
		&& !_contextCopyText.isEmpty()) {
		request.menu->addAction(
			_contextCopyText,
			[=] { copyContextText(); });
	}

	if (request.link) {
		const auto label = request.link->copyToClipboardContextItemText();
		if (!label.isEmpty()) {
			request.menu->addAction(
				label,
				[text = request.link->copyToClipboardText()] {
					QGuiApplication::clipboard()->setText(text);
				});
		}
	}
}

void FlatLabel::copySelectedText() {
	const auto selection = _selection.empty() ? (_contextMenu ? _savedSelection : _selection) : _selection;
	if (!selection.empty()) {
		TextUtilities::SetClipboardText(_text.toTextForMimeData(selection));
	}
}

void FlatLabel::copyContextText() {
	TextUtilities::SetClipboardText(_text.toTextForMimeData());
}

void FlatLabel::touchSelect() {
	_touchSelect = true;
	dragActionStart(_touchPos, Qt::LeftButton);
}

void FlatLabel::executeDrag() {
	if (_dragAction != Dragging) return;

	auto state = getTextState(_dragStartPosition);
	bool uponSelected = state.uponSymbol && _selection.from <= state.symbol;
	if (uponSelected) {
		if (_dragSymbol < _selection.from || _dragSymbol >= _selection.to) {
			uponSelected = false;
		}
	}

	const auto pressedHandler = ClickHandler::getPressed();
	const auto selectedText = [&] {
		if (uponSelected) {
			return _text.toTextForMimeData(_selection);
		} else if (pressedHandler) {
			return TextForMimeData::Simple(pressedHandler->dragText());
		}
		return TextForMimeData();
	}();
	if (auto mimeData = TextUtilities::MimeDataFromText(selectedText)) {
		auto drag = new QDrag(window());
		drag->setMimeData(mimeData.release());

		// Running animations must keep ticking inside the drag's loop.
		Animations::Manager::SetScheduleWithInvokeQueued(true);
		const auto guard = gsl::finally([] {
			Animations::Manager::SetScheduleWithInvokeQueued(false);
		});
		drag->exec(Qt::CopyAction);

		// We don't receive mouseReleaseEvent when drag is finished.
		ClickHandler::unpressed();
	}
}

void FlatLabel::clickHandlerActiveChanged(const ClickHandlerPtr &action, bool active) {
	update();
}

void FlatLabel::clickHandlerPressedChanged(const ClickHandlerPtr &action, bool active) {
	update();
}

CrossFadeAnimation::Data FlatLabel::crossFadeData(
		style::color bg,
		QPoint basePosition) {
	auto result = CrossFadeAnimation::Data();
	result.full = GrabWidgetToImage(this, QRect(), bg->c);
	const auto textWidth = width() - _st.margin.left() - _st.margin.right();
	result.lineWidths = _text.countLineWidths(textWidth, {
		.breakEverywhere = _breakEverywhere,
	});
	result.lineHeight = _st.style.font->height;
	const auto addedHeight = (_st.style.lineHeight - result.lineHeight);
	if (addedHeight > 0) {
		result.lineAddTop = addedHeight / 2;
		result.lineHeight += addedHeight;
	}
	result.position = basePosition + pos();
	result.align = _st.align;
	result.font = _st.style.font;
	result.margin = _st.margin;
	return result;
}

std::vector<int> FlatLabel::countLineWidths() const {
	const auto textWidth = _textWidth
		? _textWidth
		: (width() - _st.margin.left() - _st.margin.right());
	return _text.countLineWidths(textWidth, {
		.breakEverywhere = _breakEverywhere,
	});
}

std::unique_ptr<CrossFadeAnimation> FlatLabel::CrossFade(
		not_null<FlatLabel*> from,
		not_null<FlatLabel*> to,
		style::color bg,
		QPoint fromPosition,
		QPoint toPosition) {
	return std::make_unique<CrossFadeAnimation>(
		bg,
		from->crossFadeData(bg, fromPosition),
		to->crossFadeData(bg, toPosition));
}

Text::StateResult FlatLabel::dragActionUpdate() {
	auto m = mapFromGlobal(_lastMousePos);
	auto state = getTextState(m);
	updateHover(state);

	if (_dragAction == PrepareDrag && (m - _dragStartPosition).manhattanLength() >= QApplication::startDragDistance()) {
		_dragAction = Dragging;
		InvokeQueued(this, [=] { executeDrag(); });
	}

	return state;
}

void FlatLabel::updateHover(const Text::StateResult &state) {
	bool lnkChanged = ClickHandler::setActive(state.link, this);

	if (!_selectable) {
		refreshCursor(state.uponSymbol);
		return;
	}

	Qt::CursorShape cur = style::cur_default;
	if (_dragAction == NoDrag) {
		if (state.link) {
			cur = style::cur_pointer;
		} else if (state.uponSymbol) {
			cur = style::cur_text;
		}
	} else {
		if (_dragAction == Selecting) {
			uint16 second = state.symbol;
			if (state.afterSymbol && _selectionType == TextSelectType::Letters) {
				++second;
			}
			const auto from = std::min(second, _dragSymbol);
			const auto till = std::max(second, _dragSymbol);
			auto selection = _text.adjustSelection(
				{ from, till },
				_selectionType);
			if (_selection != selection) {
				_selection = selection;
				_savedSelection = { 0, 0 };
				setFocus();
				update();
			}
		} else if (_dragAction == Dragging) {
		}

		if (ClickHandler::getPressed()) {
			cur = style::cur_pointer;
		} else if (_dragAction == Selecting) {
			cur = style::cur_text;
		}
	}
	if (_dragAction == Selecting) {
		//		checkSelectingScroll();
	} else {
		//		noSelectingScroll();
	}

	if (_dragAction == NoDrag && (lnkChanged || cur != _cursor)) {
		setCursor(_cursor = cur);
	}
}

void FlatLabel::refreshCursor(bool uponSymbol) {
	if (_dragAction != NoDrag) {
		return;
	}
	bool needTextCursor = _selectable && uponSymbol;
	style::cursor newCursor = needTextCursor ? style::cur_text : style::cur_default;
	if (ClickHandler::getActive()) {
		newCursor = style::cur_pointer;
	}
	if (newCursor != _cursor) {
		_cursor = newCursor;
		setCursor(_cursor);
	}
}

Text::StateResult FlatLabel::getTextState(const QPoint &m) const {
	Text::StateRequestElided request;
	request.align = _st.align;
	if (_selectable) {
		request.flags |= Text::StateRequest::Flag::LookupSymbol;
	}
	const auto textWidth = _textWidth
		? _textWidth
		: (width() - _st.margin.left() - _st.margin.right());
	const auto useWidth = !(_st.align & Qt::AlignLeft)
		? textWidth
		: std::min(textWidth, _text.maxWidth());
	const auto textLeft = _textWidth
		? ((_st.align & Qt::AlignLeft)
			? _st.margin.left()
			: (_st.align & Qt::AlignHCenter)
			? ((width() - _textWidth) / 2)
			: (width() - _st.margin.right() - _textWidth))
		: _st.margin.left();

	Text::StateResult state;
	bool heightExceeded = _st.maxHeight && (_st.maxHeight < _fullTextHeight || useWidth < _text.maxWidth());
	bool renderElided = _breakEverywhere || heightExceeded;
	if (renderElided) {
		auto lineHeight = std::max(
			_st.style.lineHeight,
			_st.style.font->height);
		auto lines = _st.maxHeight
			? std::max(_st.maxHeight / lineHeight, 1)
			: ((height() / lineHeight) + 2);
		request.lines = lines;
		if (_breakEverywhere) {
			request.flags |= Text::StateRequest::Flag::BreakEverywhere;
		}
		state = _text.getStateElided(m - QPoint(textLeft, _st.margin.top()), useWidth, request);
	} else {
		state = _text.getState(m - QPoint(textLeft, _st.margin.top()), useWidth, request);
	}

	return state;
}

void FlatLabel::setOpacity(float64 o) {
	_opacity = o;
	update();
	_drawnChanges.fire({});
}

void FlatLabel::setTextColorOverride(std::optional<QColor> color) {
	_textColorOverride = color;
	update();
	_drawnChanges.fire({});
}

void FlatLabel::clickLink(
		const ClickHandlerPtr &link,
		Qt::MouseButton button) {
	const auto guard = window();
	if (!_clickHandlerFilter || _clickHandlerFilter(link, button)) {
		ActivateClickHandler(guard, link, button);
	}
}

std::optional<FlatLabel::Drawn> FlatLabel::drawn(bool customEmoji) const {
	const auto plain = !_selectable
		&& !_breakEverywhere
		&& !_elisionMiddle
		&& _colors.empty()
		&& (_opacity == 1.)
		&& !_contextMenuHook
		&& !_text.hasSkipBlock()
		&& !_text.hasSpoilers()
		&& ((customEmoji && !_animationsPausedCallback)
			|| !_text.hasCustomEmoji())
		&& !_text.hasPersistentAnimation();
	if (!plain) {
		return std::nullopt;
	}
	return Drawn{
		.text = _text.toTextWithEntities(),
		.links = _text.linkRanges(),
		.color = _textColorOverride,
		.customEmojiFactory = _customEmojiFactory,
		.customEmojiVersion = (_text.hasCustomEmoji()
			? _customEmojiVersion
			: 0),
		.similarLines = _tryMakeSimilarLines,
	};
}

rpl::producer<> FlatLabel::drawnChanges() const {
	return _drawnChanges.events();
}

TextSelection FlatLabel::shownSelection() const {
	return (_selection.empty() && _contextMenu)
		? _savedSelection
		: _selection;
}

std::vector<Text::String::LinkRange> FlatLabel::linkRanges() const {
	return _text.linkRanges();
}

void FlatLabel::paintEvent(QPaintEvent *e) {
	if (_opacity == 0.) {
		return;
	}

	auto p = QPainter(this);
	p.setOpacity(_opacity);
	if (_textColorOverride) {
		p.setPen(*_textColorOverride);
	} else {
		p.setPen(_st.textFg);
	}
	const auto textWidth = _textWidth
		? _textWidth
		: (width() - _st.margin.left() - _st.margin.right());
	const auto textLeft = _textWidth
		? ((_st.align & Qt::AlignLeft)
			? _st.margin.left()
			: (_st.align & Qt::AlignHCenter)
			? ((width() - _textWidth) / 2)
			: (width() - _st.margin.right() - _textWidth))
		: _st.margin.left();
	const auto heightExceeded = _st.maxHeight
		&& (_st.maxHeight < _fullTextHeight || textWidth < _text.maxWidth());
	const auto renderElided = _breakEverywhere || heightExceeded;
	const auto lineHeight = std::max(
		_st.style.lineHeight,
		_st.style.font->height);
	const auto elisionHeight = !renderElided
		? 0
		: _st.maxHeight
		? std::max(_st.maxHeight, lineHeight)
		: height();
	const auto elisionLines = (renderElided && _elisionMiddle) ? 1 : 0;
	const auto paused = _animationsPausedCallback
		? _animationsPausedCallback()
		: WhichAnimationsPaused::None;
	_text.draw(p, {
		.position = { textLeft, _st.margin.top() },
		.availableWidth = textWidth,
		.align = _st.align,
		.clip = e->rect(),
		.palette = &_st.palette,
		.pre = _preCacheCallback ? _preCacheCallback().get() : nullptr,
		.blockquote = (_blockquoteCacheCallback
			? _blockquoteCacheCallback().get()
			: nullptr),
		.colors = _colors,
		.spoiler = Text::DefaultSpoilerCache(),
		.now = crl::now(),
		.pausedEmoji = (paused == WhichAnimationsPaused::CustomEmoji
			|| paused == WhichAnimationsPaused::All),
		.pausedSpoiler = (paused == WhichAnimationsPaused::Spoiler
			|| paused == WhichAnimationsPaused::All),
		.selection = shownSelection(),
		.elisionHeight = elisionHeight,
		.elisionLines = elisionLines,
		.elisionBreakEverywhere = renderElided && _breakEverywhere,
		.elisionMiddle = (elisionLines == 1),
	});
}

DividerLabel::DividerLabel(
	QWidget *parent,
	object_ptr<RpWidget> &&child,
	const style::margins &padding,
	const style::DividerBar &st,
	RectParts parts)
: PaddingWrap(parent, std::move(child), padding)
, _background(this, st::boxDividerHeight, st, parts) {
	setNaturalWidth(-1);
}

void DividerLabel::resizeEvent(QResizeEvent *e) {
	_background->lower();
	_background->setGeometry(rect());
	return PaddingWrap::resizeEvent(e);
}

void DividerLabel::wrappedNaturalWidthUpdated(int width) {
}

} // namespace Ui
