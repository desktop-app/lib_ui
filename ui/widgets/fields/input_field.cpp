// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/fields/input_field.h"

#include "base/platform/base_platform_info.h"
#include "base/qt/qt_common_adapters.h"
#include "base/invoke_queued.h"
#include "base/qt_signal_producer.h"
#include "base/random.h"
#include "emoji_suggestions_helper.h"
#include "styles/palette.h"
#include "ui/platform/ui_platform_utility.h"
#include "ui/text/text.h"
#include "ui/text/text_html_tags.h"
#include "ui/text/text_renderer.h" // kQuoteCollapsedLines
#include "ui/widgets/fields/custom_field_object.h"
#include "ui/widgets/fields/field_document.h"
#include "ui/widgets/fields/input_field_formats.h"
#include "ui/widgets/fields/input_field_tags.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/basic_click_handlers.h"
#include "ui/emoji_config.h"
#include "ui/integration.h"
#include "ui/painter.h"
#include "ui/qt_object_factory.h"
#include "ui/screen_reader_mode.h"
#include "ui/ui_utility.h"

#include "styles/style_widgets.h"

#include <QtCore/QMimeData>
#include <QtCore/QRegularExpression>
#include <QtCore/QtMath>
#include <QtGui/QClipboard>
#include <QtGui/QPixmapCache>
#include <QtGui/QRawFont>
#include <QtGui/QTextBlock>
#include <QtGui/QTextDocumentFragment>
#include <QtWidgets/QApplication>
#include <QtWidgets/QCommonStyle>
#include <QtWidgets/QMenu>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QTextEdit>

#include <crl/crl_async.h>

namespace Ui {

using namespace FieldTags;

namespace {

class InputDocument : public QTextDocument {
public:
	InputDocument(QObject *parent, const style::InputField &st);

protected:
	QVariant loadResource(int type, const QUrl &name) override;

private:
	const style::InputField &_st;
	std::map<QUrl, QVariant> _emojiCache;
	rpl::lifetime _lifetime;

};

InputDocument::InputDocument(QObject *parent, const style::InputField &st)
: QTextDocument(parent)
, _st(st) {
	Emoji::Updated(
	) | rpl::on_next([=] {
		_emojiCache.clear();
	}, _lifetime);
}

QVariant InputDocument::loadResource(int type, const QUrl &name) {
	if (type != QTextDocument::ImageResource
		|| name.scheme() != qstr("emoji")) {
		return QTextDocument::loadResource(type, name);
	}
	const auto i = _emojiCache.find(name);
	if (i != _emojiCache.end()) {
		return i->second;
	}
	auto result = [&] {
		if (const auto emoji = Emoji::FromUrl(name.toDisplayString())) {
			const auto height = std::max(
				_st.style.font->height * style::DevicePixelRatio(),
				Emoji::GetSizeNormal());
			return QVariant(Emoji::SinglePixmap(emoji, height));
		}
		return QVariant();
	}();
	_emojiCache.emplace(name, result);
	return result;
}

[[nodiscard]] bool StartsWithPre(not_null<QTextDocument*> document) {
	const auto format = document->firstBlock().blockFormat();
	const auto tag = format.property(kQuoteFormatId).toString();
	return IsTagPre(FindBlockTag(tag));
}

template <typename Iterator>
QString AccumulateText(Iterator begin, Iterator end) {
	auto result = QString();
	result.reserve(end - begin);
	for (auto i = end; i != begin;) {
		result.push_back(*--i);
	}
	return result;
}

QTextImageFormat PrepareEmojiFormat(EmojiPtr emoji, int emojiHeight) {
	const auto factor = style::DevicePixelRatio();
	const auto size = std::max(emojiHeight * factor, Emoji::GetSizeNormal());
	const auto width = Emoji::GetSizeNormal() + st::emojiPadding * factor * 2;
	auto result = QTextImageFormat();
	result.setWidth(width / factor);
	result.setHeight(size / factor);
	result.setName(emoji->toUrl());
	result.setVerticalAlignment(QTextCharFormat::AlignTop);
	return result;
}

QTextImageFormat PrepareEmojiFormat(EmojiPtr emoji, style::font font) {
	return PrepareEmojiFormat(emoji, font->height);
}

[[nodiscard]] QTextCharFormat PrepareTagFormat(
		const style::InputField &st,
		QStringView tag,
		bool instantViewEditorTagsEnabled) {
	auto result = QTextCharFormat();
	auto font = st.style.font;
	auto color = std::optional<QColor>();
	auto bg = std::optional<QColor>();
	auto vertical = QTextCharFormat::AlignNormal;
	auto replaceWhat = QString();
	auto replaceWith = QString();
	const auto applyOne = [&](QStringView tag) {
		if (IsCustomEmojiLink(tag)) {
			replaceWhat = tag.toString();
			replaceWith = MakeUniqueCustomEmojiLink(tag);
			result.setObjectType(kCustomEmojiFormat);
			result.setProperty(kCustomEmojiLink, replaceWith);
			result.setProperty(
				kCustomEmojiId,
				CustomEmojiIdFromLink(replaceWith));
			vertical = QTextCharFormat::AlignTop;
		} else if (IsValidMarkdownLink(tag)) {
			color = st::defaultTextPalette.linkFg->c;
		} else if (tag == kTagBold) {
			font = font->bold();
		} else if (tag == kTagItalic) {
			font = font->italic();
		} else if (tag == kTagUnderline) {
			font = font->underline();
		} else if (tag == kTagStrikeOut) {
			font = font->strikeout();
		} else if (tag == kTagCode || IsTagPre(tag)) {
			color = st::defaultTextPalette.monoFg->c;
			font = font->monospace();
		} else if (instantViewEditorTagsEnabled) {
			if (tag == InputField::kTagIvMarked) {
				bg = st.textMarkBg->c;
			} else if (tag == InputField::kTagIvSubscript) {
				vertical = QTextCharFormat::AlignSubScript;
			} else if (tag == InputField::kTagIvSuperscript) {
				vertical = QTextCharFormat::AlignSuperScript;
			} else if (tag == InputField::kTagIvMath) {
				color = st::defaultTextPalette.monoFg->c;
			} else if (InputField::IsInstantViewAnchorLink(tag)) {
				color = st::defaultTextPalette.linkFg->c;
			}
		}
	};
	auto tags = TextUtilities::SplitTags(tag);
	if (!instantViewEditorTagsEnabled) {
		tags.erase(ranges::remove_if(tags, [](QStringView tag) {
			return InputField::IsInstantViewEditorTag(tag);
		}), tags.end());
	}
	for (const auto &tag : tags) {
		applyOne(tag);
	}
	const auto filteredTag = TextUtilities::JoinTag(tags);
	const auto script = (vertical == QTextCharFormat::AlignSubScript)
		|| (vertical == QTextCharFormat::AlignSuperScript);
	if (script) {
		auto adjusted = QFont(font);
		const auto target = font->suborsuper()->f;
		if (const auto pixels = target.pixelSize(); pixels > 0) {
			adjusted.setPixelSize(int(base::SafeRound(pixels * 3. / 2.)));
		} else if (const auto points = target.pointSize(); points > 0) {
			adjusted.setPointSize(int(base::SafeRound(points * 3. / 2.)));
		}
		result.setFont(adjusted);
	} else {
		result.setFont(font);
	}
	result.setVerticalAlignment(vertical);
	result.setForeground(color.value_or(st.textFg->c));
	auto value = filteredTag;
	result.setProperty(
		kTagProperty,
		(replaceWhat.isEmpty()
			? value
			: value.replace(replaceWhat, replaceWith)));
	if (bg) {
		result.setBackground(*bg);
	} else {
		result.setBackground(QBrush());
	}
	if (result.objectType() == kCustomEmojiFormat) {
		result.setVerticalAlignment(QTextCharFormat::AlignTop);
	}
	return result;
}

[[nodiscard]] int CollapsedQuoteCutoff(const style::InputField &st) {
	return (Text::kQuoteCollapsedLines + 0.8) * st.style.font->height;
}

[[nodiscard]] int BlockLineHeight(const style::InputField &st) {
	return (st.style.lineHeight > 0)
		? std::max(st.style.lineHeight, st.style.font->height)
		: st.style.font->height;
}

[[nodiscard]] float64 QTextEditLineAscent(
		const style::font &font,
		int lineHeight) {
	const auto fixedLineHeight = float64(std::max(lineHeight, font->height));
	const auto leading = std::max(font->fleading.toReal(), 0.);
	return std::clamp(
		(fixedLineHeight * 4 / 5) - leading,
		0.,
		fixedLineHeight);
}

[[nodiscard]] Qt::Alignment HorizontalTextAlign(style::align align) {
	const auto horizontal = align
		& (Qt::AlignLeft
			| Qt::AlignRight
			| Qt::AlignHCenter
			| Qt::AlignJustify);
	return (horizontal != 0) ? horizontal : Qt::AlignLeft;
}

void SetBlockMargins(QTextBlockFormat &format, const style::QuoteStyle &st) {
	format.setLeftMargin(st.padding.left());
	format.setTopMargin(st.padding.top()
		+ st.header
		+ st.verticalSkip
		+ st.verticalSkip // Those are overlapping margins, not paddings :(
		+ st.padding.bottom());
	format.setRightMargin(st.padding.right());
	format.setBottomMargin(st.padding.bottom()
		+ st.verticalSkip
		+ st.verticalSkip // Those are overlapping margins, not paddings :(
		+ st.padding.top());
}

[[nodiscard]] QRect ExtendForPaint(QRect rect, const style::QuoteStyle &st) {
	return rect.marginsAdded(
		st.padding + QMargins(0, st.header, 0, 0)
	).translated(st.padding.left(), 0);
}

[[nodiscard]] QTextBlockFormat PrepareBlockFormat(
		const style::InputField &st,
		QStringView tag = {},
		int quoteId = -1) {
	static auto AutoincrementId = 0;
	auto result = QTextBlockFormat();
	if (tag != kTagBlockquoteCollapsed) {
		result.setLineHeight(
			BlockLineHeight(st),
			QTextBlockFormat::FixedHeight);
	}
	result.setAlignment(HorizontalTextAlign(st.textAlign));
	const auto id = (quoteId < 0) ? ++AutoincrementId : quoteId;
	if (tag == kTagBlockquote || tag == kTagBlockquoteCollapsed) {
		result.setProperty(kQuoteFormatId, tag.toString());
		result.setProperty(kQuoteId, id);
		SetBlockMargins(result, st.style.blockquote);
	} else if (IsTagPre(tag)) {
		result.setProperty(kQuoteFormatId, tag.toString());
		result.setProperty(kQuoteId, id);
		result.setProperty(kPreLanguage, tag.mid(kTagPre.size()).toString());
		SetBlockMargins(result, st.style.pre);
	}
	return result;
}

} // namespace

bool IsBlockTag(QStringView tag) {
	return (tag == kTagBlockquote)
		|| (tag == kTagBlockquoteCollapsed)
		|| IsTagPre(tag);
}

bool HasBlockTag(const QTextBlock &block) {
	return HasBlockTag(
		block.blockFormat().property(kQuoteFormatId).toString());
}

// kTagUnderline is not used for Markdown.

const QString InputField::kTagBold = u"**"_q;
const QString InputField::kTagItalic = u"__"_q;
const QString InputField::kTagUnderline = u"^^"_q;
const QString InputField::kTagStrikeOut = u"~~"_q;
const QString InputField::kTagCode = u"`"_q;
const QString InputField::kTagPre = u"```"_q;
const QString InputField::kTagSpoiler = u"||"_q;
const QString InputField::kTagBlockquote = u">"_q;
const QString InputField::kTagBlockquoteCollapsed = u">^"_q;
const QString InputField::kTagIvMarked = u"iv-marked"_q;
const QString InputField::kTagIvSubscript = u"iv-subscript"_q;
const QString InputField::kTagIvSuperscript = u"iv-superscript"_q;
const QString InputField::kTagIvMath = u"iv-math"_q;
const QString InputField::kCustomEmojiTagStart = u"custom-emoji://"_q;
const QString InputField::kCustomDateTagStart = u"custom-date://"_q;
const int InputField::kCollapsedQuoteFormat = ::Ui::kCollapsedQuoteFormat;
const int InputField::kCustomEmojiFormat = ::Ui::kCustomEmojiFormat;
const int InputField::kCustomEmojiId = ::Ui::kCustomEmojiId;
const int InputField::kCustomEmojiLink = ::Ui::kCustomEmojiLink;
const int InputField::kQuoteId = ::Ui::kQuoteId;
const int InputField::kMisspelledProperty = ::Ui::kMisspelledProperty;

class InputField::Inner final : public QTextEdit {
public:
	Inner(not_null<InputField*> parent) : QTextEdit(parent) {
	}

protected:
	bool viewportEvent(QEvent *e) override {
		return outer()->viewportEventInner(e);
	}
	void focusInEvent(QFocusEvent *e) override {
		return outer()->focusInEventInner(e);
	}
	void focusOutEvent(QFocusEvent *e) override {
		return outer()->focusOutEventInner(e);
	}
	void keyPressEvent(QKeyEvent *e) override {
		return outer()->keyPressEventInner(e);
	}
	void contextMenuEvent(QContextMenuEvent *e) override {
		return outer()->contextMenuEventInner(e);
	}
	void dropEvent(QDropEvent *e) override {
		return outer()->dropEventInner(e);
	}
	void inputMethodEvent(QInputMethodEvent *e) override {
		return outer()->inputMethodEventInner(e);
	}
	void paintEvent(QPaintEvent *e) override {
		return outer()->paintEventInner(e);
	}

	void mousePressEvent(QMouseEvent *e) override {
		return outer()->mousePressEventInner(e);
	}
	void mouseReleaseEvent(QMouseEvent *e) override {
		return outer()->mouseReleaseEventInner(e);
	}
	void mouseMoveEvent(QMouseEvent *e) override {
		return outer()->mouseMoveEventInner(e);
	}
	void leaveEvent(QEvent *e) override {
		return outer()->leaveEventInner(e);
	}

	bool canInsertFromMimeData(const QMimeData *source) const override {
		return outer()->canInsertFromMimeDataInner(source);
	}
	void insertFromMimeData(const QMimeData *source) override {
		return outer()->insertFromMimeDataInner(source);
	}
	QMimeData *createMimeDataFromSelection() const override {
		return outer()->createMimeDataFromSelectionInner();
	}

private:
	not_null<InputField*> outer() const {
		return static_cast<InputField*>(parentWidget());
	}
	friend class InputField;

};

QImage MisspelledMark(
		const QColor &color,
		qreal factor,
		qreal descent,
		qreal ratio) {
	if constexpr (::Platform::IsMac()) {
		constexpr auto kMarkerHeight = 3.;

		const auto height = kMarkerHeight * factor;
		const auto width = height + 1;
		const auto size = QSizeF(
			int(std::ceil(width)),
			int(std::floor(height)));
		auto result = QImage(
			(size * ratio).toSize(),
			QImage::Format_ARGB32_Premultiplied);
		result.setDevicePixelRatio(ratio);
		result.fill(Qt::transparent);
		{
			auto p = QPainter(&result);
			p.setPen(Qt::NoPen);
			p.setBrush(color);
			p.setRenderHints(
				QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
			const auto side = int(std::floor(height));
			p.drawEllipse(0, 0, side, side);
		}
		return result;
	}

	constexpr auto kMarkerWidth = 4.;
	constexpr auto kMarkerHeight = 2.;

	const auto x1 = (kMarkerWidth * -3 / 8) * factor;
	const auto y1 = (kMarkerHeight * 3 / 4) * factor;
	const auto cY = (kMarkerHeight * 1 / 4) * factor;
	const auto c1X1 = (kMarkerWidth * -1 / 8) * factor;
	const auto c1X2 = (kMarkerWidth * 3 / 8) * factor;
	const auto c1X3 = (kMarkerWidth * 7 / 8) * factor;
	const auto c2X1 = (kMarkerWidth * 1 / 8) * factor;
	const auto c2X2 = (kMarkerWidth * 5 / 8) * factor;
	const auto c2X3 = (kMarkerWidth * 9 / 8) * factor;

	auto path = QPainterPath();
	path.moveTo(x1, y1);
	path.cubicTo(c1X1, y1, c1X1, cY, c2X1, cY);
	path.cubicTo(c1X2, cY, c1X2, y1, c2X2, y1);
	path.cubicTo(c1X3, y1, c1X3, cY, c2X3, cY);

	auto result = QImage(
		(QSizeF(kMarkerWidth * factor, descent) * ratio).toSize(),
		QImage::Format_ARGB32_Premultiplied);
	result.setDevicePixelRatio(ratio);
	result.fill(Qt::transparent);
	{
		auto pen = QPen(color);
		pen.setCapStyle(Qt::RoundCap);
		pen.setJoinStyle(Qt::RoundJoin);
		pen.setWidthF(factor);

		auto p = QPainter(&result);
		p.setPen(pen);
		p.setRenderHint(QPainter::Antialiasing);
		p.translate(0, descent - (kMarkerHeight * factor));
		p.drawPath(path);
	}

	return result;
}

class InputField::Owner final : public FieldDocumentOwner {
public:
	explicit Owner(not_null<InputField*> field) : _field(field) {
	}

	QTextCursor textCursor() const override {
		return _field->_inner->textCursor();
	}
	void setTextCursor(const QTextCursor &cursor) override {
		_field->_inner->setTextCursor(cursor);
	}
	void ensureCursorVisible() override {
		_field->_inner->ensureCursorVisible();
	}

	QTextCharFormat tagFormat(QStringView tag) const override;
	QTextCharFormat clearedFormat() const override;
	QTextBlockFormat blockFormat(
		QStringView tag,
		int quoteId) const override;
	QTextCharFormat emojiFormat(EmojiPtr emoji) const override;
	QTextCharFormat emojiFormatBeside(
		EmojiPtr emoji,
		const QTextCharFormat &format) const override;
	void setCommonLook(QTextCharFormat &format) const override;

	bool hasObjects() const override {
		return _field->_customObject != nullptr;
	}
	void setCollapsedText(int quoteId, TextWithTags text) override;
	const TextWithTags &collapsedText(int quoteId) const override;
	void clearObjects() override;

	void undoRedo(bool redo) override;

	void formattingStarted() override;
	void formattingFinished() override;
	void documentFormatted() override {
		_field->updateRootFrameFormat();
	}

	void contentsChanging() override {
		_field->setErrorShown(false);
	}
	void spoilersRead() override {
		_field->refreshSpoilerOverlay();
	}
	void textChanged() override {
		_field->_changes.fire({});
	}
	void contentsChanged() override;
	void checkContentHeight() override {
		_field->checkContentHeight();
	}
	void documentChanged(DocumentChangeInfo info) override {
		_field->_documentContentsChanges.fire_copy(info);
	}
	void markdownReplaced(const MarkdownTag &tag) override {
		_field->_markdownTagApplies.fire_copy(tag);
	}
	void textActionsUpdated() override {
		Integration::Instance().textActionsUpdated();
	}

	bool canEditLink(
		EditLinkSelection selection,
		const TextWithTags &text,
		const QString &link) const override;
	void editLanguage(
		const QString &now,
		Fn<void(QString)> save) override;

private:
	const not_null<InputField*> _field;
	std::optional<QSizeF> _pageSize;

};

QTextCharFormat InputField::Owner::tagFormat(QStringView tag) const {
	return PrepareTagFormat(
		_field->_st,
		tag,
		_field->_rules->instantViewEditorTagsEnabled());
}

QTextCharFormat InputField::Owner::clearedFormat() const {
	const auto &st = _field->_st;
	auto format = QTextCharFormat();
	format.setProperty(kTagProperty, QString());
	format.setProperty(kReplaceTagId, QString());
	format.setForeground(st.textFg);
	format.setBackground(QBrush());
	format.setFont(st.style.font);
	format.setVerticalAlignment(QTextCharFormat::AlignNormal);
	return format;
}

QTextBlockFormat InputField::Owner::blockFormat(
		QStringView tag,
		int quoteId) const {
	return PrepareBlockFormat(_field->_st, tag, quoteId);
}

QTextCharFormat InputField::Owner::emojiFormat(EmojiPtr emoji) const {
	return PrepareEmojiFormat(emoji, _field->_st.style.font);
}

QTextCharFormat InputField::Owner::emojiFormatBeside(
		EmojiPtr emoji,
		const QTextCharFormat &format) const {
	return PrepareEmojiFormat(emoji, QFontMetrics(format.font()).height());
}

void InputField::Owner::setCommonLook(QTextCharFormat &format) const {
	format.setFont(_field->_st.style.font);
	format.setForeground(_field->_st.textFg);
	format.setBackground(QBrush());
}

void InputField::Owner::setCollapsedText(int quoteId, TextWithTags text) {
	_field->_customObject->setCollapsedText(quoteId, std::move(text));
}

const TextWithTags &InputField::Owner::collapsedText(int quoteId) const {
	return _field->_customObject->collapsedText(quoteId);
}

void InputField::Owner::clearObjects() {
	if (const auto object = _field->_customObject.get()) {
		object->clearEmoji();
		object->clearQuotes();
	}
}

void InputField::Owner::undoRedo(bool redo) {
	if (redo) {
		_field->_inner->redo();
	} else {
		_field->_inner->undo();
	}
}

void InputField::Owner::formattingStarted() {
	const auto document = _field->_inner->document();
	if (!_pageSize && !document->pageSize().isNull()) {
		_pageSize = document->pageSize();
	}
	PrepareFormattingOptimization(document);
}

void InputField::Owner::formattingFinished() {
	const auto document = _field->_inner->document();
	if (const auto was = base::take(_pageSize)) {
		if (document->pageSize() != *was) {
			document->setPageSize(*was);
		}
	}
}

void InputField::Owner::contentsChanged() {
	_field->checkContentHeight();
	_field->startPlaceholderAnimation();
	if (_field->_rules->textWithTags().text.isEmpty()) {
		if (const auto object = _field->_customObject.get()) {
			object->clearEmoji();
		}
	}
	Integration::Instance().textActionsUpdated();
}

bool InputField::Owner::canEditLink(
		EditLinkSelection selection,
		const TextWithTags &text,
		const QString &link) const {
	Expects(_field->_editLinkCallback != nullptr);

	return _field->_editLinkCallback(
		selection,
		text,
		link,
		EditLinkAction::Check);
}

void InputField::Owner::editLanguage(
		const QString &now,
		Fn<void(QString)> save) {
	if (const auto edit = _field->_editLanguageCallback) {
		edit(now, std::move(save));
	}
}

#ifndef QT_SPELLCHECK_UNDERLINE_FROM_CHROME
// Kept in the cache of pixmaps, so that a run of any length is a filled
// rectangle.
[[nodiscard]] QPixmap MisspelledMarker(
		const QColor &color,
		qreal factor,
		qreal descent,
		qreal ratio) {
	const auto key = u"ui_misspelled_%1_%2_%3_%4"_q
		.arg(color.name(QColor::HexArgb))
		.arg(factor)
		.arg(descent)
		.arg(ratio);
	auto result = QPixmap();
	if (!QPixmapCache::find(key, &result)) {
		result = QPixmap::fromImage(
			MisspelledMark(color, factor, descent, ratio),
			Qt::ColorOnly);
		QPixmapCache::insert(key, result);
	}
	return result;
}
#endif // !QT_SPELLCHECK_UNDERLINE_FROM_CHROME

void InsertEmojiAtCursor(QTextCursor cursor, EmojiPtr emoji) {
	const auto currentFormat = cursor.charFormat();
	const auto height = QFontMetrics(currentFormat.font()).height();
	auto format = PrepareEmojiFormat(emoji, height);
	ApplyTagFormat(format, currentFormat);
	format.setVerticalAlignment(QTextCharFormat::AlignTop);
	cursor.insertText(kObjectReplacement, format);
}

void InsertCustomEmojiAtCursor(
		not_null<InputField*> field,
		QTextCursor cursor,
		const QString &text,
		const QString &link) {
	const auto currentFormat = cursor.charFormat();
	const auto unique = MakeUniqueCustomEmojiLink(link);
	auto format = QTextCharFormat();
	format.setObjectType(kCustomEmojiFormat);
	format.setProperty(kCustomEmojiText, text);
	format.setProperty(kCustomEmojiLink, unique);
	format.setProperty(kCustomEmojiId, CustomEmojiIdFromLink(link));
	format.setVerticalAlignment(QTextCharFormat::AlignTop);
	format.setFont(field->st().style.font);
	format.setForeground(field->st().textFg);
	format.setBackground(QBrush());
	ApplyTagFormat(format, currentFormat);
	format.setVerticalAlignment(QTextCharFormat::AlignTop);
	format.setProperty(kTagProperty, TagWithAddedDroppingConflicts(
		format.property(kTagProperty).toString(),
		unique,
		true));
	cursor.insertText(kObjectReplacement, format);
}

void InstantReplaces::add(const QString &what, const QString &with) {
	auto node = &reverseMap;
	for (auto i = what.end(), b = what.begin(); i != b;) {
		node = &node->tail.emplace(*--i, Node()).first->second;
	}
	node->text = with;
	accumulate_max(maxLength, int(what.size()));
}

const InstantReplaces &InstantReplaces::Default() {
	static const auto result = [] {
		auto result = InstantReplaces();
		result.add("--", QString(1, QChar(8212)));
		result.add("<<", QString(1, QChar(171)));
		result.add(">>", QString(1, QChar(187)));
		result.add(
			":shrug:",
			QChar(175) + QString("\\_(") + QChar(12484) + ")_/" + QChar(175));
		result.add(":o ", QString(1, QChar(0xD83D)) + QChar(0xDE28));
		result.add("xD ", QString(1, QChar(0xD83D)) + QChar(0xDE06));
		const auto &replacements = Emoji::internal::GetAllReplacements();
		for (const auto &one : replacements) {
			const auto with = Emoji::QStringFromUTF16(one.emoji);
			const auto what = Emoji::QStringFromUTF16(one.replacement);
			result.add(what, with);
		}
		const auto &pairs = Emoji::internal::GetReplacementPairs();
		for (const auto &[what, index] : pairs) {
			const auto emoji = Emoji::internal::ByIndex(index);
			Assert(emoji != nullptr);
			result.add(what, emoji->text());
		}
		return result;
	}();
	return result;
}

const InstantReplaces &InstantReplaces::TextOnly() {
	static const auto result = [] {
		auto result = InstantReplaces();
		result.add("--", QString(1, QChar(8212)));
		result.add("<<", QString(1, QChar(171)));
		result.add(">>", QString(1, QChar(187)));
		result.add(
			":shrug:",
			QChar(175) + QString("\\_(") + QChar(12484) + ")_/" + QChar(175));
		return result;
	}();
	return result;
}

bool MarkdownEnabledState::disabled() const {
	return v::is<MarkdownDisabled>(data);
}

bool MarkdownEnabledState::enabledForTag(QStringView tag) const {
	const auto yes = std::get_if<MarkdownEnabled>(&data);
	return yes
		&& (yes->tagsSubset.empty() || yes->tagsSubset.contains(tag));
}

bool MarkdownEnabledState::typedTagsEnabled() const {
	const auto yes = std::get_if<MarkdownEnabled>(&data);
	return yes && yes->typedTags;
}

bool MarkdownEnabledState::instantTagsEnabled() const {
	const auto yes = std::get_if<MarkdownEnabled>(&data);
	return yes && yes->instantTags;
}

InputField::InputField(
	QWidget *parent,
	const style::InputField &st,
	rpl::producer<QString> placeholder,
	const QString &value)
: InputField(
	parent,
	st,
	Mode::SingleLine,
	std::move(placeholder),
	{ value, {} }) {
}

InputField::InputField(
	QWidget *parent,
	const style::InputField &st,
	Mode mode,
	rpl::producer<QString> placeholder,
	const QString &value)
: InputField(
	parent,
	st,
	mode,
	std::move(placeholder),
	{ value, {} }) {
}

InputField::InputField(
	QWidget *parent,
	const style::InputField &st,
	Mode mode,
	rpl::producer<QString> placeholder,
	const TextWithTags &value)
: RpWidget(parent)
, _st(st)
, _minHeight(st.heightMin)
, _maxHeight(st.heightMax)
, _inner(std::make_unique<Inner>(this))
, _owner(std::make_unique<Owner>(this))
, _placeholderFull(std::move(placeholder))
, _pasteShortcut(
	Qt::CTRL | Qt::SHIFT | Qt::Key_V,
	_inner.get(),
	nullptr,
	nullptr,
	Qt::WidgetShortcut) {
	_inner->setDocument(CreateChild<InputDocument>(_inner.get(), _st));
	_rules = std::make_unique<FieldDocument>(
		_inner->document(),
		_owner.get(),
		mode,
		value);
	_inner->setAcceptRichText(false);
	updateInnerInputMethodHints();
	resize(_st.width, _minHeight);
	if (_st.width > 0) {
		setNaturalWidth(_st.width);
	}

	{ // In case of default fonts all those should be zero.
		const auto metrics = QFontMetricsF(_st.style.font->f);
		const auto realAscent = int(base::SafeRound(metrics.ascent()));
		const auto ascentAdd = _st.style.font->ascent - realAscent;
		//const auto realHeight = int(base::SafeRound(metrics.height()));
		//const auto heightAdd = _font->height - realHeight - ascentAdd;
		//_customFontMargins = QMargins(0, ascentAdd, 0, heightAdd);
		_customFontMargins = QMargins(0, ascentAdd, 0, -ascentAdd);
		// We move _inner down by ascentAdd for the first line to look
		// at the same vertical position as in the default font.
		//
		// But we don't want to get vertical scroll in case the field
		// fits pixel-perfect with the default font, so we allow the
		// bottom margin to be the same shift, but negative.

		if (mode != Mode::SingleLine) {
			const auto metrics = QFontMetricsF(_st.style.font->f);
			const auto leading = std::max(metrics.leading(), qreal(0.0));
			const auto adjustment = (metrics.ascent() + leading)
				- ((_st.style.font->height * 4) / 5);
			_placeholderCustomFontSkip = int(base::SafeRound(-adjustment));
		}
	}

	if (_st.textBg->c.alphaF() >= 1. && !_st.borderRadius) {
		setAttribute(Qt::WA_OpaquePaintEvent);
	}

	_inner->setFont(_st.style.font->f);
	_inner->setAlignment(_st.textAlign);
	if (mode == Mode::SingleLine) {
		_inner->setWordWrapMode(QTextOption::NoWrap);
	}

	_placeholderFull.value(
	) | rpl::on_next([=](const QString &text) {
		accessibilityNameChanged();
		_inner->setAccessibleName(text);
		refreshPlaceholder(text);
	}, lifetime());

	style::PaletteChanged(
	) | rpl::on_next([=] {
		updatePalette();
	}, lifetime());
	{
		auto cursor = _inner->textCursor();

		_rules->setDefaultFormat(cursor.charFormat());
		updatePalette();
		cursor.setCharFormat(_rules->defaultFormat());
		cursor.setBlockFormat(PrepareBlockFormat(_st));

		_inner->setTextCursor(cursor);
	}
	_inner->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	_inner->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

	_inner->setFrameStyle(int(QFrame::NoFrame) | QFrame::Plain);
	_inner->viewport()->setAutoFillBackground(false);

	_inner->setContentsMargins(0, 0, 0, 0);
	_inner->document()->setDocumentMargin(0);
	updateRootFrameFormat();
	_inner->document()->clearUndoRedoStacks();

	base::qt_signal_producer(
		_inner->document(),
		&QTextDocument::contentsChange
	) | rpl::on_next([=](int position, int removed, int added) {
		_rules->documentContentsChanged(position, removed, added);
	}, lifetime());
	base::qt_signal_producer(
		_inner.get(),
		&QTextEdit::undoAvailable
	) | rpl::on_next([=](bool undoAvailable) {
		_undoAvailable = undoAvailable;
		Integration::Instance().textActionsUpdated();
	}, lifetime());
	base::qt_signal_producer(
		_inner.get(),
		&QTextEdit::redoAvailable
	) | rpl::on_next([=](bool redoAvailable) {
		_redoAvailable = redoAvailable;
		Integration::Instance().textActionsUpdated();
	}, lifetime());
	base::qt_signal_producer(
		_inner.get(),
		&QTextEdit::cursorPositionChanged
	) | rpl::on_next([=] {
		_rules->cursorPositionChanged();
		if (_customObject) {
			const auto cursor = textCursor();
			_customObject->refreshSpoilerShown({
				cursor.selectionStart(),
				cursor.selectionEnd(),
			});
		}
	}, lifetime());
	base::qt_signal_producer(
		_inner.get(),
		&Inner::selectionChanged
	) | rpl::on_next([] {
		Integration::Instance().textActionsUpdated();
	}, lifetime());
	base::qt_signal_producer(
		&_pasteShortcut,
		&QShortcut::activated
	) | rpl::on_next([=] {
		_inner->paste();
	}, lifetime());

	setupMarkdownShortcuts();

	const auto bar = _inner->verticalScrollBar();
	_scrollTop = bar->value();
	connect(bar, &QScrollBar::valueChanged, [=] {
		_scrollTop = bar->value();
	});

	setCursor(style::cur_text);
	heightAutoupdated();

	if (!value.text.isEmpty()) {
		setTextWithTags(value, HistoryAction::Clear);
	}

	startBorderAnimation();
	startPlaceholderAnimation();
	finishAnimating();
}

std::vector<InputField::MarkdownAction> InputField::MarkdownActions() {
	return {
		{ QKeySequence::Bold, kTagBold },
		{ QKeySequence::Italic, kTagItalic },
		{ QKeySequence::Underline, kTagUnderline },
		{ kStrikeOutSequence, kTagStrikeOut },
		{ kMonospaceSequence, kTagCode },
		{ kBlockquoteSequence, kTagBlockquote },
		{ kSpoilerSequence, kTagSpoiler },
		{ kClearFormatSequence, QString() },
		{ kEditLinkSequence, QString(), MarkdownActionType::EditLink },
		{ kEditDateSequence, QString(), MarkdownActionType::EditDate },
	};
}

std::vector<InputField::MarkdownAction> InputField::MarkdownActionsNotes() {
	return {
		{ QKeySequence::Bold, kTagBold },
		{ QKeySequence::Italic, kTagItalic },
		{ QKeySequence::Underline, kTagUnderline },
		{ kStrikeOutSequence, kTagStrikeOut },
		{ kSpoilerSequence, kTagSpoiler },
		{ kClearFormatSequence, QString() },
	};
}

void InputField::setupMarkdownShortcuts() {
	for (const auto &action : (_markdownSet == MarkdownSet::Notes ? MarkdownActionsNotes() : MarkdownActions())) {
		auto shortcut = std::make_unique<QShortcut>(
			action.sequence,
			_inner.get(),
			nullptr,
			nullptr,
			Qt::WidgetShortcut);
		QObject::connect(shortcut.get(), &QShortcut::activated, [=] {
			executeMarkdownAction(action);
		});
		_markdownShortcuts.push_back(std::move(shortcut));
	}
}

void InputField::setMarkdownSet(MarkdownSet set) {
	_markdownSet = set;

	_markdownShortcuts.clear();
	setupMarkdownShortcuts();
}

bool InputField::executeMarkdownAction(MarkdownAction action) {
	if (_rules->markdownEnabledState().disabled()) {
		return false;
	} else if (action.type == MarkdownActionType::EditLink) {
		if (editLinkItems() != EditLinkItems::LinkAndDate) {
			return false;
		}
		const auto cursor = textCursor();
		editMarkdownLink({
			cursor.selectionStart(),
			cursor.selectionEnd()
		});
	} else if (action.type == MarkdownActionType::EditDate) {
		if (editLinkItems() == EditLinkItems::None) {
			return false;
		}
		const auto cursor = textCursor();
		editMarkdownDate({
			cursor.selectionStart(),
			cursor.selectionEnd(),
		});
	} else if (action.tag.isEmpty()) {
		_rules->clearSelectionMarkdown();
	} else if (!_rules->markdownEnabledState().enabledForTag(action.tag)
		|| (action.tag == kTagCode
			&& !_rules->markdownEnabledState().enabledForTag(kTagPre))) {
		return false;
	} else {
		_rules->toggleSelectionMarkdown(action.tag);
	}
	return true;
}

const rpl::variable<int> &InputField::scrollTop() const {
	return _scrollTop;
}

int InputField::scrollTopMax() const {
	return _inner->verticalScrollBar()->maximum();
}

void InputField::scrollTo(int top) {
	_inner->verticalScrollBar()->setValue(top);
}

bool InputField::menuShown() const {
	return _contextMenu != nullptr;
}

rpl::producer<bool> InputField::menuShownValue() const {
	return _menuShownChanges.events_starting_with(menuShown());
}

void InputField::setPreCache(Fn<not_null<Text::QuotePaintCache*>()> make) {
	_preCache = std::move(make);
	update();
}

void InputField::setBlockquoteCache(
		Fn<not_null<Text::QuotePaintCache*>()> make) {
	_blockquoteCache = std::move(make);
	update();
}

bool InputField::viewportEventInner(QEvent *e) {
	if (e->type() == QEvent::Paint && _customObject) {
		_customObject->setNow(crl::now());
	}
	return _inner->QTextEdit::viewportEvent(e);
}

void InputField::applyPaletteColors(bool onlyIfChanged) {
	const auto text = _st.textFg->c;
	const auto highlight = st::msgInBgSelected->c;
	const auto highlighted = st::historyTextInFgSelected->c;
	auto p = _inner->palette();
	if (onlyIfChanged
		&& p.color(QPalette::Text) == text
		&& p.color(QPalette::Highlight) == highlight
		&& p.color(QPalette::HighlightedText) == highlighted) {
		return;
	}
	p.setColor(QPalette::Text, text);
	p.setColor(QPalette::Highlight, highlight);
	p.setColor(QPalette::HighlightedText, highlighted);
	_inner->setPalette(p);
}

void InputField::updatePalette() {
	applyPaletteColors(false);

	auto base = _rules->defaultFormat();
	base.merge(_owner->tagFormat(QString()));
	_rules->setDefaultFormat(base);
	auto cursor = textCursor();

	const auto document = _inner->document();
	auto block = document->begin();
	const auto end = document->end();
	for (; block != end; block = block.next()) {
		auto till = block.position();
		for (auto i = block.begin(); !i.atEnd();) {
			for (; !i.atEnd(); ++i) {
				const auto fragment = i.fragment();
				if (!fragment.isValid() || fragment.position() < till) {
					continue;
				}
				till = fragment.position() + fragment.length();

				auto format = fragment.charFormat();
				const auto tag = format.property(kTagProperty).toString();
				const auto updatedFormat = PrepareTagFormat(
					_st,
					tag,
					_rules->instantViewEditorTagsEnabled());
				format.setFont(updatedFormat.font());
				format.setVerticalAlignment(
					updatedFormat.verticalAlignment());
				format.setForeground(updatedFormat.foreground());
				format.setBackground(updatedFormat.background());
				format.setProperty(
					kTagProperty,
					updatedFormat.property(kTagProperty));
				if (format.isImageFormat()
					|| format.objectType() == kCustomEmojiFormat) {
					format.setVerticalAlignment(QTextCharFormat::AlignTop);
				}
				cursor.setPosition(fragment.position());
				cursor.setPosition(till, QTextCursor::KeepAnchor);
				cursor.mergeCharFormat(format);
				i = block.begin();
				break;
			}
		}
	}

	cursor = textCursor();
	if (!cursor.hasSelection()) {
		auto format = cursor.charFormat();
		format.merge(PrepareTagFormat(
			_st,
			TagWithoutCustomEmoji(
				format.property(kTagProperty).toString()),
			_rules->instantViewEditorTagsEnabled()));
		cursor.setCharFormat(format);
		setTextCursor(cursor);
	}
}

void InputField::addContextMenuHook(ContextMenuHook hook) {
	_contextMenuHooks.push_back(std::move(hook));
}

const TextWithTags &InputField::getTextWithTags() const {
	return _rules->textWithTags();
}

auto InputField::getMarkdownTags() const
-> const std::vector<MarkdownTag> & {
	return _rules->markdownTags();
}

bool InputField::empty() const {
	return _rules->textWithTags().text.isEmpty();
}

bool InputField::instantViewEditorTagsEnabled() const {
	return _rules->instantViewEditorTagsEnabled();
}

const QString &InputField::getLastText() const {
	return _rules->textWithTags().text;
}

MarkdownEnabledState InputField::markdownEnabledState() const {
	return _rules->markdownEnabledState();
}

void InputField::setInstantReplaces(const InstantReplaces &replaces) {
	_rules->setInstantReplaces(replaces);
}

void InputField::setInstantReplacesEnabled(
		rpl::producer<bool> enabled,
		rpl::producer<bool> systemTextReplacesEnabled) {
	std::move(
		enabled
	) | rpl::on_next([=](bool value) {
		_rules->setInstantReplacesEnabled(value);
	}, lifetime());
	if (systemTextReplacesEnabled) {
		std::move(
			systemTextReplacesEnabled
		) | rpl::on_next([=](bool value) {
			_rules->setSystemTextReplacesEnabled(value);
		}, lifetime());
	}
}

void InputField::setMarkdownReplacesEnabled(bool enabled) {
	setMarkdownReplacesEnabled(rpl::single(enabled
		? MarkdownEnabledState{ MarkdownEnabled() }
		: MarkdownEnabledState{ MarkdownDisabled() }));
}

void InputField::setMarkdownReplacesEnabled(
		rpl::producer<MarkdownEnabledState> enabled) {
	std::move(
		enabled
	) | rpl::on_next([=](MarkdownEnabledState state) {
		_rules->setMarkdownEnabledState(state);
	}, lifetime());
}

void InputField::setInstantViewEditorTagsEnabled(bool enabled) {
	if (_rules->instantViewEditorTagsEnabled() == enabled) {
		return;
	}
	_rules->setInstantViewEditorTagsEnabled(enabled);
	updatePalette();
	_rules->handleContentsChanged();
}

void InputField::setTagMimeProcessor(Fn<QString(QStringView)> processor) {
	_rules->setTagMimeProcessor(std::move(processor));
}

void InputField::refreshSpoilerOverlay() {
	if (_rules->spoilersText().empty() && _rules->spoilersEmoji().empty()) {
		_spoilerOverlay = nullptr;
	} else if (_customObject) {
		if (!_spoilerOverlay) {
			_spoilerOverlay = _customObject->createSpoilerOverlay();
			_spoilerOverlay->setGeometry(_inner->rect());
		}
		const auto cursor = textCursor();
		_customObject->refreshSpoilerShown({
			cursor.selectionStart(),
			cursor.selectionEnd(),
		});
	}
}

void InputField::setCustomTextContext(
		Text::MarkedContext context,
		Fn<bool()> pausedEmoji,
		Fn<bool()> pausedSpoiler) {
	// The overlay's shown callback captures the CustomFieldObject raw, so it
	// must not outlive the one it was created for.
	_spoilerOverlay = nullptr;
	_customObject = std::make_unique<CustomFieldObject>(
		this,
		std::move(context),
		std::move(pausedEmoji),
		std::move(pausedSpoiler));
	_inner->document()->documentLayout()->registerHandler(
		kCustomEmojiFormat,
		_customObject.get());
	_inner->document()->documentLayout()->registerHandler(
		kCollapsedQuoteFormat,
		_customObject.get());
	refreshSpoilerOverlay();
}

void InputField::customEmojiRepaint() {
	if (_customEmojiRepaintScheduled) {
		return;
	}
	_customEmojiRepaintScheduled = true;
	_inner->update();
}

void InputField::paintEventInner(QPaintEvent *e) {
	applyPaletteColors(true);
	_customEmojiRepaintScheduled = false;
	paintQuotes(e);
	_inner->QTextEdit::paintEvent(e);
#ifndef QT_SPELLCHECK_UNDERLINE_FROM_CHROME
	paintMisspelled(e);
#endif // !QT_SPELLCHECK_UNDERLINE_FROM_CHROME
}

#ifndef QT_SPELLCHECK_UNDERLINE_FROM_CHROME
void InputField::paintMisspelled(QPaintEvent *e) {
	const auto clip = e->rect();
	const auto ratio = _inner->viewport()->devicePixelRatioF();
	const auto document = _inner->document();
	const auto documentLayout = document->documentLayout();
	const auto shift = QPoint(
		-_inner->horizontalScrollBar()->value(),
		-_inner->verticalScrollBar()->value());
	const auto color = st::spellUnderline->c;
	auto p = std::optional<QPainter>();
	for (auto block = document->begin(); block.isValid(); block = block.next()) {
		const auto layout = block.layout();
		if (!layout) {
			continue;
		}
		const auto formats = layout->formats();
		if (formats.isEmpty()) {
			continue;
		}
		const auto blockRect = documentLayout->blockBoundingRect(block);
		const auto fullShift = blockRect.topLeft() + shift;
		if (fullShift.y() >= clip.y() + clip.height()) {
			break;
		} else if (fullShift.y() + blockRect.height() <= clip.y()) {
			continue;
		}
		const auto lines = std::max(layout->lineCount(), 0);
		for (const auto &range : formats) {
			if (!range.format.property(kMisspelledProperty).toBool()) {
				continue;
			}
			const auto pixelSize = range.format.font().pixelSize();
			const auto factor = std::max(pixelSize, 1) / 10.;
			for (auto i = 0; i != lines; ++i) {
				const auto line = layout->lineAt(i);
				const auto lineFrom = line.textStart();
				const auto lineTill = lineFrom + line.textLength();
				const auto from = std::max(range.start, lineFrom);
				const auto till = std::min(range.start + range.length, lineTill);
				if (from >= till) {
					continue;
				}
				const auto top = fullShift.y() + line.y();
				if (top + line.height() <= clip.y()) {
					continue;
				} else if (top >= clip.y() + clip.height()) {
					break;
				}
				const auto x = line.cursorToX(from);
				const auto width = line.cursorToX(till) - x;

				// Where the glyphs of the line end, so that the mark is drawn
				// in the space a descender would take and not over the letters.
				const auto descent = std::max(line.descent() - 1., 1.);
				const auto marker = MisspelledMarker(
					color,
					factor,
					descent,
					ratio);
				const auto place = QRectF(
					fullShift.x() + std::min(x, x + width),
					top + line.ascent() + 1,
					std::abs(width),
					descent);
				if (!p) {
					p.emplace(_inner->viewport());
					p->setClipRect(clip);
				}
				p->setBrushOrigin(place.topLeft());
				if constexpr (!::Platform::IsMac()) {
					p->fillRect(place, marker);
					continue;
				}
				const auto side = marker.height()
					/ marker.devicePixelRatio();
				p->drawTiledPixmap(
					QRectF(
						place.x(),
						place.y() + (descent - side) / 2.,
						place.width(),
						side),
					marker);
			}
		}
	}
}
#endif // !QT_SPELLCHECK_UNDERLINE_FROM_CHROME

void InputField::paintQuotes(QPaintEvent *e) {
	if (!_blockquoteCache || !_preCache) {
		return;
	}
	const auto clip = e->rect();

	auto p = std::optional<QPainter>();
	const auto ensurePainter = [&] {
		if (!p) {
			p.emplace(_inner->viewport());
		}
	};

	auto shift = std::optional<QPoint>();
	const auto ensureShift = [&] {
		if (!shift) {
			shift.emplace(
				-_inner->horizontalScrollBar()->value(),
				-_inner->verticalScrollBar()->value());
		}
	};

	const auto document = _inner->document();
	const auto documentLayout = document->documentLayout();
	const auto collapsedCutoff = CollapsedQuoteCutoff(_st);

	auto textSpoilerIt = begin(_rules->spoilersText());
	const auto textSpoilerEnd = end(_rules->spoilersText());
	auto textSpoiler = (const TextRange*)nullptr;
	const auto textSpoilerAdjust = [&](int position, int till) {
		if (position >= till) {
			textSpoiler = nullptr;
			return;
		}
		while (textSpoilerIt != textSpoilerEnd
			&& textSpoilerIt->till <= position) {
			++textSpoilerIt;
		}
		textSpoiler = (textSpoilerIt != textSpoilerEnd
			&& textSpoilerIt->from < till)
			? &*textSpoilerIt
			: nullptr;
	};

	auto emojiSpoilerIt = begin(_rules->spoilersEmoji());
	const auto emojiSpoilerEnd = end(_rules->spoilersEmoji());
	auto emojiSpoiler = (const TextRange*)nullptr;
	const auto emojiSpoilerAdjust = [&](int position, int till) {
		if (position >= till) {
			emojiSpoiler = nullptr;
			return;
		}
		while (emojiSpoilerIt != emojiSpoilerEnd
			&& emojiSpoilerIt->till <= position) {
			++emojiSpoilerIt;
		}
		emojiSpoiler = (emojiSpoilerIt != emojiSpoilerEnd
			&& emojiSpoilerIt->from < till)
			? &*emojiSpoilerIt
			: nullptr;
	};

	const auto spoilersAdjust = [&](int position, int till) {
		textSpoilerAdjust(position, till);
		emojiSpoilerAdjust(position, till);
	};

	_spoilerRects.resize(0);
	auto lineStart = 0;
	const auto addSpoiler = [&](QRectF rect, bool blockquote) {
		auto normal = rect.toRect();
		if (lineStart < _spoilerRects.size()) {
			auto &last = _spoilerRects.back();
			if (last.geometry.intersects(normal)) {
				Assert(last.blockquote == blockquote);
				last.geometry = last.geometry.united(normal);
				return;
			}
		}
		_spoilerRects.push_back({ normal, blockquote });
	};
	const auto finishSpoilersLine = [&] {
		if (lineStart == _spoilerRects.size()) {
			return;
		}
		ranges::sort(
			_spoilerRects.begin() + lineStart,
			_spoilerRects.end(),
			ranges::less(),
			[](const SpoilerRect &r) { return r.geometry.x(); });
		auto i = _spoilerRects.begin() + lineStart;
		auto j = i + 1;
		while (j != end(_spoilerRects)) {
			if (i->geometry.x() + i->geometry.width() >= j->geometry.x()) {
				i->geometry = i->geometry.united(j->geometry);
				j = _spoilerRects.erase(j);
			} else {
				i = j++;
			}
		}
		lineStart = int(_spoilerRects.size());
	};

	auto block = document->firstBlock();
	while (block.isValid()) {
		auto belowClip = false;
		auto blockRect = std::optional<QRectF>();
		const auto ensureBlockRect = [&] {
			if (!blockRect) {
				blockRect.emplace(documentLayout->blockBoundingRect(block));
			}
		};

		const auto blockPosition = block.position();
		const auto format = block.blockFormat();
		const auto id = format.property(kQuoteFormatId).toString();
		const auto blockquote = (id == kTagBlockquote);
		const auto collapsed = (id == kTagBlockquoteCollapsed);
		const auto pre = !collapsed && IsTagPre(id);

		spoilersAdjust(blockPosition, blockPosition + block.length());
		if (textSpoiler || emojiSpoiler) {
			ensureShift();
			ensureBlockRect();
			const auto fullShift = blockRect->topLeft() + *shift;
			if (fullShift.y() >= clip.y() + clip.height()) {
				belowClip = true;
			} else if (fullShift.y() + blockRect->height() > clip.y()) {
				const auto blockLayout = block.layout();
				const auto lines = std::max(blockLayout->lineCount(), 0);
				for (auto i = 0; i != lines; ++i) {
					const auto line = blockLayout->lineAt(i);
					const auto top = fullShift.y() + line.y();
					const auto height = line.height();
					if (top + height <= clip.y()) {
						continue;
					} else if (top >= clip.y() + clip.height()) {
						belowClip = true;
						break;
					}
					const auto lineFrom = blockPosition + line.textStart();
					const auto lineTill = lineFrom + line.textLength();

					textSpoilerAdjust(lineFrom, lineTill);
					while (textSpoiler) {
						const auto from = std::max(textSpoiler->from, lineFrom);
						const auto runs = line.glyphRuns(
							std::max(textSpoiler->from, lineFrom) - blockPosition,
							std::min(textSpoiler->till, lineTill) - from);
						for (const auto &run : runs) {
							const auto runRect = run.boundingRect();
							addSpoiler(
								QRectF(
									fullShift.x() + runRect.x(),
									top,
									runRect.width(),
									height),
								blockquote);
						}
						textSpoilerAdjust(textSpoiler->till, lineTill);
					}

					emojiSpoilerAdjust(lineFrom, lineTill);
					while (emojiSpoiler) {
						const auto from = std::max(emojiSpoiler->from, lineFrom);
						const auto till = std::min(emojiSpoiler->till, lineTill);
						const auto x = line.cursorToX(from - blockPosition);
						const auto width = line.cursorToX(till - blockPosition) - x;
						addSpoiler(
							QRectF(
								fullShift.x() + std::min(x, x + width),
								top,
								std::abs(width),
								height),
							blockquote);
						emojiSpoilerAdjust(emojiSpoiler->till, lineTill);
					}

					finishSpoilersLine();
				}
			}
		}

		const auto st = pre
			? &_st.style.pre
			: (blockquote || collapsed)
			? &_st.style.blockquote
			: nullptr;
		if (st) {
			if (!shift) {
				shift.emplace(
					-_inner->horizontalScrollBar()->value(),
					-_inner->verticalScrollBar()->value());
			}
			if (!blockRect) {
				blockRect.emplace(documentLayout->blockBoundingRect(block));
			}
			const auto rect = blockRect->toRect();
			const auto added = pre
				? QMargins(0, 0, 0, st->verticalSkip)
				: QMargins();
			const auto target = ExtendForPaint(
				rect.marginsAdded(added),
				*st
			).translated(*shift);
			if (target.intersects(clip)) {
				ensurePainter();
				const auto cache = pre ? _preCache() : _blockquoteCache();
				const auto collapsible = !pre
					&& !collapsed
					&& (rect.height() > collapsedCutoff);
				Text::ValidateQuotePaintCache(*cache, *st);
				Text::FillQuotePaint(*p, target, *cache, *st, {
					.expandIcon = collapsed,
					.collapseIcon = collapsible,
				});
				if (!pre) {
					_blockquoteBg = cache->bg;
				}

				if (st->header > 0) {
					const auto font = _st.style.font->monospace();
					const auto topleft = target.topLeft();
					const auto position = topleft + st->headerPosition;
					const auto baseline = position + QPoint(0, font->ascent);
					p->setFont(font);
					p->setPen(st::defaultTextPalette.monoFg);
					p->drawText(
						baseline,
						format.property(kPreLanguage).toString());
				}
			}
		}
		if (belowClip) {
			break;
		}
		block = block.next();
	}
}

void InputField::setPlaceholderColorOverride(const style::color &color) {
	_placeholderFgOverride = color;
	update();
}

void InputField::setDocumentMargin(float64 margin) {
	_settingDocumentMargin = true;
	document()->setDocumentMargin(margin);
	_settingDocumentMargin = false;
}

void InputField::setAdditionalMargin(int margin) {
	setAdditionalMargins({ margin, margin, margin, margin });
}

void InputField::setAdditionalMargins(QMargins margins) {
	_additionalMargins = margins;
	QResizeEvent e(size(), size());
	QCoreApplication::sendEvent(this, &e);
}

void InputField::setMaxLength(int length) {
	_rules->setMaxLength(length);
}

void InputField::setMinHeight(int height) {
	if (_minHeight == height) {
		return;
	}
	_minHeight = height;
	if (_maxHeight >= 0 && _maxHeight < height) {
		_maxHeight = height;
	}
	heightAutoupdated();
}

void InputField::setMaxHeight(int height) {
	if (_maxHeight == height) {
		return;
	}
	_maxHeight = height;
	if (_minHeight >= 0 && _minHeight > height) {
		_minHeight = height;
	}
	heightAutoupdated();
}

void InputField::setMode(Mode mode) {
	_rules->setMode(mode);
	updateInnerInputMethodHints();
	forceProcessContentsChanges();
}

void InputField::insertTag(const QString &text, QString tagId) {
	_rules->insertTag(text, tagId);
}

bool InputField::heightAutoupdated() {
	if (_minHeight < 0
		|| _maxHeight < 0
		|| _inHeightCheck
		|| _rules->mode() == Mode::SingleLine) {
		return false;
	}
	_inHeightCheck = true;
	const auto guard = gsl::finally([&] { _inHeightCheck = false; });

	SendPendingMoveResizeEvents(this);

	const auto contentHeight = int(std::ceil(document()->size().height()))
		+ _st.textMargins.top()
		+ _st.textMargins.bottom()
		+ _additionalMargins.top()
		+ _additionalMargins.bottom();
	const auto newHeight = std::clamp(contentHeight, _minHeight, _maxHeight);
	if (height() != newHeight) {
		resize(width(), newHeight);
		return true;
	}
	return false;
}

void InputField::checkContentHeight() {
	if (heightAutoupdated()) {
		_heightChanges.fire({});
	}
}

void InputField::paintSurrounding(
		QPainter &p,
		QRect clip,
		float64 errorDegree,
		float64 focusedDegree) {
	if (_st.borderRadius > 0) {
		paintRoundSurrounding(p, clip, errorDegree, focusedDegree);
	} else {
		paintFlatSurrounding(p, clip, errorDegree, focusedDegree);
	}
}

void InputField::paintRoundSurrounding(
		QPainter &p,
		QRect clip,
		float64 errorDegree,
		float64 focusedDegree) {
	const auto divide = _st.borderDenominator ? _st.borderDenominator : 1;
	const auto border = _st.border / float64(divide);
	const auto borderHalf = border / 2.;
	auto pen = anim::pen(_st.borderFg, _st.borderFgActive, focusedDegree);
	pen.setWidthF(border);
	p.setPen(pen);
	p.setBrush(anim::brush(_st.textBg, _st.textBgActive, focusedDegree));

	PainterHighQualityEnabler hq(p);
	const auto radius = _st.borderRadius - borderHalf;
	p.drawRoundedRect(
		QRectF(0, 0, width(), height()).marginsRemoved(
			QMarginsF(borderHalf, borderHalf, borderHalf, borderHalf)),
		radius,
		radius);
}

void InputField::paintFlatSurrounding(
		QPainter &p,
		QRect clip,
		float64 errorDegree,
		float64 focusedDegree) {
	if (_st.textBg->c.alphaF() > 0.) {
		p.fillRect(clip, _st.textBg);
	}
	if (_st.border) {
		p.fillRect(0, height() - _st.border, width(), _st.border, _st.borderFg);
	}
	const auto borderShownDegree = _a_borderShown.value(1.);
	const auto borderOpacity = _a_borderOpacity.value(_borderVisible ? 1. : 0.);
	if (_st.borderActive && (borderOpacity > 0.)) {
		auto borderStart = std::clamp(_borderAnimationStart, 0, width());
		auto borderFrom
			= int(base::SafeRound(borderStart * (1. - borderShownDegree)));
		const auto borderRest = width() - borderStart;
		const auto shownTo
			= int(base::SafeRound(borderRest * borderShownDegree));
		auto borderTo = borderStart + shownTo;
		if (borderTo > borderFrom) {
			auto borderFg = anim::brush(_st.borderFgActive, _st.borderFgError, errorDegree);
			p.setOpacity(borderOpacity);
			p.fillRect(borderFrom, height() - _st.borderActive, borderTo - borderFrom, _st.borderActive, borderFg);
			p.setOpacity(1);
		}
	}
}

void InputField::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);

	const auto r = rect().intersected(e->rect());
	const auto errorDegree = _a_error.value(_error ? 1. : 0.);
	const auto focusedDegree = _a_focused.value(_focused ? 1. : 0.);
	if (!_frameDrawnOutside) {
		paintSurrounding(p, r, errorDegree, focusedDegree);
	}

	const auto margins = placeholderPaintMargins();

	if (_st.placeholderScale > 0. && !_placeholderPath.isEmpty()) {
		auto placeholderShiftDegree = _a_placeholderShifted.value(_placeholderShifted ? 1. : 0.);
		p.save();
		p.setClipRect(r);

		auto placeholderTop = anim::interpolate(0, _st.placeholderShift, placeholderShiftDegree);
		auto placeholderLeft = anim::interpolate(0, _st.placeholderShiftLeft, placeholderShiftDegree);

		QRect r(rect().marginsRemoved(margins));
		r.translate(placeholderLeft, placeholderTop);
		if (style::RightToLeft()) r.moveLeft(width() - r.left() - r.width());

		auto placeholderScale = 1. - (1. - _st.placeholderScale) * placeholderShiftDegree;
		const auto &phFg = _placeholderFgOverride.value_or(_st.placeholderFg);
		const auto &phFgActive = _placeholderFgOverride.value_or(_st.placeholderFgActive);
		const auto &phFgError = _placeholderFgOverride.value_or(_st.placeholderFgError);
		auto placeholderFg = anim::color(phFg, phFgActive, focusedDegree);
		placeholderFg = anim::color(placeholderFg, phFgError, errorDegree);

		PainterHighQualityEnabler hq(p);
		p.setPen(Qt::NoPen);
		p.setBrush(placeholderFg);
		p.translate(r.topLeft());
		p.scale(placeholderScale, placeholderScale);
		p.drawPath(_placeholderPath);

		p.restore();
	} else if (!_placeholder.isEmpty()) {
		const auto placeholderHiddenDegree = _a_placeholderShifted.value(_placeholderShifted ? 1. : 0.);
		if (placeholderHiddenDegree < 1.) {
			p.setOpacity(1. - placeholderHiddenDegree);
			p.save();
			p.setClipRect(r);

			const auto placeholderLeft = anim::interpolate(0, -_st.placeholderShift, placeholderHiddenDegree);

			p.setFont(_st.placeholderFont);
			const auto &phFg2 = _placeholderFgOverride.value_or(_st.placeholderFg);
			const auto &phFgActive2 = _placeholderFgOverride.value_or(_st.placeholderFgActive);
			p.setPen(anim::pen(phFg2, phFgActive2, focusedDegree));
			const auto baseline = nonScaledPlaceholderBaseline();
			if (_st.placeholderAlign == style::al_topleft && _placeholderAfterSymbols > 0) {
				const auto skipWidth = placeholderSkipWidth();
				p.drawText(
					QPointF(margins.left() + skipWidth, baseline),
					_placeholder);
			} else {
				auto r = rect().marginsRemoved(margins);
				r.moveLeft(r.left() + placeholderLeft);
				if (style::RightToLeft()) r.moveLeft(width() - r.left() - r.width());
				const auto align = HorizontalTextAlign(_st.placeholderAlign);
				const auto textWidth = _st.placeholderFont->width(_placeholder);
				const auto textLeft = r.left()
					+ ((align & Qt::AlignHCenter)
						? (r.width() - textWidth) / 2.
						: (align & Qt::AlignRight)
						? (r.width() - textWidth) * 1.
						: 0.);
				p.drawText(QPointF(textLeft, baseline), _placeholder);
			}

			p.restore();
		}
	}
	RpWidget::paintEvent(e);
}

int InputField::placeholderSkipWidth() const {
	if (!_placeholderAfterSymbols) {
		return 0;
	}
	const auto &text = getTextWithTags().text;
	auto result = _st.style.font->width(
		text.mid(0, _placeholderAfterSymbols));
	if (_placeholderAfterSymbols > text.size()) {
		result += _st.style.font->spacew;
	}
	return result;
}

FieldFrame InputField::frame() const {
	return {
		.lineFrom = std::clamp(_borderAnimationStart, 0, width()),
		.focused = _focused,
		.error = _error,
	};
}

rpl::producer<> InputField::frameChanges() const {
	return _frameChanges.events();
}

void InputField::setFrameDrawnOutside(bool outside) {
	if (_frameDrawnOutside == outside) {
		return;
	}
	_frameDrawnOutside = outside;
	const auto filled = !outside
		&& (_st.textBg->c.alphaF() >= 1.)
		&& !_st.borderRadius;
	setAttribute(Qt::WA_OpaquePaintEvent, filled);
	update();
}

void InputField::startBorderAnimation() {
	auto borderVisible = (_error || _focused);
	if (_borderVisible != borderVisible) {
		_borderVisible = borderVisible;
		if (_borderVisible) {
			if (_a_borderOpacity.animating()) {
				_a_borderOpacity.start([this] { update(); }, 0., 1., _st.duration);
			} else {
				_a_borderShown.start([this] { update(); }, 0., 1., _st.duration);
			}
		} else {
			_a_borderOpacity.start([this] { update(); }, 1., 0., _st.duration);
		}
	}
}

void InputField::focusInEvent(QFocusEvent *e) {
	_borderAnimationStart = (e->reason() == Qt::MouseFocusReason)
		? mapFromGlobal(QCursor::pos()).x()
		: (width() / 2);
	InvokeQueued(this, [=] {
		if (QWidget::hasFocus()) {
			focusInner();
		}
	});
}

void InputField::mousePressEvent(QMouseEvent *e) {
	_borderAnimationStart = e->pos().x();
	InvokeQueued(this, [=] { focusInner(); });
}

void InputField::mousePressEventInner(QMouseEvent *e) {
	_selectedActionQuoteId = lookupActionQuoteId(e->pos());
	_pressedActionQuoteId = _selectedActionQuoteId;
	updateCursorShape();
	if (_pressedActionQuoteId <= 0) {
		_inner->QTextEdit::mousePressEvent(e);
	}
}

void InputField::mouseReleaseEventInner(QMouseEvent *e) {
	_selectedActionQuoteId = lookupActionQuoteId(e->pos());
	const auto taken = std::exchange(_pressedActionQuoteId, -1);
	if (taken > 0 && taken == _selectedActionQuoteId) {
		_rules->blockActionClicked(taken);
	}
	updateCursorShape();
	_inner->QTextEdit::mouseReleaseEvent(e);
}

void InputField::mouseMoveEventInner(QMouseEvent *e) {
	_selectedActionQuoteId = lookupActionQuoteId(e->pos());
	updateCursorShape();
	_inner->QTextEdit::mouseMoveEvent(e);
}

int InputField::lookupActionQuoteId(QPoint point) const {
	auto shift = std::optional<QPoint>();

	const auto document = _inner->document();
	const auto layout = document->documentLayout();
	const auto collapsedCutoff = CollapsedQuoteCutoff(_st);
	auto block = document->firstBlock();

	while (block.isValid()) {
		const auto format = block.blockFormat();
		const auto id = format.property(kQuoteFormatId).toString();
		const auto collapsed = (id == kTagBlockquoteCollapsed);
		const auto pre = !collapsed && IsTagPre(id);
		const auto st = pre
			? &_st.style.pre
			: (id == kTagBlockquote || collapsed)
			? &_st.style.blockquote
			: nullptr;
		if (st) {
			if (!shift) {
				shift.emplace(
					-_inner->horizontalScrollBar()->value(),
					-_inner->verticalScrollBar()->value());
			}
			const auto rect = layout->blockBoundingRect(block).toRect();
			const auto added = IsTagPre(id)
				? QMargins(0, 0, 0, st->verticalSkip)
				: QMargins();
			const auto target = ExtendForPaint(
				rect.marginsAdded(added),
				*st
			).translated(*shift);
			if (pre
				&& QRect(
					target.x(),
					target.y(),
					target.width(),
					st->header).contains(point)) {
				return format.property(kQuoteId).toInt();
			} else if (!pre
				&& (collapsed || rect.height() > collapsedCutoff)) {
				const auto right = target.x() + target.width();
				const auto bottom = target.y() + target.height();
				const auto w = st->expand.width() + st->expandPosition.x();
				const auto h = st->expand.height() + st->expandPosition.y();
				if (QRect(right - w, bottom - h, w, h).contains(point)) {
					return format.property(kQuoteId).toInt();
				}
			}
		}
		block = block.next();
	}
	return 0;
}

void InputField::updateCursorShape() {
	const auto check = (_pressedActionQuoteId < 0)
		? _selectedActionQuoteId
		: _pressedActionQuoteId;
	_inner->viewport()->setCursor(check > 0
		? style::cur_pointer
		: style::cur_text);
}

void InputField::leaveEventInner(QEvent *e) {
	_selectedActionQuoteId = 0;
	_inner->viewport()->setCursor(style::cur_text);
	_inner->QTextEdit::leaveEvent(e);
}

void InputField::focusInner() {
	auto borderStart = _borderAnimationStart;
	_inner->setFocus();
	_borderAnimationStart = borderStart;
}

int InputField::borderAnimationStart() const {
	return _borderAnimationStart;
}

void InputField::contextMenuEvent(QContextMenuEvent *e) {
	_inner->contextMenuEvent(e);
}

void InputField::focusInEventInner(QFocusEvent *e) {
	_borderAnimationStart = (e->reason() == Qt::MouseFocusReason)
		? mapFromGlobal(QCursor::pos()).x()
		: (width() / 2);
	setFocused(true);
	_inner->QTextEdit::focusInEvent(e);
	_focusedChanges.fire(true);
}

void InputField::focusOutEventInner(QFocusEvent *e) {
	setFocused(false);
	_inner->QTextEdit::focusOutEvent(e);
	_focusedChanges.fire(false);
}

void InputField::setFocused(bool focused) {
	if (_focused != focused) {
		_focused = focused;
		_a_focused.start([this] { update(); }, _focused ? 0. : 1., _focused ? 1. : 0., _st.duration);
		startPlaceholderAnimation();
		startBorderAnimation();
		_frameChanges.fire({});
	}
}

QSize InputField::sizeHint() const {
	return geometry().size();
}

QSize InputField::minimumSizeHint() const {
	return geometry().size();
}

bool InputField::hasText() const {
	const auto document = _inner->document();
	const auto from = document->begin();
	const auto till = document->end();

	if (from == till) {
		return false;
	}

	for (auto item = from.begin(); !item.atEnd(); ++item) {
		const auto fragment = item.fragment();
		if (!fragment.isValid()) {
			continue;
		} else if (!fragment.text().isEmpty()) {
			return true;
		}
	}
	return (from.next() != till);
}

bool InputField::isUndoAvailable() const {
	return _undoAvailable;
}

bool InputField::isRedoAvailable() const {
	return _redoAvailable;
}

void InputField::undo() {
	_rules->performUndoRedo(false);
}

void InputField::redo() {
	_rules->performUndoRedo(true);
}

void InputField::forceProcessContentsChanges() {
	PostponeCall(this, [=] {
		_rules->handleContentsChanged();
	});
}

void InputField::updateRootFrameFormat() {
	const auto document = _inner->document();
	auto format = document->rootFrame()->frameFormat();
	auto changed = false;
	const auto topPropertyId = QTextFrameFormat::FrameTopMargin;
	const auto topMargin = format.property(topPropertyId).toInt();
	const auto wantedTopMargin = StartsWithPre(document)
		? (_st.style.pre.padding.top()
			+ _st.style.pre.header
			+ _st.style.pre.verticalSkip)
		: _requestedDocumentTopMargin;
	if (_settingDocumentMargin) {
		_requestedDocumentTopMargin = topMargin;
	} else if (topMargin != wantedTopMargin) {
		const auto value = QVariant::fromValue(1. * wantedTopMargin);
		format.setProperty(topPropertyId, value);
		changed = true;
	}

	// Reserve room for the caret after the longest line, otherwise Qt
	// clamps scroll and clips it (+1 covers whole-pixel rounding).
	const auto rightPropertyId = QTextFrameFormat::FrameRightMargin;
	const auto rightMargin = format.property(rightPropertyId).toInt();
	const auto wantedRightMargin = std::max(
		int(std::ceil(document->documentMargin())),
		_inner->cursorWidth() + 1);
	if (rightMargin != wantedRightMargin) {
		const auto value = QVariant::fromValue(1. * wantedRightMargin);
		format.setProperty(rightPropertyId, value);
		changed = true;
	}
	if (changed) {
		document->rootFrame()->setFrameFormat(format);
	}
}

void InputField::highlightMarkdown() {
	// Highlighting may interfere with markdown parsing -> inaccurate.
	// For debug.
	auto from = 0;
	auto applyColor = [&](int a, int b, QColor color) {
		auto cursor = textCursor();
		cursor.setPosition(a);
		cursor.setPosition(b, QTextCursor::KeepAnchor);
		auto format = QTextCharFormat();
		format.setForeground(color);
		cursor.mergeCharFormat(format);
		from = b;
	};
	for (const auto &tag : _rules->markdownTags()) {
		if (tag.internalStart > from) {
			applyColor(from, tag.internalStart, QColor(0, 0, 0));
		} else if (tag.internalStart < from) {
			continue;
		}
		applyColor(
			tag.internalStart,
			tag.internalStart + tag.internalLength,
			(tag.closed
				? QColor(0, 128, 0)
				: QColor(128, 0, 0)));
	}
	auto cursor = textCursor();
	cursor.movePosition(QTextCursor::End);
	if (const auto till = cursor.position(); till > from) {
		applyColor(from, till, QColor(0, 0, 0));
	}
}

QMargins InputField::fullTextMargins() const {
	const auto skip = int(base::SafeRound(
		_inner->document()->documentMargin()));
	return _st.textMargins
		+ QMargins(skip, skip, skip, 0)
		+ _additionalMargins
		+ _customFontMargins;
}

QMargins InputField::placeholderPaintMargins() const {
	return fullTextMargins()
		+ QMargins(0, _placeholderCustomFontSkip, 0, 0)
		+ _st.placeholderMargins;
}

float64 InputField::nonScaledPlaceholderBaseline() const {
	return placeholderPaintMargins().top()
		+ QTextEditLineAscent(_st.placeholderFont, BlockLineHeight(_st));
}

void InputField::setDisplayFocused(bool focused) {
	setFocused(focused);
	finishAnimating();
}

void InputField::selectAll() {
	auto cursor = _inner->textCursor();
	cursor.setPosition(0);
	cursor.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
	_inner->setTextCursor(cursor);
}

void InputField::finishAnimating() {
	_a_focused.stop();
	_a_error.stop();
	_a_placeholderShifted.stop();
	_a_borderShown.stop();
	_a_borderOpacity.stop();
	update();
}

void InputField::setPlaceholderHidden(bool forcePlaceholderHidden) {
	_forcePlaceholderHidden = forcePlaceholderHidden;
	startPlaceholderAnimation();
}

void InputField::startPlaceholderAnimation() {
	const auto textLength = [&] {
		return getTextWithTags().text.size() + _lastPreEditText.size();
	};
	const auto placeholderShifted = _forcePlaceholderHidden
		|| (_focused && _st.placeholderScale > 0.)
		|| (textLength() > _placeholderAfterSymbols);
	if (_placeholderShifted != placeholderShifted) {
		_placeholderShifted = placeholderShifted;
		_a_placeholderShifted.start(
			[=] { update(); },
			_placeholderShifted ? 0. : 1.,
			_placeholderShifted ? 1. : 0.,
			_st.duration);
	}
}

QMimeData *InputField::createMimeDataFromSelectionInner() const {
	return _rules->mimeDataFromSelection().release();
}

void InputField::customUpDown(bool isCustom) {
	_customUpDown = isCustom;
}

void InputField::setSubmitSettings(SubmitSettings settings) {
	_submitSettings = settings;
	updateInnerInputMethodHints();
}

not_null<QTextDocument*> InputField::document() {
	return _inner->document();
}

not_null<const QTextDocument*> InputField::document() const {
	return _inner->document();
}

void InputField::setTextCursor(const QTextCursor &cursor) {
	return _inner->setTextCursor(cursor);
}

QTextCursor InputField::textCursor() const {
	return _inner->textCursor();
}

void InputField::setCursorPosition(int pos) {
	auto cursor = _inner->textCursor();
	cursor.setPosition(pos);
	_inner->setTextCursor(cursor);
}

void InputField::setText(const QString &text) {
	setTextWithTags({ text, {} });
}

void InputField::setTextWithTags(
		const TextWithTags &textWithTags,
		HistoryAction historyAction) {
	_rules->setTextWithTags(textWithTags, historyAction);
	finishAnimating();
}

TextWithTags InputField::getTextWithTagsPart(int start, int end) const {
	return _rules->getTextWithTagsPart(start, end);
}

TextWithTags InputField::getTextWithAppliedMarkdown(
		QStringView originalText) const {
	return _rules->getTextWithAppliedMarkdown(originalText);
}

void InputField::clear() {
	_inner->clear();
	startPlaceholderAnimation();
	if (const auto object = _customObject.get()) {
		object->clearEmoji();
	}
}

bool InputField::hasFocus() const {
	return _inner->hasFocus();
}

void InputField::setFocus() {
	_inner->setFocus();
}

void InputField::clearFocus() {
	_inner->clearFocus();
}

void InputField::ensureCursorVisible() {
	_inner->ensureCursorVisible();
}

Qt::InputMethodHints InputField::inputMethodHints() const {
	return _inner->inputMethodHints();
}

void InputField::setInputMethodHints(Qt::InputMethodHints hints) {
	_inputMethodHints = hints;
	updateInnerInputMethodHints();
}

void InputField::updateInnerInputMethodHints() {
	// The inner text edit sets Qt::ImhMultiLine for itself in the
	// constructor, but the flag tells the input method that Enter inserts
	// a new line, which is true only in the multiline mode and only while
	// Enter isn't taken by submitting.
	const auto multiline = (_rules->mode() == Mode::MultiLine)
		&& !ShouldSubmit(_submitSettings, Qt::NoModifier);
	auto hints = _inputMethodHints;
	hints.setFlag(Qt::ImhMultiLine, multiline);
	_inner->setInputMethodHints(hints);
}

not_null<QTextEdit*> InputField::rawTextEdit() {
	return _inner.get();
}

not_null<const QTextEdit*> InputField::rawTextEdit() const {
	return _inner.get();
}

bool InputField::ShouldSubmit(
		SubmitSettings settings,
		Qt::KeyboardModifiers modifiers) {
	const auto shift = modifiers.testFlag(Qt::ShiftModifier);
	const auto ctrl = modifiers.testFlag(Qt::ControlModifier)
		|| modifiers.testFlag(Qt::MetaModifier);
	return (ctrl && shift)
		|| (ctrl
			&& settings != SubmitSettings::None
			&& settings != SubmitSettings::Enter)
		|| (!ctrl
			&& !shift
			&& settings != SubmitSettings::None
			&& settings != SubmitSettings::CtrlEnter);
}

void InputField::keyPressEventInner(QKeyEvent *e) {
	const auto shift = e->modifiers().testFlag(Qt::ShiftModifier);
	const auto alt = e->modifiers().testFlag(Qt::AltModifier);
	const auto macmeta = ::Platform::IsMac()
		&& e->modifiers().testFlag(Qt::ControlModifier)
		&& !e->modifiers().testFlag(Qt::MetaModifier)
		&& !e->modifiers().testFlag(Qt::AltModifier);
	const auto ctrl = e->modifiers().testFlag(Qt::ControlModifier)
		|| e->modifiers().testFlag(Qt::MetaModifier);
	const auto enterSubmit = (_rules->mode() != Mode::MultiLine)
		|| ShouldSubmit(_submitSettings, e->modifiers());
	const auto key = e->key();
	const auto enter = (key == Qt::Key_Enter || key == Qt::Key_Return);
	const auto backspace = (key == Qt::Key_Backspace);
	if (key == Qt::Key_Left
		|| key == Qt::Key_Right
		|| key == Qt::Key_Up
		|| key == Qt::Key_Down
		|| key == Qt::Key_Home
		|| key == Qt::Key_End) {
		_rules->forgetMarkdownReplacement();
	}

	if (backspace && macmeta) {
		QTextCursor tc(textCursor()), start(tc);
		start.movePosition(QTextCursor::StartOfLine);
		tc.setPosition(start.position(), QTextCursor::KeepAnchor);
		tc.removeSelectedText();
	} else if (backspace && _rules->backspacePressed(e->modifiers())) {
		e->accept();
	} else if (enter && enterSubmit) {
		_submits.fire(e->modifiers());
	} else if (key == Qt::Key_Escape) {
		e->ignore();
		_cancelled.fire({});
	} else if (key == Qt::Key_Tab || key == Qt::Key_Backtab) {
		if (alt || ctrl) {
			e->ignore();
		} else {
			const auto forward = (key == Qt::Key_Tab) && !shift;
			auto request = TabbedRequest{
				.backward = !forward,
				.defaultOrder = ScreenReaderModeActive(),
			};
			_tabbed.fire(&request);
			if (!request.handled && !focusNextPrevChild(forward)) {
				e->ignore();
			}
		}
	} else if (key == Qt::Key_Search || e == QKeySequence::Find) {
		e->ignore();
	} else if (handleMarkdownKey(e)) {
		e->accept();
	} else if (_customUpDown
		&& (key == Qt::Key_Up
			|| key == Qt::Key_Down
			|| key == Qt::Key_PageUp
			|| key == Qt::Key_PageDown)) {
		e->ignore();
#ifdef Q_OS_MACOS
	} else if (key == Qt::Key_E && e->modifiers().testFlag(Qt::ControlModifier)) {
		const auto cursor = textCursor();
		const auto start = cursor.selectionStart();
		const auto end = cursor.selectionEnd();
		if (end > start) {
			QGuiApplication::clipboard()->setText(
				getTextWithTagsPart(start, end).text,
				QClipboard::FindBuffer);
		}
#endif // Q_OS_MACOS
	} else {
		const auto text = e->text();
		auto cursor = textCursor();
		const auto oldPosition = cursor.position();
		const auto oldSelection = cursor.hasSelection();
		const auto oldModifiers = e->modifiers();
		const auto allowedModifiers = (enter && ctrl)
			? (~Qt::ControlModifier)
			: (enter && shift)
			? (~Qt::ShiftModifier)
			: oldModifiers;
		const auto changeModifiers = (oldModifiers & ~allowedModifiers) != 0;
		const auto changedModifiers = (oldModifiers & allowedModifiers);
		if (changeModifiers) {
			e->setModifiers(changedModifiers);
		}

		const auto undoRedo = (e == QKeySequence::Undo)
			|| (e == QKeySequence::Redo);
		// If we enable this, the Undo/Redo will work through Key_Space
		// insertions, because they will be in edit blocks with the following
		// text char format changes. But this will make every entered letter
		// have a separate Undo block without grouping input together.
		//
		//const auto createEditBlock = (e != QKeySequence::Undo)
		//	&& (e != QKeySequence::Redo);
		const auto createEditBlock = enter
			|| backspace
			|| (key == Qt::Key_Space)
			|| (key == Qt::Key_Delete);
		if (createEditBlock) {
			cursor.beginEditBlock();
		}
		if (e == QKeySequence::InsertParagraphSeparator) {
			// qtbase commit dbb9579566f3accd8aa5fe61db9692991117afd3 introduced
			// special logic for repeated 'Enter' key presses, which drops the
			// block format instead of inserting a newline in case the block format
			// is non-trivial. For custom fonts we use non-trivial block formats
			// always for the entire QTextEdit, so we revert that logic and simply
			// insert a newline as it was before Qt 6.X.Y where this was added.
			_rules->newlinePressed(cursor);
			e->accept();
		} else if (e == QKeySequence::Undo) {
			_rules->performUndoRedo(false);
			e->accept();
		} else if (e == QKeySequence::Redo) {
			_rules->performUndoRedo(true);
			e->accept();
		} else {
			_inner->QTextEdit::keyPressEvent(e);
		}
		if (createEditBlock) {
			cursor.endEditBlock();
		}
		if (key != Qt::Key_Control
			&& key != Qt::Key_Shift
			&& key != Qt::Key_Alt
			&& key != Qt::Key_Meta) {
			_inner->ensureCursorVisible();
		}
		if (changeModifiers) {
			e->setModifiers(oldModifiers);
		}
		auto updatedCursor = textCursor();
		if (!undoRedo && updatedCursor.position() == oldPosition) {
			const auto shift = e->modifiers().testFlag(Qt::ShiftModifier);
			bool check = false;
			if (key == Qt::Key_PageUp || key == Qt::Key_Up) {
				updatedCursor.movePosition(QTextCursor::Start, shift ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor);
				check = true;
			} else if (key == Qt::Key_PageDown || key == Qt::Key_Down) {
				updatedCursor.movePosition(QTextCursor::End, shift ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor);
				check = true;
			} else if (!oldSelection
				&& (key == Qt::Key_Left
					|| key == Qt::Key_Right
					|| key == Qt::Key_Backspace)) {
				e->ignore();
			}
			if (check) {
				if (oldPosition == updatedCursor.position()) {
					if (shift || !_rules->exitQuoteWithNewBlock(key)) {
						e->ignore();
					}
				} else {
					setTextCursor(updatedCursor);
				}
			}
		}
		if (!undoRedo) {
			_rules->textTyped(text);
		}
	}
}

bool InputField::handleMarkdownKey(QKeyEvent *e) {
	if (_rules->markdownEnabledState().disabled()) {
		return false;
	}
	const auto matches = [&](const QKeySequence &sequence) {
		const auto searchKey = (e->modifiers() | e->key())
			& ~(Qt::KeypadModifier | Qt::GroupSwitchModifier);
		const auto events = QKeySequence(searchKey);
		return sequence.matches(events) == QKeySequence::ExactMatch;
	};
	for (const auto &action : (_markdownSet == MarkdownSet::Notes ? MarkdownActionsNotes() : MarkdownActions())) {
		if (matches(action.sequence)) {
			return executeMarkdownAction(action);
		}
	}
	return false;
}

auto InputField::editLinkSelection(QContextMenuEvent *e) const
-> EditLinkSelection {
	const auto cursor = textCursor();
	if (!cursor.hasSelection() && e->reason() == QContextMenuEvent::Mouse) {
		const auto clickCursor = _inner->cursorForPosition(
			_inner->viewport()->mapFromGlobal(e->globalPos()));
		if (!clickCursor.isNull() && !clickCursor.hasSelection()) {
			return {
				clickCursor.position(),
				clickCursor.position()
			};
		}
	}
	return {
		cursor.selectionStart(),
		cursor.selectionEnd()
	};
}

InputFieldTextRange InputField::selectionEditMarkdownTagRange(
		InputFieldTextRange selection,
		const QString &tag) const {
	return _rules->selectionEditMarkdownTagRange(selection, tag);
}

InputField::EditLinkItems InputField::editLinkItems() const {
	return _editLinkCallback ? _editLinkItems : EditLinkItems::None;
}

void InputField::editMarkdownLink(EditLinkSelection selection) {
	if (editLinkItems() != EditLinkItems::LinkAndDate) {
		return;
	}
	auto data = FieldDocument::EditLinkData();
	auto text = _rules->prepareTextStrippingLinks(selection, &data);
	_editLinkCallback(selection, text, data.link, EditLinkAction::Edit);
}

void InputField::editMarkdownDate(EditLinkSelection selection) {
	if (editLinkItems() == EditLinkItems::None) {
		return;
	}
	auto data = FieldDocument::EditLinkData();
	auto text = _rules->prepareTextStrippingLinks(selection, &data);
	if (text.text.isEmpty() && !IsCustomDateLink(data.link)) {
		return;
	}
	const auto existingDate = IsCustomDateLink(data.link)
		? data.link
		: (kCustomDateTagStart + u"0"_q);
	_editLinkCallback(selection, text, existingDate, EditLinkAction::Edit);
}

void InputField::inputMethodEventInner(QInputMethodEvent *e) {
	const auto preedit = e->preeditString();
	if (_lastPreEditText != preedit) {
		_lastPreEditText = preedit;
		startPlaceholderAnimation();
	}
	if (InputMethodCommit::Paste(this, e)) {
		return;
	}
	const auto weak = base::make_weak(this);
	if (!e->commitString().isEmpty()) {
		if (Emoji::Find(e->commitString(), nullptr)) {
			// Finalize the active IME composition in the underlying QTextEdit.
			// See https://github.com/telegramdesktop/tdesktop/issues/29806
			auto clear = QInputMethodEvent();
			_inHeightCheck = true; // It is checked after the insertion.
			_inner->QTextEdit::inputMethodEvent(&clear);
			_inHeightCheck = false;
			_rules->expectContentsChange();

			if (!_lastPreEditText.isEmpty()) {
				_lastPreEditText = QString();
				startPlaceholderAnimation();
			}

			auto mimeData = QMimeData();
			mimeData.setText(e->commitString());
			InputField::insertFromMimeDataInner(&mimeData);
			InputMethodCommit::Finish(weak);
			return;
		}
	}
	const auto text = e->commitString();
	const auto forward = [&](not_null<QInputMethodEvent*> event) {
		_rules->inputMethodCommitting(event->commitString());
		_inner->QTextEdit::inputMethodEvent(event);
		return weak && _rules->inputMethodCommitted();
	};
	_rules->inputMethodCommitting(std::nullopt);

	// A commit changes the layout in steps, only the last one is handled.
	_rules->inputMethodStarted();
	const auto editable = _inner->textInteractionFlags() & Qt::TextEditable;
	const auto handled = (editable && _rules->commitInputMethod(e, forward))
		|| forward(e);
	if (InputMethodCommit::Finish(weak) && handled) {
		_rules->textTyped(text);
	}
}

void InputField::commitInstantReplacement(
		int from,
		int till,
		const QString &with,
		const QString &customEmojiData) {
	_rules->commitInstantReplacement(from, till, with, customEmojiData);
}

bool InputField::IsValidMarkdownLink(QStringView link) {
	return ::Ui::IsValidMarkdownLink(link)
		&& !::Ui::IsCustomEmojiLink(link)
		&& !::Ui::IsCustomDateLink(link);
}

bool InputField::IsCustomEmojiLink(QStringView link) {
	return ::Ui::IsCustomEmojiLink(link);
}

bool InputField::IsCustomDateLink(QStringView link) {
	return ::Ui::IsCustomDateLink(link);
}

bool InputField::IsInstantViewEditorTag(QStringView tag) {
	return (tag == kTagIvMarked)
		|| (tag == kTagIvSubscript)
		|| (tag == kTagIvSuperscript)
		|| (tag == kTagIvMath)
		|| IsInstantViewAnchorLink(tag);
}

bool InputField::IsInstantViewAnchorLink(QStringView link) {
	return (link.size() > 1) && link.startsWith(QChar('#'));
}

QString InputField::CustomEmojiLink(QStringView entityData) {
	return MakeUniqueCustomEmojiLink(
		kCustomEmojiTagStart + entityData.toString());
}

QString InputField::CustomEmojiEntityData(QStringView link) {
	if (!link.startsWith(kCustomEmojiTagStart)) {
		return QString();
	}
	const auto skip = kCustomEmojiTagStart.size();
	const auto index = link.indexOf('?', skip);
	const auto length = (index < 0) ? -1 : (index - skip);
	return base::StringViewMid(link, skip, length).toString();
}

void InputField::commitMarkdownLinkEdit(
		EditLinkSelection selection,
		const TextWithTags &textWithTags,
		const QString &link) {
	if (_editLinkCallback) {
		_rules->commitMarkdownLinkEdit(selection, textWithTags, link);
	}
}

void InputField::commitMarkdownTagEdit(
		InputFieldTextRange range,
		const QString &tag,
		const QString &text) {
	_rules->commitMarkdownTagEdit(range, tag, text);
}

bool InputField::isMarkdownTagActive(const QString &tag) const {
	return _rules->isMarkdownTagActive(tag);
}

QString InputField::selectionMarkdownTagForToggle(const QString &tag) const {
	return _rules->selectionMarkdownTagForToggle(tag);
}

void InputField::toggleCurrentMarkdownTag(const QString &tag) {
	_rules->toggleCurrentMarkdownTag(tag);
}

void InputField::clearCurrentMarkdown() {
	_rules->clearCurrentMarkdown();
}

bool InputField::hasCurrentMarkdownLink() const {
	if (editLinkItems() != EditLinkItems::LinkAndDate) {
		return false;
	}
	const auto cursor = textCursor();
	const auto selection = EditLinkSelection{
		.from = cursor.selectionStart(),
		.till = cursor.selectionEnd(),
	};
	return !_rules->selectionEditLinkData(selection).link.isEmpty();
}

void InputField::editCurrentMarkdownLink() {
	const auto cursor = textCursor();
	editMarkdownLink({
		cursor.selectionStart(),
		cursor.selectionEnd(),
	});
}

void InputField::contextMenuEventInner(QContextMenuEvent *e) {
	const auto menu = _inner->createStandardContextMenu();
	if (!menu) {
		return;
	}
	addMarkdownActions(menu, e);

	// The menu may be shown asynchronously: a hook (spell checking) can defer
	// the show until its async work finishes. We keep a single shared barrier
	// and show exactly one PopupMenu once every deferral has completed.
	struct State {
		int pending = 1;
		std::vector<Fn<void(not_null<PopupMenu*>)>> setups;
	};
	const auto state = std::make_shared<State>();
	const auto globalPos = e->globalPos();
	const auto source = (e->reason() == QContextMenuEvent::Keyboard)
		? Menu::TriggeredSource::Keyboard
		: Menu::TriggeredSource::Mouse;
	const auto show = crl::guard(this, [=] {
		_contextMenu = base::make_unique_q<PopupMenu>(this, menu, _st.menu);
		for (const auto &setup : state->setups) {
			setup(_contextMenu.get());
		}
		QObject::connect(_contextMenu.get(), &QObject::destroyed, [=] {
			_menuShownChanges.fire(false);
		});
		_menuShownChanges.fire(true);
		_contextMenu->popup(globalPos, source);
	});
	auto request = ContextMenuRequest{
		.menu = menu,
		.event = e,
		.customizePopupMenu = [=](Fn<void(not_null<PopupMenu*>)> setup) {
			state->setups.push_back(std::move(setup));
		},
		.awaitAsyncWork = [=]() -> Fn<void()> {
			++state->pending;
			return [=] {
				if (!--state->pending) {
					show();
				}
			};
		},
	};
	for (const auto &hook : _contextMenuHooks) {
		hook(request);
	}
	if (!--state->pending) {
		show();
	}
}

void InputField::addMarkdownActions(
		not_null<QMenu*> menu,
		QContextMenuEvent *e) {
	if (_rules->markdownEnabledState().disabled()) {
		return;
	}
	auto &integration = Integration::Instance();

	const auto formatting = new QAction(
		integration.phraseFormattingTitle(),
		menu);
	addMarkdownMenuAction(menu, formatting);

	const auto submenu = new QMenu(menu);
	formatting->setMenu(submenu);

	const auto textWithTags = _rules->getTextWithTagsSelected();
	const auto &text = textWithTags.text;
	const auto &tags = textWithTags.tags;
	const auto items = editLinkItems();
	const auto hasText = !text.isEmpty();
	const auto hasTags = !tags.isEmpty();
	const auto disabled = ((items == EditLinkItems::None) && !hasText);
	formatting->setDisabled(disabled);
	if (disabled) {
		return;
	}
	const auto add = [&](
			const QString &base,
			QKeySequence sequence,
			bool disabled,
			auto callback) {
		const auto add = sequence.isEmpty()
			? QString()
			: QChar('\t') + sequence.toString(QKeySequence::NativeText);
		const auto action = new QAction(base + add, submenu);
		connect(action, &QAction::triggered, this, callback);
		action->setDisabled(disabled);
		submenu->addAction(action);
	};
	const auto addtag = [&](
			const QString &base,
			QKeySequence sequence,
			const QString &tag) {
		if (!_rules->markdownEnabledState().enabledForTag(tag)) {
			return;
		}
		const auto disabled = !hasText;
		add(base, sequence, disabled, [=] {
			_rules->toggleSelectionMarkdown(tag);
		});
	};
	const auto addlink = [&] {
		const auto selection = editLinkSelection(e);
		const auto data = _rules->selectionEditLinkData(selection);
		const auto base = data.link.isEmpty()
			? integration.phraseFormattingLinkCreate()
			: integration.phraseFormattingLinkEdit();
		add(base, kEditLinkSequence, false, [=] {
			editMarkdownLink(selection);
		});
	};
	const auto addclear = [&] {
		const auto disabled = !hasText || !hasTags;
		add(integration.phraseFormattingClear(), kClearFormatSequence, disabled, [=] {
			_rules->clearSelectionMarkdown();
		});
	};

	if (_markdownSet == MarkdownSet::Notes) {
		addtag(integration.phraseFormattingBold(), QKeySequence::Bold, kTagBold);
		addtag(integration.phraseFormattingItalic(), QKeySequence::Italic, kTagItalic);
		addtag(integration.phraseFormattingUnderline(), QKeySequence::Underline, kTagUnderline);
		addtag(integration.phraseFormattingStrikeOut(), kStrikeOutSequence, kTagStrikeOut);
		addtag(integration.phraseFormattingSpoiler(), kSpoilerSequence, kTagSpoiler);
	} else {
		addtag(integration.phraseFormattingBold(), QKeySequence::Bold, kTagBold);
		addtag(integration.phraseFormattingItalic(), QKeySequence::Italic, kTagItalic);
		addtag(integration.phraseFormattingUnderline(), QKeySequence::Underline, kTagUnderline);
		addtag(integration.phraseFormattingStrikeOut(), kStrikeOutSequence, kTagStrikeOut);
		addtag(integration.phraseFormattingBlockquote(), kBlockquoteSequence, kTagBlockquote);
		addtag(integration.phraseFormattingMonospace(), kMonospaceSequence, kTagCode);
		addtag(integration.phraseFormattingSpoiler(), kSpoilerSequence, kTagSpoiler);

		if (items != EditLinkItems::None) {
			submenu->addSeparator();
			if (items == EditLinkItems::LinkAndDate) {
				addlink();
			}
			const auto dateSelection = editLinkSelection(e);
			const auto dateData = _rules->selectionEditLinkData(dateSelection);
			const auto overDate = IsCustomDateLink(dateData.link);
			const auto dateDisabled = !hasText && !overDate;
			add(integration.phraseFormattingDate(), kEditDateSequence, dateDisabled, [=] {
				editMarkdownDate(dateSelection);
			});
		}
	}

	submenu->addSeparator();
	addclear();
}

void InputField::addMarkdownMenuAction(
		not_null<QMenu*> menu,
		not_null<QAction*> action) {
	const auto actions = menu->actions();
	const auto before = [&] {
		auto seenAfter = false;
		for (const auto action : actions) {
			if (seenAfter) {
				return action;
			} else if (action->objectName() == qstr("edit-delete")) {
				seenAfter = true;
			}
		}
		return (QAction*)nullptr;
	}();
	menu->insertSeparator(before);
	menu->insertAction(before, action);
}

void InputField::dropEventInner(QDropEvent *e) {
	_rules->dropStarted();
	_inner->QTextEdit::dropEvent(e);
	_rules->dropFinished();
	window()->raise();
	window()->activateWindow();
}

bool InputField::canInsertFromMimeDataInner(const QMimeData *source) const {
	if (source
		&& _mimeDataHook
		&& _mimeDataHook(source, MimeAction::Check)) {
		return true;
	}
	return _inner->QTextEdit::canInsertFromMimeData(source);
}

void InputField::insertFromMimeDataInner(const QMimeData *source) {
	if (!source) {
		return;
	}
	if (source
		&& _mimeDataHook
		&& _mimeDataHook(source, MimeAction::Insert)) {
		return;
	}
	_rules->insertFromMimeData(source);
}

void InputField::resizeEvent(QResizeEvent *e) {
	refreshPlaceholder(_placeholderFull.current());
	_inner->setGeometry(rect().marginsRemoved(
		_st.textMargins + _additionalMargins + _customFontMargins));
	if (_spoilerOverlay) {
		_spoilerOverlay->setGeometry(_inner->rect());
	}
	_borderAnimationStart = width() / 2;
	RpWidget::resizeEvent(e);
	checkContentHeight();
}

void InputField::refreshPlaceholder(const QString &text) {
	const auto margins = _st.textMargins
		+ _st.placeholderMargins
		+ _additionalMargins
		+ _customFontMargins;
	const auto availableWidth = rect().marginsRemoved(margins).width();
	if (_st.placeholderScale > 0.) {
		auto placeholderFont = _st.placeholderFont->f;
		placeholderFont.setStyleStrategy(QFont::PreferMatch);
		const auto metrics = QFontMetrics(placeholderFont);
		_placeholder = metrics.elidedText(text, Qt::ElideRight, availableWidth);
		_placeholderPath = QPainterPath();
		if (!_placeholder.isEmpty()) {
			const auto result = style::FindAdjustResult(placeholderFont);
			const auto ascent = result ? result->iascent : metrics.ascent();
			_placeholderPath.addText(0, ascent, placeholderFont, _placeholder);
		}
	} else {
		_placeholder = _st.placeholderFont->elided(text, availableWidth);
	}
	update();
}

void InputField::setPlaceholder(
		rpl::producer<QString> placeholder,
		int afterSymbols) {
	_placeholderFull = std::move(placeholder);
	if (_placeholderAfterSymbols != afterSymbols) {
		_placeholderAfterSymbols = afterSymbols;
		startPlaceholderAnimation();
	}
}

void InputField::setEditLinkCallback(
	Fn<bool(
		EditLinkSelection selection,
		TextWithTags text,
		QString link,
		EditLinkAction action)> callback,
	EditLinkItems items) {
	_editLinkCallback = std::move(callback);
	_editLinkItems = items;
}

void InputField::setEditLanguageCallback(
		Fn<void(QString now, Fn<void(QString)> save)> callback) {
	_editLanguageCallback = std::move(callback);
}

void InputField::showError() {
	showErrorNoFocus();
	if (!hasFocus()) {
		_inner->setFocus();
	}
}

void InputField::showErrorNoFocus() {
	setErrorShown(true);
}

void InputField::hideError() {
	setErrorShown(false);
}

void InputField::setErrorShown(bool error) {
	if (_error != error) {
		_error = error;
		_a_error.start([this] { update(); }, _error ? 0. : 1., _error ? 1. : 0., _st.duration);
		startBorderAnimation();
		_frameChanges.fire({});
	}
}

rpl::producer<> InputField::heightChanges() const {
	return _heightChanges.events();
}

rpl::producer<bool> InputField::focusedChanges() const {
	return _focusedChanges.events();
}

auto InputField::tabbed() const
-> rpl::producer<not_null<TabbedRequest*>> {
	return _tabbed.events();
}

rpl::producer<> InputField::cancelled() const {
	return _cancelled.events();
}

rpl::producer<> InputField::changes() const {
	return _changes.events();
}

rpl::producer<Qt::KeyboardModifiers> InputField::submits() const {
	return _submits.events();
}

InputField::~InputField() = default;

// Optimization: with null page size document does not re-layout
// on each insertText / mergeCharFormat.
void PrepareFormattingOptimization(not_null<QTextDocument*> document) {
	if (!document->pageSize().isNull()) {
		document->setPageSize(QSizeF(0, 0));
	}
}

int ComputeRealUnicodeCharactersCount(const QString &text) {
	return text.size() - ranges::count(text, true, [](QChar ch) {
		return ch.isHighSurrogate();
	});
}

int ComputeFieldCharacterCount(not_null<InputField*> field) {
	return ComputeRealUnicodeCharactersCount(field->getLastText());
}

void AddLengthLimitLabel(
		not_null<InputField*> field,
		int limit,
		LengthLimitLabelOptions options) {
	struct State {
		rpl::variable<int> length;
	};
	constexpr auto kMinus = QChar(0x2212);
	const auto parent = options.customParent
		? options.customParent
		: field.get();
	const auto state = field->lifetime().make_state<State>();
	state->length = rpl::single(
		rpl::empty
	) | rpl::then(field->changes()) | rpl::map(
		options.customCharactersCount
			? options.customCharactersCount
			: [=] { return int(field->getLastText().size()); });
	const auto allowExceed = std::max(limit / 2, 9);
	field->setMaxLength(limit + allowExceed);
	const auto threshold = options.customThreshold.value_or(
		std::min(limit / 2, 9));
	auto warningText = state->length.value() | rpl::map([=](int count) {
		const auto left = limit - count;
		return (left >= threshold)
			? QString()
			: (left < 0)
			? (kMinus + QString::number(std::abs(left)))
			: QString::number(left);
	});
	const auto warning = CreateChild<FlatLabel>(
		parent,
		std::move(warningText),
		st::defaultInputFieldLimit);

	const auto maxSize = st::defaultInputFieldLimit.style.font->width(
		kMinus + QString::number(allowExceed));
	if (parent == field) {
		const auto add = maxSize - field->st().textMargins.right();
		if (add > 0) {
			field->setAdditionalMargins({ 0, 0, std::max(add, 0), 0 });
		}
	}
	state->length.value() | rpl::map(
		rpl::mappers::_1 > limit
	) | rpl::on_next([=](bool exceeded) {
		warning->setTextColorOverride(exceeded
			? st::attentionButtonFg->c
			: std::optional<QColor>());
	}, warning->lifetime());
	const auto updatePosition = options.customUpdatePosition
		? options.customUpdatePosition
		: [=, added = options.limitLabelTop](QSize parent, QSize label) {
			// Baseline alignment.
			const auto top = field->st().textMargins.top()
				+ field->st().style.font->ascent
				- st::defaultInputFieldLimit.style.font->ascent;
			return QPoint(parent.width() - label.width(), top + added);
		};
	rpl::combine(
		parent->sizeValue(),
		warning->sizeValue()
	) | rpl::on_next([warning, updatePosition](QSize a, QSize b) {
		warning->move(updatePosition(a, b));
	}, warning->lifetime());
	warning->setAttribute(Qt::WA_TransparentForMouseEvents);
}

bool ShouldSubmit(QKeyEvent *event, InputSubmitSettings settings) {
	if (event == nullptr || settings == InputSubmitSettings::None) {
		return false;
	}

	const int key = event->key();
	const bool isEnter = (key == Qt::Key_Enter || key == Qt::Key_Return);
	const bool hasCtrl = event->modifiers().testFlag(Qt::ControlModifier);

	switch (settings) {
	case InputSubmitSettings::Enter: return isEnter && !hasCtrl;
	case InputSubmitSettings::CtrlEnter: return isEnter && hasCtrl;
	case InputSubmitSettings::Both: return isEnter;
	case InputSubmitSettings::None:
	default: return false;
	}
}

} // namespace Ui
