// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "base/timer.h"
#include "base/unique_qptr.h"
#include "ui/rp_widget.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/text/text.h"
#include "ui/click_handler.h"
#include "ui/widgets/box_content_divider.h"
#include "styles/style_widgets.h"

class QTouchEvent;

namespace Ui {

class PopupMenu;
class BoxContentDivider;

class CrossFadeAnimation {
public:
	struct Data {
		QImage full;
		std::vector<int> lineWidths;
		QPoint position;
		style::align align;
		style::font font;
		style::margins margin;
		int lineHeight = 0;
		int lineAddTop = 0;
	};

	CrossFadeAnimation(style::color bg, Data &&from, Data &&to);

	struct Part {
		QPixmap snapshot;
		QPoint position;
	};
	void addLine(Part was, Part now);

	void paintFrame(QPainter &p, float64 dt);
	void paintFrame(
		QPainter &p,
		float64 positionReady,
		float64 alphaWas,
		float64 alphaNow);

private:
	struct Line {
		Line(Part was, Part now) : was(std::move(was)), now(std::move(now)) {
		}
		Part was;
		Part now;
	};
	void paintLine(
		QPainter &p,
		const Line &line,
		float64 positionReady,
		float64 alphaWas,
		float64 alphaNow);

	style::color _bg;
	QList<Line> _lines;

};

class LabelSimple : public RpWidget {
public:
	LabelSimple(
		QWidget *parent,
		const style::LabelSimple &st = st::defaultLabelSimple,
		const QString &value = QString());

	QAccessible::Role accessibilityRole() override {
		return QAccessible::Role::StaticText;
	}
	QString accessibilityName() override {
		return _fullText;
	}

	// This method also resizes the label.
	void setText(const QString &newText, bool *outTextChanged = nullptr);

protected:
	void paintEvent(QPaintEvent *e) override;

private:
	QString _fullText;
	int _fullTextWidth;

	QString _text;
	int _textWidth;

	const style::LabelSimple &_st;

};

class FlatLabel : public RpWidget, public ClickHandlerHost {
public:
	FlatLabel(
		QWidget *parent,
		const style::FlatLabel &st = st::defaultFlatLabel,
		const style::PopupMenu &stMenu = st::defaultPopupMenu);

	FlatLabel(
		QWidget *parent,
		const QString &text,
		const style::FlatLabel &st = st::defaultFlatLabel,
		const style::PopupMenu &stMenu = st::defaultPopupMenu);

	FlatLabel(
		QWidget *parent,
		rpl::producer<QString> &&text,
		const style::FlatLabel &st = st::defaultFlatLabel,
		const style::PopupMenu &stMenu = st::defaultPopupMenu);
	FlatLabel(
		QWidget *parent,
		rpl::producer<TextWithEntities> &&text,
		const style::FlatLabel &st = st::defaultFlatLabel,
		const style::PopupMenu &stMenu = st::defaultPopupMenu,
		const Text::MarkedContext &context = {});

	QAccessible::Role accessibilityRole() override {
		return QAccessible::Role::StaticText;
	}
	QString accessibilityName() override {
		return _text.toString();
	}

	[[nodiscard]] const style::FlatLabel &st() const {
		return _st;
	}

	void setOpacity(float64 o);
	void setTextColorOverride(std::optional<QColor> color);

	void setText(const QString &text);
	void setMarkedText(
		const TextWithEntities &textWithEntities,
		Text::MarkedContext context = {});
	void setSelectable(bool selectable);
	void setDoubleClickSelectsParagraph(bool doubleClickSelectsParagraph);
	void setContextCopyText(const QString &copyText);
	void setBreakEverywhere(bool breakEverywhere);
	void setElisionMiddle(bool elisionMiddle);
	void setTryMakeSimilarLines(bool tryMakeSimilarLines);
	void setSkipBlock(int width, int height);
	void setColors(std::span<Text::SpecialColor> colors);
	enum class WhichAnimationsPaused {
		None,
		CustomEmoji,
		Spoiler,
		All,
	};
	void setAnimationsPausedCallback(Fn<WhichAnimationsPaused()> callback) {
		_animationsPausedCallback = std::move(callback);
		_drawnChanges.fire({});
	}

	[[nodiscard]] TextWithEntities toTextWithEntities(
		TextSelection selection) const;
	[[nodiscard]] int textMaxWidth() const;
	QMargins getMargins() const override;

	void setLink(uint16 index, const ClickHandlerPtr &lnk);
	void setLinksTrusted();

	using ClickHandlerFilter = Fn<bool(const ClickHandlerPtr&, Qt::MouseButton)>;
	void setClickHandlerFilter(ClickHandlerFilter &&filter);
	void overrideLinkClickHandler(Fn<void()> handler);
	void overrideLinkClickHandler(Fn<void(QString url)> handler);
	void clickLink(const ClickHandlerPtr &link, Qt::MouseButton button);

	// What there is to draw where the label is drawn by something else.
	struct Drawn {
		TextWithEntities text;
		std::vector<Text::String::LinkRange> links;
		std::optional<QColor> color;
		Text::CustomEmojiFactory customEmojiFactory;
		int customEmojiVersion = 0; // Another one each time they are set.
		bool similarLines = false;
	};
	// None when it looks or behaves like more than text with links, or has
	// custom emoji and they weren't asked for or can be paused.
	[[nodiscard]] std::optional<Drawn> drawn(bool customEmoji = false) const;
	[[nodiscard]] rpl::producer<> drawnChanges() const;

	// The label is updated when what is selected changes.
	[[nodiscard]] TextSelection shownSelection() const;
	[[nodiscard]] std::vector<Text::String::LinkRange> linkRanges() const;

	void setPreCache(Fn<not_null<Text::QuotePaintCache*>()> make);
	void setBlockquoteCache(Fn<not_null<Text::QuotePaintCache*>()> make);

	struct ContextMenuRequest {
		not_null<PopupMenu*> menu;
		ClickHandlerPtr link;
		TextSelection selection;
		bool uponSelection = false;
		bool fullSelection = false;
	};
	void setContextMenuHook(Fn<void(ContextMenuRequest)> hook);
	void fillContextMenu(ContextMenuRequest request);

	// ClickHandlerHost interface
	void clickHandlerActiveChanged(const ClickHandlerPtr &action, bool active) override;
	void clickHandlerPressedChanged(const ClickHandlerPtr &action, bool pressed) override;

	[[nodiscard]] CrossFadeAnimation::Data crossFadeData(
		style::color bg,
		QPoint basePosition = QPoint());

	static std::unique_ptr<CrossFadeAnimation> CrossFade(
		not_null<FlatLabel*> from,
		not_null<FlatLabel*> to,
		style::color bg,
		QPoint fromPosition = QPoint(),
		QPoint toPosition = QPoint());

	[[nodiscard]] std::vector<int> countLineWidths() const;

protected:
	void paintEvent(QPaintEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void mouseDoubleClickEvent(QMouseEvent *e) override;
	void enterEventHook(QEnterEvent *e) override;
	void leaveEventHook(QEvent *e) override;
	void focusOutEvent(QFocusEvent *e) override;
	void focusInEvent(QFocusEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;
	void contextMenuEvent(QContextMenuEvent *e) override;
	bool eventHook(QEvent *e) override; // calls touchEvent when necessary
	bool handleTouchEvent(QTouchEvent *e);
	bool eventFilter(QObject *receiver, QEvent *e) override;

	int resizeGetHeight(int newWidth) override;

	void copySelectedText();
	void copyContextText();

	void touchSelect();

	void executeDrag();

private:
	void init();
	void textUpdated();

	[[nodiscard]] QTouchEvent *checkTouchEvent(QEvent *e);
	void startTouchInProgress();
	void cancelTouchInProgress();

	Text::StateResult dragActionUpdate();
	Text::StateResult dragActionStart(const QPoint &p, Qt::MouseButton button);
	Text::StateResult dragActionFinish(const QPoint &p, Qt::MouseButton button);
	void updateHover(const Text::StateResult &state);
	Text::StateResult getTextState(const QPoint &m) const;
	void refreshCursor(bool uponSymbol);

	int countTextWidth(int newWidth) const;
	int countTextHeight(int textWidth);
	void refreshSize();
	bool allowTextSelectionByHandler(const ClickHandlerPtr &handler) const;

	enum class ContextMenuReason {
		FromEvent,
		FromTouch,
	};
	void showContextMenu(QContextMenuEvent *e, ContextMenuReason reason);

	Text::String _text;
	Text::CustomEmojiFactory _customEmojiFactory;
	int _customEmojiVersion = 0;
	const style::FlatLabel &_st;
	const style::PopupMenu &_stMenu;
	std::optional<QColor> _textColorOverride;
	float64 _opacity = 1.;

	int _textWidth = 0;
	int _fullTextHeight = 0;
	bool _breakEverywhere = false;
	bool _elisionMiddle = false;
	bool _tryMakeSimilarLines = false;
	int _skipBlockWidth = 0;
	int _skipBlockHeight = 0;
	std::span<Text::SpecialColor> _colors;
	rpl::event_stream<> _drawnChanges;

	style::cursor _cursor = style::cur_default;
	bool _selectable = false;
	TextSelection _selection, _savedSelection;
	TextSelectType _selectionType = TextSelectType::Letters;
	bool _doubleClickSelectsParagraph = false;

	enum DragAction {
		NoDrag = 0x00,
		PrepareDrag = 0x01,
		Dragging = 0x02,
		Selecting = 0x04,
	};
	DragAction _dragAction = NoDrag;
	QPoint _dragStartPosition;
	uint16 _dragSymbol = 0;
	bool _dragWasInactive = false;

	QPoint _lastMousePos;

	QPoint _trippleClickPoint;
	base::Timer _trippleClickTimer;

	base::unique_qptr<PopupMenu> _contextMenu;
	Fn<void(ContextMenuRequest)> _contextMenuHook;
	QString _contextCopyText;

	ClickHandlerFilter _clickHandlerFilter;
	Fn<WhichAnimationsPaused()> _animationsPausedCallback;

	Fn<not_null<Text::QuotePaintCache*>()> _preCacheCallback;
	Fn<not_null<Text::QuotePaintCache*>()> _blockquoteCacheCallback;

	// text selection and context menu by touch support (at least Windows Surface tablets)
	bool _touchSelect = false;
	bool _touchInProgress = false;
	QPoint _touchStart, _touchPrevPos, _touchPos;
	base::Timer _touchSelectTimer;

};

class DividerLabel : public PaddingWrap<> {
public:
	DividerLabel(
		QWidget *parent,
		object_ptr<RpWidget> &&child,
		const style::margins &padding,
		const style::DividerBar &st = st::defaultDividerBar,
		RectParts parts = RectPart::Top | RectPart::Bottom);

	[[nodiscard]] not_null<const BoxContentDivider*> background() const {
		return _background.data();
	}

protected:
	void resizeEvent(QResizeEvent *e) override;

private:
	void wrappedNaturalWidthUpdated(int width) override;

	object_ptr<BoxContentDivider> _background;

};

} // namespace Ui
