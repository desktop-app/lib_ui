// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "ui/text/text.h"
#include "ui/text/text_block.h"
#include "ui/text/text_custom_emoji.h"

#include "ui/text/text_shaper.h"

namespace Ui::Text {

inline constexpr auto kQuoteCollapsedLines = 3;

class AbstractBlock;

struct FixedRange {
	Fixed from;
	Fixed till;

	[[nodiscard]] bool empty() const {
		return (till <= from);
	}
};

[[nodiscard]] FixedRange Intersected(FixedRange a, FixedRange b);
[[nodiscard]] bool Intersects(FixedRange a, FixedRange b);
[[nodiscard]] FixedRange United(FixedRange a, FixedRange b);
[[nodiscard]] bool Distinct(FixedRange a, FixedRange b);

class Renderer final {
public:
	explicit Renderer(const Ui::Text::String &t);
	~Renderer();

	void draw(QPainter &p, const PaintContext &context);
	[[nodiscard]] StateResult getState(
		QPoint point,
		GeometryDescriptor geometry,
		StateRequest request);
	[[nodiscard]] std::vector<QRect> highlightRects(
		std::span<const TextSelection> ranges,
		const HighlightRectsRequest &request);
	[[nodiscard]] std::vector<LetterRect> letterRects(
		TextSelection range,
		const HighlightRectsRequest &request);
	[[nodiscard]] std::vector<QuotePlate> quotePlates(
		const HighlightRectsRequest &request);

private:
	static constexpr int kSpoilersRectsSize = 512;

	struct BidiControl;
	struct HighlightBatch;
	enum class Pass : uchar {
		Whole,
		Grounds,
		Letters,
	};

	void enumerate();
	void enumerateBatch(
		HighlightBatch &batch,
		const HighlightRectsRequest &request);

	[[nodiscard]] crl::time now() const;
	void initNextParagraph(
		Blocks::const_iterator i,
		int16 paragraphIndex,
		Qt::LayoutDirection direction);
	void initNextLine();
	void resolveLineGeometry(uint16 lineEnd);
	[[nodiscard]] float64 deviceRatio() const;
	void initParagraphBidi();
	[[nodiscard]] LineShaper &prepareLineShaper(
		std::optional<LineShaper> &fresh,
		QString &lineText,
		int lineStart,
		int lineLength);
	bool drawLine(
		uint16 lineEnd,
		Blocks::const_iterator blocksEnd);
	bool drawLinePostprocessed(
		uint16 lineEnd,
		Blocks::const_iterator blocksEnd);
	void lookupLineEdge(uint16 lineEnd, bool pastLineEnd);
	[[nodiscard]] FixedRange findSelectObjectRange(
		const Item &item,
		std::vector<Block>::const_iterator blockIt,
		Fixed x,
		TextSelection selection) const;
	[[nodiscard]] FixedRange findSelectTextRange(
		const Item &item,
		const ShapedItem &shaped,
		int drawFrom,
		int drawTill,
		Fixed x,
		Fixed itemWidth,
		TextSelection selection) const;
	[[nodiscard]] bool collectLineHighlights(
		const QString &lineText,
		int lineStart,
		int lineLength,
		Fixed x,
		bool emptyLine);
	void appendTextHighlights(
		const Item &item,
		const ShapedItem &shaped,
		int drawFrom,
		int drawTill,
		Fixed x,
		Fixed itemWidth);
	void appendObjectHighlight(
		const Item &item,
		std::vector<Block>::const_iterator blockIt,
		Fixed x);
	void appendTextLetters(
		const Item &item,
		const ShapedItem &shaped,
		int drawFrom,
		int drawTill,
		Fixed x,
		Fixed itemWidth);
	void appendLetter(int from, int till, Fixed left, Fixed right);
	void fillSelectRange(FixedRange range);
	void fillSelectRange(FixedRange range, int top, int height);
	void pushHighlightRange(FixedRange range);
	void pushSpoilerRange(
		FixedRange range,
		FixedRange selected,
		bool isElidedItem,
		bool rtl);
	void fillRectsFromRanges();
	void fillRectsFromRanges(
		QVarLengthArray<QRect, kSpoilersRectsSize> &rects,
		QVarLengthArray<FixedRange> &ranges);
	void paintSpoilerRects();
	void paintSpoilerRects(
		const QVarLengthArray<QRect, kSpoilersRectsSize> &rects,
		const style::color &color,
		int index);
	void composeHighlightPath();
	[[nodiscard]] const AbstractBlock *markBlockForElisionGetEnd(
		int blockIndex);
	void setElideBidi(int elideStart);
	void prepareElidedLine(
		QString &lineText,
		int lineStart,
		int &lineLength,
		const AbstractBlock *&endBlock,
		int recursed = 0);
	void prepareElisionAt(
		QString &lineText,
		int &lineLength,
		uint16 position);
	void restoreAfterElided();

	void fillParagraphBg(int paddingBottom);

	void applyBlockProperties(not_null<const AbstractBlock*> block);
	[[nodiscard]] ClickHandlerPtr lookupLink(
		const AbstractBlock *block) const;

	const String *_t = nullptr;
	GeometryDescriptor _geometry;
	SpoilerData *_spoiler = nullptr;
	SpoilerMessCache *_spoilerCache = nullptr;
	QPainter *_p = nullptr;
	const style::TextPalette *_palette = nullptr;
	std::span<SpecialColor> _colors;
	bool _pausedEmoji = false;
	bool _pausedSpoiler = false;
	bool _selectedKeepsProgress = false;
	style::align _align = style::al_topleft;
	QPen _originalPen;
	QPen _originalPenSelected;
	QPen _quoteLinkPenOverride;
	const QPen *_currentPen = nullptr;
	const QPen *_currentPenSelected = nullptr;
	struct {
		const QBrush *brush = nullptr;
		const QBrush *brushSelected = nullptr;
		bool spoiler = false;
		bool selectActiveBlock = false; // For monospace.
	} _background;
	int _yFrom = 0;
	int _yTo = 0;
	TextSelection _selection = { 0, 0 };
	Pass _pass = Pass::Whole;
	ProgressPens _progress;
	bool _fullWidthSelection = true;
	HighlightInfoRequest *_highlight = nullptr;
	HighlightBatch *_batch = nullptr;
	const QChar *_str = nullptr;
	mutable crl::time _cachedNow = 0;
	float64 _spoilerOpacity = 0.;
	QVarLengthArray<FixedRange> _spoilerRanges;
	QVarLengthArray<FixedRange> _spoilerSelectedRanges;
	QVarLengthArray<FixedRange> _highlightRanges;
	QVarLengthArray<QRect, kSpoilersRectsSize> _spoilerRects;
	QVarLengthArray<QRect, kSpoilersRectsSize> _spoilerSelectedRects;
	QVarLengthArray<QRect, kSpoilersRectsSize> _highlightRects;

	std::optional<CustomEmoji::Context> _customEmojiContext;
	const Fn<bool(QRect)> *_repaintEmoji = nullptr;
	int _customEmojiSkip = 0;
	int _indexOfElidedBlock = -1; // For spoilers.

	// current paragraph data
	Blocks::const_iterator _paragraphStartBlock;
	Qt::LayoutDirection _paragraphDirection = Qt::LayoutDirectionAuto;
	int _paragraphStart = 0;
	int _paragraphLength = 0;
	Paragraph _paragraph;
	QFont _drawFont;

	// current quote data
	QuoteDetails *_quote = nullptr;
	Qt::LayoutDirection _quoteDirection = Qt::LayoutDirectionAuto;
	int _quoteShift = 0;
	int _quoteIndex = 0;
	QMargins _quotePadding;
	int _quoteLinesLeft = -1;
	int _quoteTop = 0;
	int _quoteLineTop = 0;
	QuotePaintCache *_quotePreCache = nullptr;
	QuotePaintCache *_quoteBlockquoteCache = nullptr;
	std::vector<QuotePlate> *_quotePlates = nullptr;
	int _quotePlateIndex = 0;
	bool _skipQuotePlates = false;
	bool _quotePreValid = false;
	bool _quoteBlockquoteValid = false;

	ClickHandlerPtr _quoteExpandLink;
	bool _quoteExpandLinkLookup = false;

	// current line data
	style::font _f;
	int _startLeft = 0;
	int _startTop = 0;
	int _startLineWidth = 0;
	Fixed _x, _wLeft, _last_rPadding;
	int _y = 0;
	Fixed _yDelta = 0;
	int _lineIndex = 0;
	int _lineHeight = 0;
	Fixed _lineAscent = 0;
	int _fontHeight = 0;
	int _linesRoom = 0;
	bool _breakEverywhere = false;
	bool _elidedLine = false;

	// elided hack support
	int _blocksSize = 0;
	int _elideSavedIndex = 0;
	std::optional<Block> _elideSavedBlock;

	int _lineStart = 0;
	int _localFrom = 0;
	int _lineStartBlock = 0;
	Fixed _lineStartPadding = 0;
	Fixed _lineWidth = 0;

	// link and symbol resolve
	Fixed _lookupX = 0;
	int _lookupY = 0;
	bool _lookupSymbol = false;
	bool _lookupLink = false;
	StateRequest _lookupRequest;
	StateResult _lookupResult;

	bool _elisionMiddle = false;

	const LinePostprocess *_linePostprocess = nullptr;
	LayoutCache *_layoutCache = nullptr;

};

} // namespace Ui::Text
